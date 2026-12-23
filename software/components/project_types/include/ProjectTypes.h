#pragma once

#include <cstdint>

// Dữ liệu định vị GPS gồm tọa độ, tốc độ và số vệ tinh dùng để định vị.
struct GpsFix {
    double latitudeDegrees;
    double longitudeDegrees;
    float speedMetersPerSecond;
    uint32_t satellitesUsed;
    bool valid;
};

// Dữ liệu vận hành của xe dùng cho Monitor và MQTT.
struct TelemetryRecord {
    uint32_t uptimeMilliseconds;
    float tiltDegrees;
    uint32_t throttlePercent;
    float busVoltageVolts;
    float currentMilliamps;
    GpsFix gps;
    bool crashDetected = false; // Cờ báo ngã được giữ đến khi reset.
};

// Trạng thái đèn và góc lệnh servo dùng khi giám sát trực tiếp.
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

// Số liệu pin dùng khi giám sát trực tiếp, với giá trị âm biểu thị chưa xác định.
struct BatteryTelemetry {
    float socPercent = -1.0F;
    float sohPercent = -1.0F; // Cần có dung lượng pin đã đo để tính SOH.
    float dischargedMah = -1.0F;
    bool coulombCounting = false;
    bool countingValid = false;
    bool wholePackCurrent = false;
};
