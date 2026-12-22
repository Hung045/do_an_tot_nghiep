#pragma once

#include "esp_err.h"
#include "freertos/FreeRTOS.h"

// Đọc MPU6050 để tính góc nghiêng và phát hiện xe ngã.
class CrashDetector {
public:
    // Khởi tạo giao tiếp và cấu hình MPU6050.
    esp_err_t initialize();
    // Đọc mẫu mới và cập nhật góc nghiêng cùng kết quả phát hiện ngã.
    esp_err_t update(float *tiltDegrees, bool *crashDetected);
    // Cho biết MPU6050 đã được nhận diện và cấu hình thành công.
    bool isAvailable() const { return available_; }
    // Lấy góc nghiêng trái/phải từ lần update() thành công gần nhất trong cùng tác vụ.
    float rollDegrees() const { return rollDegrees_; }

private:
    // Đọc một mẫu gia tốc và gyro để tính tilt và roll.
    esp_err_t readOrientation(float *tiltDegrees);

    bool tiltTiming_ = false;
    bool available_ = false;
    TickType_t tiltDetectedAt_ = 0;
    float rollDegrees_ = 0.0F;
    bool rollInitialized_ = false;
    TickType_t lastRollTick_ = 0;
};
