#pragma once

#include <cstdint>
#include "esp_err.h"

// Tính góc lệnh bù nghiêng cho servo
class AdaptiveServo {
public:
    esp_err_t initialize();
    // Cập nhật góc bù 
    esp_err_t update(float rollDegrees, bool imuValid, bool fault, uint32_t elapsedMs);
    // Cho biết kênh PWM của servo đã sẵn sàng.
    bool isReady() const { return ready_; }
    // Trả góc gần nhất đã gửi qua PWM
    float angleDegrees() const { return angle_; }
    // Trả góc mục tiêu
    float targetDegrees() const { return target_; }
    // Cho biết servo đang bù theo dữ liệu roll hợp lệ
    bool tracking() const { return tracking_; }

private:
    bool ready_ = false;
    bool tracking_ = false;
    bool centered_ = true;
    float angle_ = 90.0F;
    float target_ = 90.0F;
    float filteredRoll_ = 0.0F;
};
