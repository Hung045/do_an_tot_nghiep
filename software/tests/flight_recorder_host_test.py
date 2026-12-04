"""Real EEPROM recorder with fake I2C, persistent memory and injected failures."""
import ast
import os
from pathlib import Path
import shutil
import subprocess
import sys
from host_test_temp import test_directory

ROOT = Path(__file__).resolve().parents[1]
tree = ast.parse((ROOT / "tests/power_host_test.py").read_text(encoding="utf-8"))
headers = next(ast.literal_eval(n.value) for n in tree.body if isinstance(n, ast.Assign)
               and any(isinstance(t, ast.Name) and t.id == "HEADERS" for t in n.targets))
headers["esp_err.h"] += "\nconstexpr int ESP_ERR_INVALID_CRC=5;\n"
headers["BoardConfig.h"] += """
#define DEMO_AT24C256_CAPACITY_BYTES 32768
#define DEMO_AT24C256_PAGE_SIZE_BYTES 64
#define DEMO_AT24C256_ADDRESS 0x50
"""
headers["esp_rom_crc.h"] = """#pragma once
#include <cstdint>
uint32_t esp_rom_crc32_le(uint32_t,const uint8_t*,uint32_t);
"""
HARNESS = r'''
#include "FlightRecorder.h"
#include "BoardConfig.h"
#include <cassert>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <cstdio>
static uint8_t memory[32768];
static int failAddress=-1, failRead=-1, writes=0;
static bool corruptWrite=false;
uint32_t esp_rom_crc32_le(uint32_t crc,const uint8_t* p,uint32_t n) {
 crc=~crc; for(uint32_t i=0;i<n;i++){crc^=p[i];for(int b=0;b<8;b++)crc=(crc>>1)^((crc&1)?0xedb88320U:0);}return ~crc;
}
namespace BoardI2c {
int initialize(int){return ESP_OK;}
int write(int port,uint8_t addr,const uint8_t* p,size_t n,int){
 assert(port==1 && addr==0x50 && n>2 && n<=66);
 int at=(p[0]<<8)|p[1]; assert(at+int(n)-2<=32768);
 assert(at/64==(at+int(n)-3)/64); // Never cross an EEPROM page.
 if(at==failAddress)return ESP_FAIL;
 ++writes;memcpy(memory+at,p+2,n-2);if(corruptWrite)memory[at+12]^=1;return ESP_OK;
}
int writeRead(int port,uint8_t addr,const uint8_t* p,size_t n,uint8_t* out,size_t count,int){
 assert(port==1 && addr==0x50 && n==2);int at=(p[0]<<8)|p[1];
 assert(at+count<=sizeof(memory));if(at==failRead)return ESP_ERR_TIMEOUT;
 memcpy(out,memory+at,count);return ESP_OK;
}
}
int main(){
 memset(memory,0xff,sizeof(memory));FlightRecorder log;assert(log.initialize()==ESP_OK);
 assert(writes==0 && log.session()==1 && !log.frozen());
 JournalRecord r,got;
 assert(log.readSlot(512,&got)==ESP_ERR_INVALID_ARG);
 assert(log.readSlot(0,nullptr)==ESP_ERR_INVALID_ARG);
 assert(log.readSlot(0,&got)==ESP_ERR_INVALID_CRC);
 r.kind=JournalKind::Boot;r.resetReason=7;assert(log.appendEvent(r)==ESP_OK);
 assert(log.readSlot(320,&got)==ESP_OK && got.session==1 && got.resetReason==7 && got.kind==JournalKind::Boot);
 r.kind=JournalKind::Sample;r.latitude=21.02851123;r.longitude=105.80481717;
 r.utcSeconds=1793880001U;
 r.gpsAgeMs=7500;r.sourceAgeMs=1050;r.flags=J_POSITION|J_POWER|J_MPU|J_SERVO|J_RELAY;
 r.tilt=61.239F;r.roll=-20.12F;r.servo=110.12F;r.voltage=11.678F;r.currentMa=-123.4F;
 r.speedMps=5.67F;r.lux=123;r.pwmPermille=432;r.throttle=45;r.state=3;r.satellites=8;r.lightDuty=77;
 for(unsigned i=0;i<70;i++){r.uptimeMs=i*1000;assert(log.appendSample(r)==ESP_OK);}
 assert(log.readSlot(69,&got)==ESP_OK && got.uptimeMs==69000 && got.session==1);
 assert(std::abs(got.latitude-r.latitude)<0.00000006 && std::abs(got.longitude-r.longitude)<0.00000006);
 assert(std::abs(got.tilt-61.24F)<0.001 && std::abs(got.voltage-11.678F)<0.001);
 assert(got.currentMa==-123 && got.pwmPermille==432 && got.gpsAgeMs==7500 && got.flags==r.flags);
 assert(got.sourceAgeMs==1050 && got.lightDuty==77);
 assert(got.utcSeconds==1793880001U);
 // V2 reserved bytes must never be interpreted as a wall-clock timestamp.
 memory[69*64]=0x4a;memory[69*64+1]=0x4e;memory[69*64+2]=0x4c;memory[69*64+3]=0x32;
 const uint32_t v2crc=esp_rom_crc32_le(0,memory+69*64,60);
 for(int i=0;i<4;i++)memory[69*64+60+i]=uint8_t(v2crc>>(8*i));
 assert(log.readSlot(69,&got)==ESP_OK && got.utcSeconds==0);
 unsigned oldest=999999,newest=0,count=0;
 for(unsigned i=448;i<511;i++){assert(log.readSlot(i,&got)==ESP_OK);oldest=std::min(oldest,got.uptimeMs);newest=std::max(newest,got.uptimeMs);++count;}
 assert(count==63 && oldest==7000 && newest==69000);
 uint8_t beforeEvent[4032];memcpy(beforeEvent,memory+448*64,sizeof(beforeEvent));
 r.state=4;assert(log.appendSample(r)==ESP_OK);
 assert(memcmp(beforeEvent,memory+448*64,sizeof(beforeEvent))==0);r.state=3;
 r.kind=JournalKind::MpuLost;r.fault=2;r.uptimeMs=70500;assert(log.appendEvent(r)==ESP_OK && log.frozen());
 uint8_t protectedBytes[4096];memcpy(protectedBytes,memory+448*64,sizeof(protectedBytes));
 for(unsigned i=0;i<400;i++){r.uptimeMs=71000+i*1000;assert(log.appendSample(r)==ESP_OK);}
 for(unsigned i=0;i<150;i++){r.kind=JournalKind::Start;assert(log.appendEvent(r)==ESP_OK);}
 assert(memcmp(protectedBytes,memory+448*64,sizeof(protectedBytes))==0);
 FlightRecorder reboot;assert(reboot.initialize()==ESP_OK && reboot.frozen() && reboot.session()==2);
 assert(reboot.readSlot(511,&got)==ESP_OK && got.kind==JournalKind::Frozen && got.uptimeMs==70500);
 assert(reboot.appendSample(r)==ESP_OK && memcmp(protectedBytes,memory+448*64,sizeof(protectedBytes))==0);
 failAddress=511*64;assert(reboot.armHistory()!=ESP_OK && reboot.frozen());failAddress=-1;
 assert(reboot.armHistory()==ESP_OK && !reboot.frozen());
 FlightRecorder armed;assert(armed.initialize()==ESP_OK && !armed.frozen());
 assert(armed.appendSample(r)==ESP_OK);
 assert(memcmp(protectedBytes,memory+448*64,sizeof(protectedBytes))!=0);
 // Invalid/missing numeric values round-trip without becoming plausible zeros.
 JournalRecord unknown;unknown.latitude=NAN;unknown.flags=J_POSITION|J_GPS;
 assert(armed.appendSample(unknown)==ESP_OK);
 for(unsigned i=0;i<320;i++)if(armed.readSlot(i,&got)==ESP_OK && got.sequence==armed.sequence()){
   assert(std::isnan(got.tilt) && std::isnan(got.voltage) && !(got.flags&(J_POSITION|J_GPS)));
 }
 const auto seq=armed.sequence();corruptWrite=true;assert(armed.appendSample(r)==ESP_ERR_INVALID_CRC);corruptWrite=false;
 assert(armed.sequence()==seq);assert(armed.appendSample(r)==ESP_OK);
 r.throttle=101;assert(armed.appendSample(r)==ESP_ERR_INVALID_ARG);r.throttle=45;
 // Event persisted but marker lost: initialize recovers and freezes history.
 failAddress=511*64;r.kind=JournalKind::Crash;r.flags|=J_CRASH;
 assert(armed.appendEvent(r)==ESP_OK && armed.frozen());
 FlightRecorder interrupted;assert(interrupted.initialize()==ESP_OK && interrupted.frozen());
 assert(interrupted.appendSample(r)!=ESP_OK);failAddress=-1;
 assert(interrupted.appendSample(r)==ESP_OK);
 assert(interrupted.readSlot(511,&got)==ESP_OK && got.kind==JournalKind::Frozen && (got.flags&J_CRASH));
 // CRC rejects a torn/corrupted page. I2C read errors fail initialization.
 memory[511*64+12]^=1;assert(interrupted.readSlot(511,&got)==ESP_ERR_INVALID_CRC);
 failRead=0;FlightRecorder unavailable;assert(unavailable.initialize()==ESP_ERR_TIMEOUT);failRead=-1;
 // Old records remain readable as LEGACY, no automatic erase on initialization.
 memset(memory,0xff,sizeof(memory));DataLogger legacy;assert(legacy.initialize()==ESP_OK);
 TelemetryRecord old={};old.uptimeMilliseconds=12345;old.tiltDegrees=5;old.crashDetected=true;
 old.gps.valid=true;old.gps.latitudeDegrees=21;old.gps.longitudeDegrees=105;
 assert(legacy.append(old)==ESP_OK);int before=writes;
 FlightRecorder migration;assert(migration.initialize()==ESP_OK && writes==before);
 assert(migration.readSlot(0,&got)==ESP_OK && got.kind==JournalKind::Legacy && got.uptimeMs==12345);
 assert(got.flags&J_CRASH);FlightRecorder::printCsvHeader();FlightRecorder::printCsv(0,got);
 // Dedicated startup snapshots survive both periodic and event ring wrap.
 memset(memory,0xff,sizeof(memory));
 for(unsigned session=1;session<=7;++session){
   FlightRecorder startup;assert(startup.initialize()==ESP_OK && startup.session()==session);
   JournalRecord boot;boot.kind=JournalKind::Boot;boot.utcSeconds=123;
   assert(startup.appendEvent(boot)==ESP_OK);
   const unsigned slot=FlightRecorder::kStartupStart+(session-1)%5;
   assert(startup.readSlot(slot,&got)==ESP_OK && got.utcSeconds==0 && !(got.flags&J_POSITION));
   if(session!=6){
     JournalRecord fix;fix.kind=JournalKind::FirstFix;
     assert(startup.appendEvent(fix)==ESP_ERR_INVALID_ARG);
     fix.flags=J_POSITION|J_GPS;fix.gpsAgeMs=0;fix.latitude=20+session;fix.longitude=105;
     fix.utcSeconds=1793880000+session;fix.uptimeMs=60000;
     assert(startup.appendEvent(fix)==ESP_OK);
     fix.latitude=40;assert(startup.appendEvent(fix)==ESP_OK);
     assert(startup.readSlot(slot,&got)==ESP_OK && got.latitude==20+session);
   }
   uint8_t snapshots[320];memcpy(snapshots,memory+315*64,320);
   for(unsigned i=0;i<400;++i)assert(startup.appendSample(JournalRecord{})==ESP_OK);
   JournalRecord event;event.kind=JournalKind::Start;
   for(unsigned i=0;i<150;++i)assert(startup.appendEvent(event)==ESP_OK);
   assert(memcmp(snapshots,memory+315*64,320)==0);
 }
 for(unsigned session=3;session<=7;++session){
   FlightRecorder check;assert(check.initialize()==ESP_OK);
   assert(check.readSlot(315+(session-1)%5,&got)==ESP_OK && got.session==session);
   assert(got.utcSeconds==(session==6?0:1793880000+session));
 }
 // Clock arrives before GPS: persist once and keep it when position arrives.
 FlightRecorder clockFirst;assert(clockFirst.initialize()==ESP_OK);
 JournalRecord boot;boot.kind=JournalKind::Boot;assert(clockFirst.appendEvent(boot)==ESP_OK);
 JournalRecord timed;timed.utcSeconds=1793881000;timed.uptimeMs=30000;
 assert(clockFirst.appendSample(timed)==ESP_OK);
 const auto clockSlot=315+(clockFirst.session()-1)%5;
 assert(clockFirst.readSlot(clockSlot,&got)==ESP_OK && got.utcSeconds==1793881000 && !(got.flags&J_POSITION));
 timed.kind=JournalKind::FirstFix;timed.flags=J_POSITION|J_GPS;timed.gpsAgeMs=0;
 timed.latitude=21;timed.longitude=105;timed.utcSeconds+=60;
 assert(clockFirst.appendEvent(timed)==ESP_OK);
 assert(clockFirst.readSlot(clockSlot,&got)==ESP_OK && got.utcSeconds==1793881000 && got.latitude==21);
 // GPS arrives before clock: retain position while filling missing time later.
 FlightRecorder gpsFirst;assert(gpsFirst.initialize()==ESP_OK);
 assert(gpsFirst.appendEvent(boot)==ESP_OK);timed.utcSeconds=0;
 assert(gpsFirst.appendEvent(timed)==ESP_OK);
 timed.utcSeconds=1793882000;timed.latitude=30;
 assert(gpsFirst.appendSample(timed)==ESP_OK);
 assert(gpsFirst.readSlot(315+(gpsFirst.session()-1)%5,&got)==ESP_OK && got.utcSeconds==1793882000 && got.latitude==21);
 puts("PASS: journal codec, rings, startup persistence, independent clock/GPS, recovery and legacy decoding");
}
'''
compiler = sys.argv[1] if len(sys.argv) > 1 else shutil.which("g++")
if not compiler:
    raise SystemExit("Pass native g++ path")
environment = dict(os.environ)
environment["PATH"] = str(Path(compiler).resolve().parent) + os.pathsep + environment.get("PATH", "")
with test_directory("flight-recorder-") as temporary:
    temp = Path(temporary)
    for name, content in headers.items():
        path = temp / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(content, encoding="utf-8")
    source = temp / "test.cpp"
    source.write_text(HARNESS, encoding="utf-8")
    exe = temp / "test.exe"
    subprocess.run([compiler, "-std=c++17", "-Wall", "-Wextra", "-Werror", "-I"+str(temp),
                    "-I"+str(ROOT/"components/data_logger/include"),
                    "-I"+str(ROOT/"components/project_types/include"),
                    str(ROOT/"components/data_logger/DataLogger.cpp"),
                    str(ROOT/"components/data_logger/FlightRecorder.cpp"), str(source), "-o", str(exe)],
                   check=True, env=environment, timeout=60)
    subprocess.run([str(exe)], check=True, env=environment, timeout=15)
