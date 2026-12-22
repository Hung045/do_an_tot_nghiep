#pragma once

#include <cstdint>
#include "esp_err.h"

// Điều khiển đèn theo độ rọi BH1750 và nhấp nháy khi xe gặp lỗi.
class HeadlightController {
public:
    // Cấu hình PWM của đèn và thử kết nối cảm biến ánh sáng.
    esp_err_t initialize();
    // Cập nhật độ rọi, phần trăm PWM và trạng thái đèn.
    esp_err_t updateAutoHeadlight(bool isFault, float &lux, uint32_t &duty);

private:
    // Đọc độ rọi theo lux hoặc trả -1 khi giao tiếp thất bại.
    float readAmbientLux();

    uint8_t bh1750Address_ = 0; // 0 khi chưa tìm thấy cảm biến.
    bool lightOnState_ = false;
    uint32_t currentDuty_ = 0;
    uint32_t blinkTickCount_ = 0;
};
