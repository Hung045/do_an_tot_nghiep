#include "FlightRecorder.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include "BoardConfig.h"
#include "esp_rom_crc.h"

namespace {
constexpr uint32_t kMagic = 0x334C4E4AU; // JNL3: UTC in formerly reserved bytes 56..59.
constexpr uint32_t kV2Magic = 0x324C4E4AU;
constexpr uint32_t kStartupMagic = 0x3154534AU; // JST1: dedicated startup slots, same payload.
constexpr uint32_t kLegacyMagic = 0x314D4C54U;
static_assert(DEMO_AT24C512_CAPACITY_BYTES == 65536U);
static_assert(FlightRecorder::kSlots * 64U == DEMO_AT24C512_CAPACITY_BYTES);
static_assert(FlightRecorder::kSampleSlots + FlightRecorder::kStartupSlots +
              FlightRecorder::kEventSlots + 1U == FlightRecorder::kSlots);
constexpr uint16_t kPrimarySampleSlots = FlightRecorder::kStartupStart;
constexpr uint16_t kFirstExtensionSlots = FlightRecorder::kMarkerSlot - FlightRecorder::kSampleExtensionStart;
constexpr uint16_t kSecondExtensionStart = kPrimarySampleSlots + kFirstExtensionSlots;
constexpr uint16_t samplePhysicalSlot(uint16_t index)
{
    if (index < kPrimarySampleSlots) return index;
    if (index < kSecondExtensionStart)
        return static_cast<uint16_t>(FlightRecorder::kSampleExtensionStart + index - kPrimarySampleSlots);
    return static_cast<uint16_t>(512U + index - kSecondExtensionStart);
}
constexpr int sampleIndexForPhysicalSlot(uint16_t slot)
{
    if (slot < kPrimarySampleSlots) return slot;
    if (slot >= FlightRecorder::kSampleExtensionStart && slot < FlightRecorder::kMarkerSlot)
        return kPrimarySampleSlots + slot - FlightRecorder::kSampleExtensionStart;
    if (slot > FlightRecorder::kMarkerSlot)
        return kSecondExtensionStart + slot - 512U;
    return -1;
}
static_assert(samplePhysicalSlot(0U) == 0U);
static_assert(samplePhysicalSlot(kPrimarySampleSlots - 1U) == 314U);
static_assert(samplePhysicalSlot(kPrimarySampleSlots) == FlightRecorder::kSampleExtensionStart);
static_assert(samplePhysicalSlot(kSecondExtensionStart - 1U) == FlightRecorder::kMarkerSlot - 1U);
static_assert(samplePhysicalSlot(kSecondExtensionStart) == 512U);
static_assert(samplePhysicalSlot(FlightRecorder::kSampleSlots - 1U) == FlightRecorder::kSlots - 1U);
static_assert(sampleIndexForPhysicalSlot(FlightRecorder::kSlots - 1U) == FlightRecorder::kSampleSlots - 1U);
static_assert(sampleIndexForPhysicalSlot(315U) == -1);
static_assert(sampleIndexForPhysicalSlot(447U) == -1);
static_assert(sampleIndexForPhysicalSlot(FlightRecorder::kMarkerSlot) == -1);
bool newer(uint32_t a, uint32_t b) { return static_cast<int32_t>(a - b) > 0; }
uint32_t u32(const uint8_t *p) {
    return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
}
uint16_t u16(const uint8_t *p) { return uint16_t(p[0]) | (uint16_t(p[1]) << 8); }
void put32(uint8_t *p, uint32_t x) { for (int i=0;i<4;++i) p[i] = uint8_t(x >> (8*i)); }
void put16(uint8_t *p, uint16_t x) { p[0] = uint8_t(x); p[1] = uint8_t(x >> 8); }
int16_t signedValue(float x, float scale) {
    if (!std::isfinite(x)) return INT16_MIN;
    return static_cast<int16_t>(std::lround(std::clamp(double(x)*scale, -32767.0, 32767.0)));
}
uint16_t unsignedValue(float x, float scale) {
    if (!std::isfinite(x) || x < 0) return UINT16_MAX;
    return static_cast<uint16_t>(std::lround(std::min(double(x)*scale, 65534.0)));
}
float signedFloat(const uint8_t *p, float scale) {
    const auto x = static_cast<int16_t>(u16(p));
    return x == INT16_MIN ? NAN : x / scale;
}
float unsignedFloat(const uint8_t *p, float scale) {
    const auto x = u16(p); return x == UINT16_MAX ? NAN : x / scale;
}
void encode(const JournalRecord &r, uint8_t *p, bool startup) {
    std::memset(p, 0, 64);
    put32(p,startup ? kStartupMagic : kMagic); put32(p+4,r.sequence); put32(p+8,r.session); put32(p+12,r.uptimeMs);
    const bool position = (r.flags & J_POSITION) && std::isfinite(r.latitude) &&
        std::isfinite(r.longitude) && std::abs(r.latitude)<=90 && std::abs(r.longitude)<=180;
    if (position) {
        put32(p+16,static_cast<uint32_t>(static_cast<int32_t>(std::llround(r.latitude*1e7))));
        put32(p+20,static_cast<uint32_t>(static_cast<int32_t>(std::llround(r.longitude*1e7))));
    }
    put32(p+24,position ? r.gpsAgeMs : UINT32_MAX);
    put16(p+28,static_cast<uint16_t>(signedValue(r.tilt,100)));
    put16(p+30,static_cast<uint16_t>(signedValue(r.roll,100)));
    put16(p+32,unsignedValue(r.servo,100)); put16(p+34,unsignedValue(r.voltage,1000));
    put16(p+36,static_cast<uint16_t>(signedValue(r.currentMa,1)));
    put16(p+38,unsignedValue(r.speedMps,100)); put16(p+40,r.pwmPermille);
    p[42]=r.throttle; p[43]=r.state; p[44]=r.fault; p[45]=static_cast<uint8_t>(r.kind);
    p[46]=r.resetReason; p[47]=r.satellites;
    put16(p+48,position ? r.flags : (r.flags & ~(J_POSITION|J_GPS)));
    p[50]=r.lightDuty; put16(p+52,unsignedValue(r.lux,1)); put16(p+54,r.sourceAgeMs);
    put32(p+56,r.utcSeconds);
    put32(p+60,esp_rom_crc32_le(0,p,60));
}
bool decode(const uint8_t *p, JournalRecord &r) {
    if ((u32(p)!=kMagic && u32(p)!=kStartupMagic && u32(p)!=kV2Magic && u32(p)!=kLegacyMagic) || u32(p+60)!=esp_rom_crc32_le(0,p,60)) return false;
    r = JournalRecord{}; r.sequence=u32(p+4);
    if (u32(p)==kLegacyMagic) {
        r.kind=JournalKind::Legacy; r.uptimeMs=u32(p+8); r.throttle=uint8_t(std::min<uint32_t>(u32(p+16),100U));
        std::memcpy(&r.tilt,p+12,4); std::memcpy(&r.voltage,p+20,4); std::memcpy(&r.currentMa,p+24,4);
        std::memcpy(&r.latitude,p+32,8); std::memcpy(&r.longitude,p+40,8); std::memcpy(&r.speedMps,p+48,4);
        r.satellites=uint8_t(std::min<uint32_t>(u32(p+52),255U));
        r.flags=(p[28] ? J_GPS|J_POSITION : 0) | (p[29] ? J_CRASH : 0);
        if (std::isfinite(r.tilt)) r.flags|=J_MPU;
        if (std::isfinite(r.voltage) && std::isfinite(r.currentMa)) r.flags|=J_POWER;
        return true;
    }
    if (p[45]>static_cast<uint8_t>(JournalKind::Armed) || p[42]>100 || u16(p+40)>1000) return false;
    r.utcSeconds=(u32(p)==kMagic || u32(p)==kStartupMagic) ? u32(p+56) : 0;
    r.session=u32(p+8); r.uptimeMs=u32(p+12);
    r.latitude=static_cast<int32_t>(u32(p+16))/1e7; r.longitude=static_cast<int32_t>(u32(p+20))/1e7;
    r.gpsAgeMs=u32(p+24); r.tilt=signedFloat(p+28,100); r.roll=signedFloat(p+30,100);
    r.servo=unsignedFloat(p+32,100); r.voltage=unsignedFloat(p+34,1000); r.currentMa=signedFloat(p+36,1);
    r.speedMps=unsignedFloat(p+38,100); r.pwmPermille=u16(p+40); r.throttle=p[42];
    r.state=p[43]; r.fault=p[44]; r.kind=static_cast<JournalKind>(p[45]); r.resetReason=p[46];
    r.satellites=p[47]; r.flags=u16(p+48); r.lightDuty=p[50];
    r.lux=unsignedFloat(p+52,1); r.sourceAgeMs=u16(p+54);
    return true;
}
bool incident(JournalKind k) { return k==JournalKind::Crash || k==JournalKind::Fault || k==JournalKind::MpuLost; }
} // namespace

esp_err_t FlightRecorder::readSlot(uint16_t slot, JournalRecord *record) {
    if (!record || slot>=kSlots) return ESP_ERR_INVALID_ARG;
    uint8_t bytes[64];
    const auto err=io_.readBytes(slot*64,bytes,sizeof(bytes));
    if (err!=ESP_OK) return err;
    if (slot>=kStartupStart && slot<kEventStart && u32(bytes)!=kStartupMagic)
        return ESP_ERR_INVALID_CRC; // Old HISTORY pages are not startup evidence.
    return decode(bytes,*record) ? ESP_OK : ESP_ERR_INVALID_CRC;
}
esp_err_t FlightRecorder::writeSlot(uint16_t slot, const JournalRecord &record) {
    uint8_t bytes[64], verify[64]; encode(record,bytes,slot>=kStartupStart && slot<kEventStart);
    auto err=io_.writeBytes(slot*64,bytes,sizeof(bytes));
    if (err!=ESP_OK) return err;
    err=io_.readBytes(slot*64,verify,sizeof(verify));
    if (err!=ESP_OK) return err;
    return std::memcmp(bytes,verify,sizeof(bytes))==0 ? ESP_OK : ESP_ERR_INVALID_CRC;
}
esp_err_t FlightRecorder::initialize() {
    initialized_=false;
    auto err=BoardI2c::initialize(DEMO_AUX_I2C_PORT); if(err!=ESP_OK) return err;
    sampleNext_=eventNext_=0; sequence_=0; session_=1;
    frozen_=markerPending_=false; marker_=JournalRecord{};
    firstFixSaved_=false;
    startupSaved_=false; startup_=JournalRecord{};
    uint32_t newestSample=0, newestEvent=0;
    bool foundSample=false, foundEvent=false, any=false, haveIncident=false, haveMarker=false;
    JournalRecord lastIncident;
    for(uint16_t slot=0;slot<kSlots;++slot) {
        JournalRecord r; err=readSlot(slot,&r);
        if(err==ESP_ERR_INVALID_CRC) continue;
        if(err!=ESP_OK) return err;
        if(r.kind==JournalKind::Legacy) continue;
        if(!any || newer(r.sequence,sequence_)) {sequence_=r.sequence; any=true;}
        if(r.session>=session_) session_=r.session+1;
        if(slot>=kStartupStart && slot<kEventStart) continue;
        if(slot==kMarkerSlot) {
            if(r.kind==JournalKind::Frozen || r.kind==JournalKind::Armed) {marker_=r;haveMarker=true;}
            continue;
        }
        const int sampleIndex=sampleIndexForPhysicalSlot(slot);
        if (sampleIndex>=0 && r.kind==JournalKind::Sample) {
            // The old firmware stored each SAMPLE twice. On equal sequences,
            // keep the primary slot (scanned first) as the migration anchor.
            if (!foundSample || newer(r.sequence,newestSample)) {
                foundSample=true;
                newestSample=r.sequence;
                sampleNext_=static_cast<uint16_t>((sampleIndex+1U)%kSampleSlots);
            }
        } else if (slot >= kEventStart && slot < kSampleExtensionStart) {
            if (!foundEvent || newer(r.sequence,newestEvent)) {
                foundEvent=true;
                newestEvent=r.sequence;
                eventNext_ = (slot - kEventStart + 1U) % kEventSlots;
            }
            if (incident(r.kind) && (!haveIncident || newer(r.sequence, lastIncident.sequence))) {
                haveIncident = true;
                lastIncident = r;
            }
        }
    }
    frozen_=haveMarker && marker_.kind==JournalKind::Frozen;
    // Recover a successfully committed incident if power failed before its marker.
    if(!frozen_ && haveIncident && (!haveMarker || newer(lastIncident.sequence,marker_.sequence)) &&
       (!foundSample || newer(lastIncident.sequence,newestSample))) {
        frozen_=true; marker_=lastIncident; marker_.kind=JournalKind::Frozen; markerPending_=true;
    }
    initialized_=true; return ESP_OK;
}
esp_err_t FlightRecorder::saveMarker() {
    if(!markerPending_) return ESP_OK;
    const auto err=writeSlot(kMarkerSlot,marker_);
    if(err==ESP_OK) markerPending_=false;
    return err;
}
esp_err_t FlightRecorder::appendSample(JournalRecord r) {
    if(!initialized_) return ESP_ERR_INVALID_STATE;
    if(r.throttle>100 || r.pwmPermille>1000) return ESP_ERR_INVALID_ARG;
    auto err=saveMarker(); if(err!=ESP_OK) return err;
    // Once an incident is committed, protect the complete pre-incident ring
    // until the user exports it and explicitly runs `eeprom arm`.
    if(frozen_) return ESP_OK;
    // The event record is the durable representation of fault/crash samples.
    // Do not add a later fault-state snapshot to the protected pre-event ring.
    if(r.state==4 || r.state==5 || (r.flags&J_CRASH)) return ESP_OK;
    r.kind=JournalKind::Sample; r.sequence=sequence_+1; r.session=session_;
    err=updateStartupTime(r); if(err!=ESP_OK) return err;
    err=writeSlot(samplePhysicalSlot(sampleNext_),r); if(err!=ESP_OK) return err;
    sequence_=r.sequence; sampleNext_=(sampleNext_+1)%kSampleSlots;
    return err;
}
esp_err_t FlightRecorder::appendEvent(JournalRecord r) {
    if(!initialized_) return ESP_ERR_INVALID_STATE;
    if(r.kind==JournalKind::Sample || r.kind>=JournalKind::Frozen || r.throttle>100 || r.pwmPermille>1000)
        return ESP_ERR_INVALID_ARG;
    if(r.kind==JournalKind::FirstFix &&
       ((r.flags&(J_POSITION|J_GPS))!=(J_POSITION|J_GPS) ||
        !std::isfinite(r.latitude) || !std::isfinite(r.longitude) ||
        std::abs(r.latitude)>90 || std::abs(r.longitude)>180 || r.gpsAgeMs>=5000))
        return ESP_ERR_INVALID_ARG;
    auto err=saveMarker(); if(err!=ESP_OK) return err;
    r.sequence=sequence_+1; r.session=session_;
    err=updateStartupTime(r); if(err!=ESP_OK) return err;
    if(r.kind==JournalKind::Boot || (r.kind==JournalKind::FirstFix && !firstFixSaved_)) {
        JournalRecord startup=r;
        if(r.kind==JournalKind::Boot) {
            startup=JournalRecord{};
            startup.kind=JournalKind::Boot; startup.session=session_; startup.sequence=r.sequence;
            startup.resetReason=r.resetReason;
            if(r.utcSeconds>=1704067200U && r.utcSeconds<4102444800U) {
                startup.utcSeconds=r.utcSeconds; startup.uptimeMs=r.uptimeMs;
            }
        } else if(startupSaved_) {
            // Keep the first known time, independently of when GPS gets a fix.
            startup.utcSeconds=startup_.utcSeconds;
            startup.resetReason=startup_.resetReason;
        }
        err=writeSlot(kStartupStart+(session_-1)%kStartupSlots,startup);
        if(err!=ESP_OK) return err;
        startup_=startup; startupSaved_=true;
        if(r.kind==JournalKind::FirstFix) firstFixSaved_=true;
    }
    err=writeSlot(kEventStart+eventNext_,r); if(err!=ESP_OK) return err;
    sequence_=r.sequence; eventNext_=(eventNext_+1)%kEventSlots;
    if(incident(r.kind) && !frozen_) {
        frozen_=true; marker_=r; marker_.kind=JournalKind::Frozen; markerPending_=true;
        // Event is already durable. Keep history frozen even if marker write fails;
        // next append retries marker, and initialize can recover it after reset.
        (void)saveMarker();
    }
    return ESP_OK;
}
esp_err_t FlightRecorder::updateStartupTime(const JournalRecord &r) {
    if(!startupSaved_ || startup_.utcSeconds!=0 ||
       r.utcSeconds<1704067200U || r.utcSeconds>=4102444800U) return ESP_OK;
    JournalRecord updated=startup_;
    updated.utcSeconds=r.utcSeconds; updated.sequence=r.sequence;
    const auto err=writeSlot(kStartupStart+(session_-1)%kStartupSlots,updated);
    if(err==ESP_OK) startup_=updated;
    return err;
}
esp_err_t FlightRecorder::armHistory() {
    if(!initialized_) return ESP_ERR_INVALID_STATE;
    JournalRecord r; r.kind=JournalKind::Armed; r.session=session_; r.sequence=sequence_+1;
    const auto err=writeSlot(kMarkerSlot,r); if(err!=ESP_OK) return err;
    sequence_=r.sequence; marker_=r; frozen_=markerPending_=false;
    return ESP_OK;
}
const char *FlightRecorder::kindName(JournalKind k) {
    switch(k) {
    case JournalKind::Sample:return "SAMPLE"; case JournalKind::Boot:return "BOOT";
    case JournalKind::FirstFix:return "FIRST_FIX"; case JournalKind::Start:return "START";
    case JournalKind::StateChange:return "STATE"; case JournalKind::MpuLost:return "MPU_LOST";
    case JournalKind::Recovered:return "RECOVERED"; case JournalKind::Crash:return "CRASH";
    case JournalKind::Fault:return "FAULT"; case JournalKind::Frozen:return "FROZEN";
    case JournalKind::Armed:return "ARMED"; case JournalKind::Legacy:return "LEGACY";
    }
    return "UNKNOWN";
}
const char *FlightRecorder::regionName(uint16_t slot) {
    if(slot>=kStartupStart && slot<kEventStart) return "STARTUP";
    if(slot>=kEventStart && slot<kSampleExtensionStart) return "EVENT";
    if(slot==kMarkerSlot) return "MARKER";
    return "SAMPLE";
}
void FlightRecorder::printCsvHeader() {
    std::printf("EEPROM_CSV,region,slot,seq,session,uptime_ms,kind,state,fault,reset,flags,throttle_pct,pwm_permille,tilt_deg,roll_deg,servo_cmd_deg,voltage_v,current_ma,lat,lon,gps_age_ms,speed_mps,sat,light_pct,lux,power_age_ms,utc_seconds\n");
}
void FlightRecorder::printCsv(uint16_t slot,const JournalRecord &r) {
    char lat[24]="",lon[24]="",age[16]="",sourceAge[12]="";
    if(r.flags&J_POSITION) {
        std::snprintf(lat,sizeof(lat),"%.7f",r.latitude); std::snprintf(lon,sizeof(lon),"%.7f",r.longitude);
        if(r.gpsAgeMs!=UINT32_MAX) std::snprintf(age,sizeof(age),"%lu",static_cast<unsigned long>(r.gpsAgeMs));
    }
    if(r.sourceAgeMs!=UINT16_MAX) std::snprintf(sourceAge,sizeof(sourceAge),"%u",r.sourceAgeMs);
    std::printf("EEPROM_CSV,%s,%u,%lu,%lu,%lu,%s,%u,%u,%u,%u,%u,%u,%.0f,%.0f,%.0f,%.3f,%.0f,%s,%s,%s,%.2f,%u,%u,%.0f,%s,%lu\n",
        regionName(slot),slot,static_cast<unsigned long>(r.sequence),static_cast<unsigned long>(r.session),
        static_cast<unsigned long>(r.uptimeMs),kindName(r.kind),r.state,r.fault,r.resetReason,r.flags,
        r.throttle,r.pwmPermille,double(r.tilt),double(r.roll),double(r.servo),double(r.voltage),double(r.currentMa),
        lat,lon,age,double(r.speedMps),r.satellites,r.lightDuty,double(r.lux),sourceAge,static_cast<unsigned long>(r.utcSeconds));
}
