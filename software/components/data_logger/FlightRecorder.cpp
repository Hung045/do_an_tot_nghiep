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
constexpr uint32_t kJournalUtcStart = 1704067200U; // 2024-01-01 UTC
constexpr uint32_t kJournalUtcEnd = 4102444800U; // 2100-01-01 UTC
constexpr uint8_t kRunningState = 3; // Mã RUNNING trong JournalRecord.
static_assert(AT24C512_CAPACITY_BYTES == 65536U);
static_assert(FlightRecorder::kSlots * 64U == AT24C512_CAPACITY_BYTES);
static_assert(FlightRecorder::kSampleSlots + FlightRecorder::kStartupSlots +
              FlightRecorder::kEventSlots + 1U == FlightRecorder::kSlots);
constexpr uint16_t kPrimarySampleSlots = FlightRecorder::kStartupStart;
constexpr uint16_t kFirstExtensionSlots = FlightRecorder::kMarkerSlot - FlightRecorder::kSampleExtensionStart;
constexpr uint16_t kSecondExtensionStart = kPrimarySampleSlots + kFirstExtensionSlots;

// Kiểm tra ô EEPROM có nằm trong vùng lưu các lần khởi động hay không.
constexpr bool isStartupSlot(uint16_t slot)
{
    return slot >= FlightRecorder::kStartupStart && slot < FlightRecorder::kEventStart;
}

// Đổi chỉ số trong vòng mẫu thành số ô thật trên EEPROM.
constexpr uint16_t samplePhysicalSlot(uint16_t index)
{
    if (index < kPrimarySampleSlots) return index;
    if (index < kSecondExtensionStart)
        return static_cast<uint16_t>(FlightRecorder::kSampleExtensionStart + index - kPrimarySampleSlots);
    return static_cast<uint16_t>(512U + index - kSecondExtensionStart);
}
// Tìm chỉ số vòng mẫu từ số ô EEPROM, trả -1 cho ô thuộc vùng khác.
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
// So sánh số thứ tự bản ghi, kể cả khi bộ đếm quay vòng.
bool newer(uint32_t a, uint32_t b) { return static_cast<int32_t>(a - b) > 0; }
// Đọc số 32 bit không dấu từ các byte xếp thấp trước.
uint32_t u32(const uint8_t *p) {
    return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
}
// Đọc số 16 bit không dấu từ các byte xếp thấp trước.
uint16_t u16(const uint8_t *p) { return uint16_t(p[0]) | (uint16_t(p[1]) << 8); }
// Ghi số 32 bit vào bộ đệm theo thứ tự byte thấp trước.
void put32(uint8_t *p, uint32_t x) { for (int i=0;i<4;++i) p[i] = uint8_t(x >> (8*i)); }
// Ghi số 16 bit vào bộ đệm theo thứ tự byte thấp trước.
void put16(uint8_t *p, uint16_t x) { p[0] = uint8_t(x); p[1] = uint8_t(x >> 8); }
// Đổi số thực thành số 16 bit có dấu theo hệ số và đánh dấu giá trị thiếu.
int16_t signedValue(float x, float scale) {
    if (!std::isfinite(x)) return INT16_MIN;
    return static_cast<int16_t>(std::lround(std::clamp(double(x)*scale, -32767.0, 32767.0)));
}
// Đổi số thực thành số 16 bit không dấu theo hệ số và đánh dấu giá trị thiếu.
uint16_t unsignedValue(float x, float scale) {
    if (!std::isfinite(x) || x < 0) return UINT16_MAX;
    return static_cast<uint16_t>(std::lround(std::min(double(x)*scale, 65534.0)));
}
// Đọc lại số thực từ số 16 bit có dấu và đổi giá trị thiếu thành NaN.
float signedFloat(const uint8_t *p, float scale) {
    const auto x = static_cast<int16_t>(u16(p));
    return x == INT16_MIN ? NAN : x / scale;
}
// Đọc lại số thực từ số 16 bit không dấu và đổi giá trị thiếu thành NaN.
float unsignedFloat(const uint8_t *p, float scale) {
    const auto x = u16(p); return x == UINT16_MAX ? NAN : x / scale;
}
// Đóng gói bản ghi thành 64 byte và lưu CRC32 ở cuối.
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
// Kiểm tra định dạng và CRC32 trước khi giải mã bản ghi mới hoặc cũ.
bool decode(const uint8_t *p, JournalRecord &r, bool requireStartupFormat) {
    const uint32_t magic = u32(p);
    const bool knownFormat = magic == kMagic || magic == kStartupMagic ||
                             magic == kV2Magic || magic == kLegacyMagic;
    if ((requireStartupFormat && magic != kStartupMagic) ||
        !knownFormat || u32(p + 60) != esp_rom_crc32_le(0, p, 60)) {
        return false;
    }

    r = JournalRecord{};
    r.sequence = u32(p + 4);
    if (magic == kLegacyMagic) {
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
    if (magic == kMagic || magic == kStartupMagic) {
        r.utcSeconds = u32(p + 56);
    }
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
// Xác định sự kiện cần đóng băng lịch sử mẫu.
bool incident(JournalKind k) { return k==JournalKind::Crash || k==JournalKind::Fault || k==JournalKind::MpuLost; }
} // namespace

// Đọc 64 byte từ ô nhớ và kiểm tra bản ghi có hợp lệ hay không.
esp_err_t FlightRecorder::readSlot(uint16_t slot, JournalRecord *record) {
    if (!record || slot>=kSlots) return ESP_ERR_INVALID_ARG;
    uint8_t bytes[64];
    const auto err=io_.readBytes(slot*64,bytes,sizeof(bytes));
    if (err!=ESP_OK) return err;
    return decode(bytes, *record, isStartupSlot(slot)) ? ESP_OK : ESP_ERR_INVALID_CRC;
}
// Mã hóa bản ghi, ghi xuống EEPROM rồi đối chiếu từng byte khi đọc lại.
esp_err_t FlightRecorder::writeSlot(uint16_t slot, const JournalRecord &record) {
    uint8_t bytes[64], verify[64];
    encode(record, bytes, isStartupSlot(slot));
    auto err=io_.writeBytes(slot*64,bytes,sizeof(bytes));
    if (err!=ESP_OK) return err;
    err=io_.readBytes(slot*64,verify,sizeof(verify));
    if (err!=ESP_OK) return err;
    return std::memcmp(bytes,verify,sizeof(bytes))==0 ? ESP_OK : ESP_ERR_INVALID_CRC;
}
// Quét EEPROM để phục hồi vị trí ghi tiếp, số phiên và trạng thái đóng băng.
esp_err_t FlightRecorder::initialize() {
    initialized_=false;
    auto err=BoardI2c::initialize(AUX_I2C_PORT); if(err!=ESP_OK) return err;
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
        if (isStartupSlot(slot)) continue;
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
// Ghi dấu vào ô riêng và xóa cờ chờ sau khi ghi thành công.
esp_err_t FlightRecorder::saveMarker() {
    if(!markerPending_) return ESP_OK;
    const auto err=writeSlot(kMarkerSlot,marker_);
    if(err==ESP_OK) markerPending_=false;
    return err;
}
// Ghi mẫu hợp lệ vào vòng mẫu và chuyển sang ô kế tiếp.
esp_err_t FlightRecorder::appendSample(JournalRecord r) {
    if(!initialized_) return ESP_ERR_INVALID_STATE;
    if(r.throttle>100 || r.pwmPermille>1000) return ESP_ERR_INVALID_ARG;
    auto err=saveMarker(); if(err!=ESP_OK) return err;
    // The event record is the durable representation of fault/crash samples.
    // Do not add a later fault-state snapshot to the protected pre-event ring.
    if(r.state==4 || r.state==5 || (r.flags&J_CRASH)) return ESP_OK;
    if (frozen_) {
        // Chỉ mở lại vòng ghi khi có mẫu RUNNING sau sự cố.
        if (r.state != kRunningState ||
            (marker_.session == session_ && !newer(r.uptimeMs, marker_.uptimeMs))) {
            return ESP_OK;
        }
        err = armHistory();
        if (err != ESP_OK) return err;
    }
    r.kind=JournalKind::Sample; r.sequence=sequence_+1; r.session=session_;
    err=updateStartupTime(r); if(err!=ESP_OK) return err;
    err=writeSlot(samplePhysicalSlot(sampleNext_),r); if(err!=ESP_OK) return err;
    sequence_=r.sequence; sampleNext_=(sampleNext_+1)%kSampleSlots;
    return err;
}
// Ghi sự kiện, cập nhật vị trí khởi động hoặc đóng băng lịch sử khi cần.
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
            if (r.utcSeconds >= kJournalUtcStart && r.utcSeconds < kJournalUtcEnd) {
                startup.utcSeconds=r.utcSeconds; startup.uptimeMs=r.uptimeMs;
            }
        } else if(startupSaved_) {
            // Keep the first known time, independently of when GPS gets a fix.
            startup.utcSeconds=startup_.utcSeconds;
            startup.resetReason=startup_.resetReason;
        }
        const uint16_t slot = kStartupStart + (session_ - 1U) % kStartupSlots;
        err = writeSlot(slot, startup);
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
// Lấy giờ hợp lệ đầu tiên để điền vào bản ghi khởi động còn thiếu giờ.
esp_err_t FlightRecorder::updateStartupTime(const JournalRecord &r) {
    if (!startupSaved_ || startup_.utcSeconds != 0 ||
        r.utcSeconds < kJournalUtcStart || r.utcSeconds >= kJournalUtcEnd) {
        return ESP_OK;
    }
    JournalRecord updated=startup_;
    updated.utcSeconds=r.utcSeconds; updated.sequence=r.sequence;
    const uint16_t slot = kStartupStart + (session_ - 1U) % kStartupSlots;
    const auto err = writeSlot(slot, updated);
    if(err==ESP_OK) startup_=updated;
    return err;
}
// Lưu dấu mở lịch sử xuống EEPROM rồi cho phép vòng mẫu ghi tiếp.
esp_err_t FlightRecorder::armHistory() {
    if(!initialized_) return ESP_ERR_INVALID_STATE;
    JournalRecord r; r.kind=JournalKind::Armed; r.session=session_; r.sequence=sequence_+1;
    const auto err=writeSlot(kMarkerSlot,r); if(err!=ESP_OK) return err;
    sequence_=r.sequence; marker_=r; frozen_=markerPending_=false;
    return ESP_OK;
}
// Đổi mã loại bản ghi sang nhãn đọc được trong CSV.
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
// In một bản ghi và để trống các cột vị trí hoặc tuổi dữ liệu khi thiếu.
void FlightRecorder::printCsv(uint16_t slot,const JournalRecord &r) {
    const char *region = "SAMPLE";
    if (isStartupSlot(slot)) region = "STARTUP";
    else if (slot >= kEventStart && slot < kSampleExtensionStart) region = "EVENT";
    else if (slot == kMarkerSlot) region = "MARKER";

    char lat[24]="",lon[24]="",age[16]="",sourceAge[12]="";
    if(r.flags&J_POSITION) {
        std::snprintf(lat,sizeof(lat),"%.7f",r.latitude); std::snprintf(lon,sizeof(lon),"%.7f",r.longitude);
        if(r.gpsAgeMs!=UINT32_MAX) std::snprintf(age,sizeof(age),"%lu",static_cast<unsigned long>(r.gpsAgeMs));
    }
    if(r.sourceAgeMs!=UINT16_MAX) std::snprintf(sourceAge,sizeof(sourceAge),"%u",r.sourceAgeMs);
    std::printf("EEPROM_CSV,%s,%u,%lu,%lu,%lu,%s,%u,%u,%u,%u,%u,%u,%.0f,%.0f,%.0f,%.3f,%.0f,%s,%s,%s,%.2f,%u,%u,%.0f,%s,%lu\n",
        region,slot,static_cast<unsigned long>(r.sequence),static_cast<unsigned long>(r.session),
        static_cast<unsigned long>(r.uptimeMs),kindName(r.kind),r.state,r.fault,r.resetReason,r.flags,
        r.throttle,r.pwmPermille,double(r.tilt),double(r.roll),double(r.servo),double(r.voltage),double(r.currentMa),
        lat,lon,age,double(r.speedMps),r.satellites,r.lightDuty,double(r.lux),sourceAge,static_cast<unsigned long>(r.utcSeconds));
}
