#pragma once

#include <cstdint>

#include "esp_adc/adc_oneshot.h"
#include "esp_err.h"

class MotorController {
public:
    // Đưa relay về mức tắt, rồi cấu hình ADC tay ga và PWM motor (duty ban đầu bằng 0).
    // Trả ESP_OK khi thành công; nếu một bước cấu hình lỗi, trả mã lỗi của bước đó.
    esp_err_t initialize();

    // Đọc ADC tay ga và quy đổi theo giới hạn hiệu chuẩn thành 0..100%.
    // percent nhận kết quả và không được null; rawSample tùy chọn nhận cùng mẫu ADC.
    // Trả ESP_OK hoặc mã lỗi nếu tham số sai, ADC chưa khởi tạo hay đọc thất bại.
    esp_err_t readThrottlePercent(uint32_t *percent, int *rawSample = nullptr);

    // Đặt duty PWM theo percent (0..100); trả ESP_OK hoặc mã lỗi tham số/PWM.
    esp_err_t setMotorDutyPercent(uint32_t percent);

    // Đặt duty PWM theo permille (0..1000 tương ứng 0,0..100,0%), có làm tròn.
    // Trả ESP_OK hoặc mã lỗi nếu giá trị vượt giới hạn hay thao tác PWM thất bại.
    esp_err_t setMotorDutyPermille(uint32_t permille);

    // Bật hoặc tắt nguồn motor qua relay theo enabled và mức kích hoạt được cấu hình.
    // Trả ESP_OK hoặc mã lỗi khi đặt mức GPIO thất bại.
    esp_err_t setMotorPowerEnabled(bool enabled);

private:
    adc_oneshot_unit_handle_t adcHandle_ = nullptr;
};
