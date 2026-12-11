#pragma once

#include <cstdint>
#include <limits>
#include "DataLogger.h"

enum class JournalKind : uint8_t {
    Sample, Boot, FirstFix, Start, StateChange, MpuLost, Recovered, Crash, Fault,
    Frozen, Armed, Legacy = 255
};
enum JournalFlag : uint16_t {
    J_MPU = 1, J_POWER = 2, J_GPS = 4, J_POSITION = 8, J_CRASH = 16,
    J_RELAY = 32, J_SERVO = 64, J_TRACKING = 128, J_LIGHT = 256, J_BLINK = 512
};
// State numbers follow ControlState: LOCKED, READY, RELAY_WAIT, RUNNING,
// SENSOR_WAIT, FAULT_LOCKED. Fault: 0 none, 1 MPU missing, 2 MPU timeout,
// 3 ADC, 4 output/initialization, 5 crash, 6 task allocation, 7 other.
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

// All operations are owned by storageTask (including CSV reads).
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
    esp_err_t initialize();
    esp_err_t appendSample(JournalRecord record);
    esp_err_t appendEvent(JournalRecord record);
    esp_err_t readSlot(uint16_t slot, JournalRecord *record);
    // Explicit user command; acknowledges previous incident and re-arms history.
    esp_err_t armHistory();
    bool frozen() const { return frozen_; }
    uint32_t session() const { return session_; }
    uint32_t sequence() const { return sequence_; }
    static const char *kindName(JournalKind kind);
    static const char *regionName(uint16_t slot);
    static void printCsvHeader();
    static void printCsv(uint16_t slot, const JournalRecord &record);

private:
    esp_err_t updateStartupTime(const JournalRecord &record);
    JournalRecord startup_;
    bool startupSaved_ = false;
    esp_err_t writeSlot(uint16_t slot, const JournalRecord &record);
    esp_err_t saveMarker();
    DataLogger io_;
    uint16_t sampleNext_ = 0, eventNext_ = 0;
    uint32_t sequence_ = 0, session_ = 1;
    bool initialized_ = false, frozen_ = false, markerPending_ = false;
    bool firstFixSaved_ = false;
    JournalRecord marker_;
};
