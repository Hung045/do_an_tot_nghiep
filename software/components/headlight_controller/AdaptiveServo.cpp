#include "AdaptiveServo.h"

#include <algorithm>
#include <cmath>
#include "BoardConfig.h"
#include "driver/ledc.h"
#include "esp_log.h"

namespace {
constexpr ledc_mode_t kMode = LEDC_LOW_SPEED_MODE;
constexpr ledc_timer_t kTimer = LEDC_TIMER_2;
constexpr ledc_channel_t kChannel = LEDC_CHANNEL_2;
constexpr uint32_t kFrequencyHz = 50;
constexpr uint32_t kPeriodUs = 1000000U / kFrequencyHz;
constexpr uint32_t kCounts = 1U << 16;
static_assert(SERVO_MIN_DEG >= 0 && SERVO_MIN_DEG < SERVO_CENTER_DEG &&
              SERVO_CENTER_DEG < SERVO_MAX_DEG && SERVO_MAX_DEG <= 180);
static_assert(SERVO_MIN_PULSE_US >= 500 && SERVO_MAX_PULSE_US <= 2500 &&
              SERVO_MIN_PULSE_US < SERVO_MAX_PULSE_US);
static_assert(SERVO_DIRECTION == 1 || SERVO_DIRECTION == -1);
static_assert(SERVO_CENTER_EXIT_DEG > SERVO_DEADBAND_DEG &&
              SERVO_TARGET_HYST_DEG > 0);
static_assert(SERVO_RATE_DEG_PER_SEC > 0 && SERVO_FILTER_MS > 0 &&
              SERVO_GAIN >= 0 && SERVO_DEADBAND_DEG >= 0);

// Đổi góc lệnh thành độ rộng xung rồi quy đổi sang duty LEDC.
uint32_t angleDuty(float degrees)
{
    const float pulse = SERVO_MIN_PULSE_US + degrees / 180.0F *
                       (SERVO_MAX_PULSE_US - SERVO_MIN_PULSE_US);
    return static_cast<uint32_t>(pulse * kCounts / kPeriodUs + 0.5F);
}
}

// Khởi tạo PWM 50 Hz với xung tương ứng góc tâm.
esp_err_t AdaptiveServo::initialize()
{
    ready_ = tracking_ = false;
    angle_ = target_ = SERVO_CENTER_DEG;
    filteredRoll_ = 0.0F;
    centered_ = true;
    ledc_timer_config_t timer = {};
    timer.speed_mode = kMode;
    timer.duty_resolution = LEDC_TIMER_16_BIT;
    timer.timer_num = kTimer;
    timer.freq_hz = kFrequencyHz;
    timer.clk_cfg = LEDC_AUTO_CLK;
    esp_err_t err = ledc_timer_config(&timer);
    if (err != ESP_OK) return err;
    ledc_channel_config_t channel = {};
    channel.gpio_num = HEADLIGHT_SERVO_GPIO;
    channel.speed_mode = kMode;
    channel.channel = kChannel;
    channel.intr_type = LEDC_INTR_DISABLE;
    channel.timer_sel = kTimer;
    channel.duty = angleDuty(angle_);
    err = ledc_channel_config(&channel);
    if (err != ESP_OK) return err;
    ready_ = true;
    ESP_LOGI("AdaptiveServo", "MG90S GPIO%d, 50 Hz, center=%.0f deg, limits=%.0f..%.0f deg (command only)",
             HEADLIGHT_SERVO_GPIO, static_cast<double>(angle_),
             static_cast<double>(SERVO_MIN_DEG), static_cast<double>(SERVO_MAX_DEG));
    return ESP_OK;
}

// Lọc roll, tính góc bù và giới hạn tốc độ đổi góc lệnh.
esp_err_t AdaptiveServo::update(float rollDegrees, bool imuValid, bool fault, uint32_t elapsedMs)
{
    if (!ready_) return ESP_ERR_INVALID_STATE;
    // Giới hạn bước quay khi vòng điều khiển chạy trễ.
    const float dtMs = static_cast<float>(std::min<uint32_t>(elapsedMs, 50U));
    tracking_ = imuValid && !fault && std::isfinite(rollDegrees) && std::fabs(rollDegrees) < 60.0F;
    if (tracking_) {
        const float roll = rollDegrees - SERVO_ROLL_ZERO_DEG;
        filteredRoll_ += dtMs / (SERVO_FILTER_MS + dtMs) * (roll - filteredRoll_);
        // Dùng hai ngưỡng quanh tâm để giảm rung khi xe gần như đứng thẳng.
        const float magnitude = std::fabs(filteredRoll_);
        if (magnitude <= SERVO_DEADBAND_DEG) centered_ = true;
        else if (magnitude >= SERVO_CENTER_EXIT_DEG) centered_ = false;
        if (!centered_) {
            // Tính bù từ roll hiện tại để góc không bị lệch sau khi chạm giới hạn.
            const float candidate = std::clamp(
                SERVO_CENTER_DEG + SERVO_DIRECTION * SERVO_GAIN * filteredRoll_,
                SERVO_MIN_DEG, SERVO_MAX_DEG);
            if (std::fabs(candidate - target_) >= SERVO_TARGET_HYST_DEG)
                target_ = candidate;
        }
    } else {
        filteredRoll_ = 0.0F;
        centered_ = true;
    }
    // Về đúng góc tâm cả khi phần chênh còn nhỏ hơn ngưỡng cập nhật.
    if (centered_) target_ = SERVO_CENTER_DEG;
    const float step = SERVO_RATE_DEG_PER_SEC * dtMs / 1000.0F;
    const float next = angle_ + std::clamp(target_ - angle_, -step, step);
    if (std::fabs(next - angle_) < 0.001F) return ESP_OK;

    // Chỉ lưu góc lệnh mới khi PWM đã cập nhật thành công.
    esp_err_t err = ledc_set_duty(kMode, kChannel, angleDuty(next));
    if (err == ESP_OK) err = ledc_update_duty(kMode, kChannel);
    if (err == ESP_OK) {
        angle_ = next;
    } else {
        ledc_stop(kMode, kChannel, 0);
        ready_ = tracking_ = false;
    }
    return err;
}
