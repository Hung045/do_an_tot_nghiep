#include "HeadlightController.h"

#include <algorithm>

#include "BoardConfig.h"
#include "driver/ledc.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

namespace {

constexpr i2c_port_t kI2cPort = AUX_I2C_PORT;

constexpr char TAG[] = "HeadlightController";
constexpr ledc_mode_t kSpeedMode = LEDC_LOW_SPEED_MODE;
constexpr ledc_timer_t kTimer = LEDC_TIMER_1;
constexpr ledc_channel_t kChannel = LEDC_CHANNEL_1;
constexpr uint32_t kPwmMaximumDuty = (1U << PWM_RESOLUTION_BITS) - 1U;

constexpr uint8_t kBh1750PowerOn = 0x01;
constexpr uint8_t kBh1750ContHighResMode = 0x10;

constexpr float kDarkTurnOnLux = 30.0F;
constexpr float kBrightTurnOffLux = 60.0F;
constexpr uint32_t kFaultBlinkHalfPeriodTicks = 12U;

uint8_t sActiveBh1750Addr = BH1750_ADDRESS;
float sLastValidLux = -1.0F;
TickType_t sLastLuxReadTicks = 0;

// Bật BH1750 tại địa chỉ đã cho rồi đặt chế độ đo liên tục.
bool tryInitBh1750At(uint8_t addr)
{
    uint8_t cmd = kBh1750PowerOn;
    if (BoardI2c::write(kI2cPort, addr, &cmd, 1, pdMS_TO_TICKS(50)) != ESP_OK) {
        return false;
    }
    vTaskDelay(pdMS_TO_TICKS(10));
    cmd = kBh1750ContHighResMode;
    return (BoardI2c::write(kI2cPort, addr, &cmd, 1, pdMS_TO_TICKS(50)) == ESP_OK);
}

} // namespace

// Khởi tạo PWM và chọn địa chỉ BH1750 có phản hồi.
esp_err_t HeadlightController::initialize()
{
    sLastValidLux = -1.0F;
    sLastLuxReadTicks = 0;
    ledc_timer_config_t timer = {};
    timer.speed_mode = kSpeedMode;
    timer.duty_resolution = static_cast<ledc_timer_bit_t>(PWM_RESOLUTION_BITS);
    timer.timer_num = kTimer;
    timer.freq_hz = PWM_FREQUENCY_HZ;
    timer.clk_cfg = LEDC_AUTO_CLK;

    esp_err_t err = ledc_timer_config(&timer);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "LEDC timer config failed!");
        return err;
    }

    ledc_channel_config_t channel = {};
    channel.gpio_num = HEADLIGHT_PWM_GPIO;
    channel.speed_mode = kSpeedMode;
    channel.channel = kChannel;
    channel.intr_type = LEDC_INTR_DISABLE;
    channel.timer_sel = kTimer;
    channel.duty = 0;
    channel.hpoint = 0;

    err = ledc_channel_config(&channel);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "LEDC channel config failed!");
        return err;
    }

    bh1750Ready_ = false;
    const esp_err_t busErr = BoardI2c::initialize(kI2cPort);
    if (busErr == ESP_OK) {
        BoardI2c::LockGuard lock(kI2cPort);
        if (lock.isLocked()) {
            if (tryInitBh1750At(0x23)) {
                sActiveBh1750Addr = 0x23;
                bh1750Ready_ = true;
            } else if (tryInitBh1750At(0x5C)) {
                sActiveBh1750Addr = 0x5C;
                bh1750Ready_ = true;
            }
        }
    } else {
        ESP_LOGW(TAG, "Light sensor bus unavailable: %s", esp_err_to_name(busErr));
    }

    if (bh1750Ready_) {
        ESP_LOGI(TAG, "BH1750 initialized at 0x%02X", sActiveBh1750Addr);
        vTaskDelay(pdMS_TO_TICKS(180));
        sLastValidLux = readAmbientLux();
        sLastLuxReadTicks = xTaskGetTickCount();
    } else {
        ESP_LOGW(TAG, "BH1750 not detected at 0x23 or 0x5C; headlight defaults to ON");
        lightOnState_ = true;
    }

    return ESP_OK;
}

// Đọc hai byte BH1750 qua I²C và đổi sang lux.
float HeadlightController::readAmbientLux()
{
    BoardI2c::LockGuard lock(kI2cPort, pdMS_TO_TICKS(50));
    uint8_t rawData[2] = {};
    if (!lock.isLocked() || BoardI2c::read(kI2cPort, sActiveBh1750Addr, rawData,
                                         sizeof(rawData), pdMS_TO_TICKS(30)) != ESP_OK)
        return -1.0F;
    const uint16_t rawCounts = (static_cast<uint16_t>(rawData[0]) << 8) | rawData[1];
    return static_cast<float>(rawCounts) / 1.2F;
}

// Chọn độ sáng theo ngưỡng lux hoặc phát tín hiệu nhấp nháy khi có lỗi.
esp_err_t HeadlightController::updateAutoHeadlight(bool isFault, float &lux, uint32_t &duty)
{
    const TickType_t now = xTaskGetTickCount();

    if (bh1750Ready_ && static_cast<TickType_t>(now - sLastLuxReadTicks) >= pdMS_TO_TICKS(200)) {
        sLastValidLux = readAmbientLux();
        sLastLuxReadTicks = now;
    }

    lux = sLastValidLux;

    if (isFault) {
        blinkTickCount_++;
        if (blinkTickCount_ >= kFaultBlinkHalfPeriodTicks) {
            blinkTickCount_ = 0;
            blinkPhaseOn_ = !blinkPhaseOn_;
        }
        currentDuty_ = blinkPhaseOn_ ? 100U : 0U;
    } else {
        blinkTickCount_ = 0;
        blinkPhaseOn_ = false;
        if (bh1750Ready_ && lux >= 0.0F) {
            if (lux < kDarkTurnOnLux) lightOnState_ = true;
            else if (lux > kBrightTurnOffLux) lightOnState_ = false;
            currentDuty_ = lightOnState_ ? std::min<uint32_t>(currentDuty_ + 5U, 100U)
                                        : currentDuty_ - std::min<uint32_t>(currentDuty_, 5U);
        } else {
            lightOnState_ = true;
            currentDuty_ = 100U; // Bật sáng ngay khi thiếu số đo độ rọi.
        }
    }

    duty = currentDuty_;
    const uint32_t pwmDuty = duty * kPwmMaximumDuty / 100U;
    const esp_err_t err = ledc_set_duty(kSpeedMode, kChannel, pwmDuty);
    return err == ESP_OK ? ledc_update_duty(kSpeedMode, kChannel) : err;
}
