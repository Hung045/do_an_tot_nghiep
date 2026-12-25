#pragma once

#include <cstdint>
#include <limits>
#include "DataLogger.h"

// Phân loại mẫu định kỳ, sự kiện và bản ghi quản lý lịch sử.
enum class JournalKind : uint8_t {
    Sample, Boot, FirstFix, Start, StateChange, MpuLost, Recovered, Crash, Fault,
    Frozen, Armed, Legacy = 255
};
// Các cờ đánh dấu dữ liệu hợp lệ và trạng thái thiết bị trong bản ghi.
enum JournalFlag : uint16_t {
    J_MPU = 1, J_POWER = 2, J_GPS = 4, J_POSITION = 8, J_CRASH = 16,
    J_RELAY = 32, J_SERVO = 64, J_TRACKING = 128, J_LIGHT = 256, J_BLINK = 512
};
// State numbers follow ControlState: LOCKED, READY, RELAY_WAIT, RUNNING,
// SENSOR_WAIT, FAULT_LOCKED. Fault: 0 none, 1 MPU missing, 2 MPU timeout,
// 3 ADC, 4 output/initialization, 5 crash, 6 task allocation, 7 other.
// Chứa thông tin của một mẫu hoặc sự kiện trong nhật ký xe.
struct JournalRecord {
    uint32_t sequence = 0, session = 0, uptimeMs = 0;
    uint32_t utcSeconds = 0; // Unix UTC seconds; 0 means not synchronized.
    uint32_t gpsAgeMs = UINT32_MAX;
    uint16_t sourceAgeMs = UINT16_MAX;
    double latitude = 0, longitude = 0;
    float tilt = std::numeric_limits<float>::quiet_NaN();
    float roll = std::numeric_limits<float>::quiet_NaN();
    float servo = std::numeric_limits<float>::quiet_NaN();
    float voltage = std::numeric_limits<float>::quiet_NaN();
    float currentMa = std::numeric_limits<float>::quiet_NaN();
    float speedMps = std::numeric_limits<float>::quiet_NaN();
    float lux = std::numeric_limits<float>::quiet_NaN();
    uint16_t pwmPermille = 0, flags = 0;
    uint8_t throttle = 0, state = 0, fault = 0, resetReason = 0;
    uint8_t satellites = 0, lightDuty = 0;
    JournalKind kind = JournalKind::Sample;
};

// Quản lý nhật ký EEPROM trong storageTask, gồm ghi, đọc và xuất CSV.
class FlightRecorder {
public:
    // One unique 5 s sample per slot: 890 records across the free physical
    // ranges, preserving the existing startup/event/marker addresses.
    static constexpr uint16_t kSlots = 1024, kSampleSlots = 890;
    static constexpr uint16_t kStartupStart = 315, kStartupSlots = 5;
    static constexpr uint16_t kEventStart = 320, kEventSlots = 128;
    // Preserve startup/events and the persistent marker from the old 32-KiB
    // layout. Sample ring uses slots 0..314, 448..510 and 512..1023.
    static constexpr uint16_t kSampleExtensionStart = 448, kMarkerSlot = 511;
    // Khởi tạo EEPROM và tìm vị trí ghi tiếp từ dữ liệu đã lưu.
    esp_err_t initialize();
    // Ghi mẫu định kỳ, mở lại vòng ghi khi xe chạy sau sự cố.
    esp_err_t appendSample(JournalRecord record);
    // Ghi sự kiện và cập nhật vùng khởi động hoặc trạng thái lịch sử khi cần.
    esp_err_t appendEvent(JournalRecord record);
    // Đọc một ô EEPROM và giải mã bản ghi hợp lệ.
    esp_err_t readSlot(uint16_t slot, JournalRecord *record);
    // Mở lại vòng mẫu để ghi tiếp khi người dùng chạy lệnh eeprom arm.
    esp_err_t armHistory();
    // Cho biết vòng mẫu đang đóng băng để bảo toàn dữ liệu sự cố.
    bool frozen() const { return frozen_; }
    // Trả về số phiên khởi động hiện tại.
    uint32_t session() const { return session_; }
    // Trả về số thứ tự bản ghi gần nhất mà bộ ghi đã cập nhật.
    uint32_t sequence() const { return sequence_; }
    // Đổi mã loại bản ghi thành tên dùng khi xuất CSV.
    static const char *kindName(JournalKind kind);
    // Tiêu đề CSV theo thứ tự cột của công cụ xuất dữ liệu.
    static constexpr char kCsvHeader[] =
        "EEPROM_CSV,region,slot,seq,session,uptime_ms,kind,state,fault,reset,flags,throttle_pct,"
        "pwm_permille,tilt_deg,roll_deg,servo_cmd_deg,voltage_v,current_ma,lat,lon,gps_age_ms,"
        "speed_mps,sat,light_pct,lux,power_age_ms,utc_seconds";
    // In dữ liệu của một bản ghi thành một dòng CSV.
    static void printCsv(uint16_t slot, const JournalRecord &record);

private:
    // Bổ sung giờ vào bản ghi khởi động khi có mốc giờ hợp lệ đầu tiên.
    esp_err_t updateStartupTime(const JournalRecord &record);
    JournalRecord startup_;
    bool startupSaved_ = false;
    // Ghi bản ghi vào một ô rồi đọc lại để kiểm tra.
    esp_err_t writeSlot(uint16_t slot, const JournalRecord &record);
    // Lưu dấu trạng thái lịch sử còn chờ ghi xuống EEPROM.
    esp_err_t saveMarker();
    DataLogger io_;
    uint16_t sampleNext_ = 0, eventNext_ = 0;
    uint32_t sequence_ = 0, session_ = 1;
    bool initialized_ = false, frozen_ = false, markerPending_ = false;
    bool firstFixSaved_ = false;
    JournalRecord marker_;
};
