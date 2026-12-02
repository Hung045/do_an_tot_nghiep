#pragma once

#include <cstdint>

struct GpsFix {
    double latitudeDegrees;
    double longitudeDegrees;
    float speedMetersPerSecond;
    uint32_t satellitesInView;
    bool valid;
};

struct TelemetryRecord {
    uint32_t uptimeMilliseconds;
    float tiltDegrees;
    uint32_t throttlePercent;
    float busVoltageVolts;
    float currentMilliamps;
    GpsFix gps;
    bool crashDetected = false; // Live latched event; legacy EEPROM used byte 29.
};

enum class VehicleEvent : uint8_t {
    CrashDetected,
    PowerWarning,
    SensorFault
};

// Live lighting telemetry. FlightRecorder selects fields for its own format.
struct LightingTelemetry {
    bool outputValid = false;
    float ambientLux = -1.0F;
    uint32_t dutyPercent = 0;
    bool faultBlink = false;
    bool servoReady = false;
    bool servoTracking = false;
    bool rollValid = false;
    float rollDegrees = 0.0F;
    float servoDegrees = 90.0F;
    float servoTargetDegrees = 90.0F;
};

// Live battery estimates only; not stored in the journal.
// Negative values mean unknown. SOH requires externally measured capacity.
struct BatteryTelemetry {
    float socPercent = -1.0F;
    float sohPercent = -1.0F;
    float dischargedMah = -1.0F;
    bool coulombCounting = false;
    bool countingValid = false;
    bool wholePackCurrent = false;
};
