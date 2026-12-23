#pragma once

#include <cstdint>

#include "esp_err.h"

struct PowerReading {
    float busVoltageVolts;
    float currentMilliamps;
    float powerMilliwatts;
    // Sensor-averaged current before the display EMA; for charge integration.
    float rawCurrentMilliamps;
};

class PowerMonitor {
public:
    // Khởi tạo I²C, kiểm tra và hiệu chuẩn INA219; trả mã lỗi nếu cấu hình hoặc giao tiếp lỗi.
    esp_err_t initialize();
    // Đọc điện áp, dòng và công suất; khi lỗi, các giá trị đầu ra được đặt thành NaN.
    esp_err_t read(PowerReading *reading);

private:
    bool initialized_ = false;
    bool hasFilteredCurrent_ = false;
    float currentLsbAmps_ = 0.0F;
    float filteredCurrentMilliamps_ = 0.0F;
    uint16_t calibration_ = 0;
};
