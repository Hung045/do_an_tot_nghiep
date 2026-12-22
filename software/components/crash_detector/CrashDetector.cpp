#include "CrashDetector.h"

#include <cmath>
#include <cstdint>

#include "BoardConfig.h"
#include "esp_log.h"
#include "freertos/task.h"

namespace {

constexpr i2c_port_t kI2cPort = MPU_I2C_PORT;
constexpr uint8_t kWhoAmIRegister = 0x75;
constexpr uint8_t kAccelDataRegister = 0x3B;
constexpr float kRadiansToDegrees = 180.0F / 3.14159265F;
constexpr float kCrashTiltDegrees = 60.0F;
constexpr uint32_t kCrashConfirmMs = 200;
static_assert(MPU_ROLL_FILTER_MS > 0);

// Đưa góc về khoảng -180° đến 180° để tính sai lệch qua biên.
float wrapDegrees(float angle)
{
    return std::remainder(angle, 360.0F);
}

// Ghép byte cao và byte thấp thành số nguyên có dấu 16 bit.
constexpr int16_t decodeSigned16(uint8_t high, uint8_t low)
{
    return static_cast<int16_t>((static_cast<uint16_t>(high) << 8) | low);
}

// Lấy khóa I²C rồi ghi một giá trị vào thanh ghi MPU6050.
esp_err_t writeRegister(uint8_t registerAddress, uint8_t value)
{
    BoardI2c::LockGuard lock(kI2cPort, pdMS_TO_TICKS(100));
    if (!lock.isLocked()) {
        return ESP_ERR_TIMEOUT;
    }

    const uint8_t data[] = {registerAddress, value};
    return BoardI2c::write(
        kI2cPort,
        MPU6050_ADDRESS,
        data,
        sizeof(data),
        pdMS_TO_TICKS(100));
}

} // namespace

// Kiểm tra mã nhận diện MPU6050 rồi ghi các thanh ghi cấu hình.
esp_err_t CrashDetector::initialize()
{
    available_ = false;
    rollInitialized_ = false;
    tiltTiming_ = false;
    const esp_err_t busErr = BoardI2c::initialize(kI2cPort);
    if (busErr != ESP_OK) {
        return busErr;
    }

    uint8_t deviceId = 0;
    esp_err_t err;
    {
        BoardI2c::LockGuard lock(kI2cPort, pdMS_TO_TICKS(100));
        if (!lock.isLocked()) {
            return ESP_ERR_TIMEOUT;
        }
        err = BoardI2c::writeRead(
            kI2cPort,
            MPU6050_ADDRESS,
            &kWhoAmIRegister,
            1,
            &deviceId,
            1,
            pdMS_TO_TICKS(100));
    }

    if (err != ESP_OK) {
        ESP_LOGW("CrashDetector", "MPU6050 WHO_AM_I read failed (%s); motor will be locked",
                 esp_err_to_name(err));
        return ESP_OK;
    }
    if ((deviceId & 0x7EU) != 0x68U) {
        ESP_LOGW("CrashDetector", "MPU6050 WHO_AM_I mismatch (0x%02X); motor will be locked",
                 static_cast<unsigned>(deviceId));
        return ESP_OK;
    }

    constexpr struct {
        uint8_t address;
        uint8_t value;
    } settings[] = {
        {0x6B, 0x00}, // PWR_MGMT_1 wakes the sensor.
        {0x1A, 0x05}, // CONFIG sets the digital low-pass filter.
        {0x1B, 0x00}, // GYRO_CONFIG selects +/-250 deg/s (131 LSB/deg/s).
        {0x1C, 0x00}, // ACCEL_CONFIG selects +/-2g.
    };
    for (const auto &setting : settings) {
        const esp_err_t writeErr = writeRegister(setting.address, setting.value);
        if (writeErr != ESP_OK) {
            return writeErr;
        }
    }
    available_ = true;
    return ESP_OK;
}

// Xác nhận xe ngã khi góc tilt duy trì từ ngưỡng trở lên đủ lâu.
esp_err_t CrashDetector::update(float *tiltDegrees, bool *crashDetected)
{
    if (tiltDegrees == nullptr || crashDetected == nullptr) {
        return ESP_ERR_INVALID_ARG;
    }

    *crashDetected = false;
    if (!available_) {
        *tiltDegrees = 0.0F;
        return ESP_OK;
    }

    const esp_err_t err = readOrientation(tiltDegrees);
    if (err != ESP_OK) {
        tiltTiming_ = false;
        rollInitialized_ = false;
        return err;
    }

    const TickType_t now = xTaskGetTickCount();
    if (*tiltDegrees >= kCrashTiltDegrees) {
        if (!tiltTiming_) {
            tiltTiming_ = true;
            tiltDetectedAt_ = now;
        }
        *crashDetected = (now - tiltDetectedAt_) >= pdMS_TO_TICKS(kCrashConfirmMs);
    } else {
        tiltTiming_ = false;
    }

    return ESP_OK;
}

// Đọc dữ liệu MPU6050 trong một lượt rồi tính tilt và roll đã lọc.
esp_err_t CrashDetector::readOrientation(float *tiltDegrees)
{
    // Coherent accel, temperature (unused), and gyro burst: 0x3B..0x48.
    uint8_t data[14] = {};
    {
        // Dedicated MPU bus: do not wait behind another owner in the control loop.
        BoardI2c::LockGuard lock(kI2cPort, 0);
        if (!lock.isLocked()) {
            return ESP_ERR_TIMEOUT;
        }
        esp_err_t err = BoardI2c::writeRead(
            kI2cPort,
            MPU6050_ADDRESS,
            &kAccelDataRegister,
            1,
            data,
            sizeof(data),
            pdMS_TO_TICKS(30));
        if (err != ESP_OK) {
            return err;
        }
    }

    const float accelX = decodeSigned16(data[0], data[1]);
    const float accelY = decodeSigned16(data[2], data[3]);
    const float accelZ = decodeSigned16(data[4], data[5]);

    if (accelX == 0.0F && accelY == 0.0F && accelZ == 0.0F) return ESP_ERR_INVALID_STATE;
    const float accelRoll = std::atan2(MPU_ROLL_USE_ACCEL_Y ? accelY : accelX, accelZ) * kRadiansToDegrees;
    const float gyroX = decodeSigned16(data[8], data[9]);
    const float gyroY = decodeSigned16(data[10], data[11]);
    const float rate = (MPU_ROLL_USE_ACCEL_Y ? gyroX : -gyroY) / 131.0F - MPU_ROLL_GYRO_BIAS_DPS;
    const TickType_t now = xTaskGetTickCount();
    const uint32_t elapsedMs = static_cast<TickType_t>(now - lastRollTick_) * portTICK_PERIOD_MS;
    if (!rollInitialized_ || elapsedMs > 100U) {
        // Never integrate a stale gyro sample across an outage or scheduler gap.
        rollDegrees_ = accelRoll;
        rollInitialized_ = true;
    } else if (elapsedMs > 0U) {
        const float dtMs = static_cast<float>(elapsedMs);
        const float prediction = wrapDegrees(rollDegrees_ + rate * dtMs / 1000.0F);
        const float normG = std::sqrt(accelX * accelX + accelY * accelY + accelZ * accelZ) / 16384.0F;
        // Reject large acceleration disturbances in the lamp filter only.
        // Near-1g acceleration in a sustained turn can still bias this estimate.
        const float correction = normG >= 0.8F && normG <= 1.2F
            ? dtMs / (MPU_ROLL_FILTER_MS + dtMs) : 0.0F;
        rollDegrees_ = wrapDegrees(prediction + correction * wrapDegrees(accelRoll - prediction));
    }
    lastRollTick_ = now;

    // Preserve Z's sign: upright=0, on its side=90, upside down=180 degrees.
    *tiltDegrees = std::atan2(std::sqrt((accelX * accelX) + (accelY * accelY)), accelZ) *
                   kRadiansToDegrees;
    return ESP_OK;
}
