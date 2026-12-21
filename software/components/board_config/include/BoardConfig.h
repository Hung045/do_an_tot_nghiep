#pragma once

#include "driver/gpio.h"

// Classic ESP32: GPIO33 = ADC1 channel 5. Keep channel and GPIO in sync.
#define DEMO_THROTTLE_ADC_CHANNEL    ADC_CHANNEL_5
#define DEMO_THROTTLE_GPIO           GPIO_NUM_33

#define DEMO_THROTTLE_ADC_MIN        0
#define DEMO_THROTTLE_ADC_MAX        4095

#define DEMO_MOTOR_PWM_GPIO          GPIO_NUM_32
#define DEMO_HEADLIGHT_PWM_GPIO      GPIO_NUM_25
#define DEMO_RELAY_GPIO              GPIO_NUM_26

// Positional MG90S, using a nominal pulse mapping; confirm actual angles on hardware.
// Independent LEDC timer at 50 Hz; nominal 0..180 degrees maps to 500..2500 us.
// Center is 1500 us. Calibrate actual angles and mechanical clearance.
#define DEMO_HEADLIGHT_SERVO_GPIO     GPIO_NUM_27
#define DEMO_SERVO_CENTER_DEG         90.0F
#define DEMO_SERVO_MIN_DEG            20.0F
#define DEMO_SERVO_MAX_DEG            160.0F
#define DEMO_SERVO_MIN_PULSE_US       500U
#define DEMO_SERVO_MAX_PULSE_US       2500U
#define DEMO_SERVO_GAIN               1.0F
#define DEMO_SERVO_DIRECTION          -1
#define DEMO_SERVO_ROLL_ZERO_DEG      0.0F
#define DEMO_SERVO_DEADBAND_DEG       0.5F
#define DEMO_SERVO_CENTER_EXIT_DEG    1.0F
#define DEMO_SERVO_TARGET_HYST_DEG    0.25F
#define DEMO_SERVO_RATE_DEG_PER_SEC   50.0F
#define DEMO_SERVO_FILTER_MS          40.0F
// MPU mounting: X forward, Y lateral, Z up. Set 0 to use X as lateral axis.
#define DEMO_MPU_ROLL_USE_Y           1
// Single-axis roll estimate: gyro fast response, accelerometer drift correction.
#define DEMO_MPU_ROLL_FILTER_MS       500.0F
// Bias in signed roll-rate coordinates (gyro X, or -gyro Y for alternate axis).
#define DEMO_MPU_ROLL_GYRO_BIAS_DPS   0.0F

// MPU6050 has a dedicated hardware bus; slow peripherals share I2C1.
#define DEMO_MPU_I2C_PORT            I2C_NUM_0
#define DEMO_MPU_I2C_SDA_GPIO        GPIO_NUM_21
#define DEMO_MPU_I2C_SCL_GPIO        GPIO_NUM_22
#define DEMO_AUX_I2C_PORT            I2C_NUM_1
#define DEMO_AUX_I2C_SDA_GPIO        GPIO_NUM_18
#define DEMO_AUX_I2C_SCL_GPIO        GPIO_NUM_19

#define DEMO_GPS_UART_PORT           2
#define DEMO_GPS_UART_TX_GPIO        GPIO_NUM_17
#define DEMO_GPS_UART_RX_GPIO        GPIO_NUM_16
#define DEMO_GPS_BAUD_RATE           9600

#define DEMO_I2C_FREQUENCY_HZ        100000

#define DEMO_BH1750_ADDRESS          0x23
#define DEMO_MPU6050_ADDRESS         0x68
#define DEMO_INA219_ADDRESS          0x40
#define DEMO_AT24C512_ADDRESS        0x50

// R100 = 100 mOhm. 3.2 A produces 320 mV; INA219 PGA set to +/-320 mV.
// Measurement scaling only: this does not limit motor current.
#define DEMO_INA219_SHUNT_MICRO_OHMS 100000
#define DEMO_INA219_MAX_CURRENT_MILLIAMPS 3200
// Wiring: battery + -> VIN-, VIN+ -> vehicle/load. Reverse the INA219's
// signed shunt-current reading so discharge remains positive in firmware.
#define DEMO_INA219_CURRENT_SIGN     -1
// Exponential moving-average weight for current Monitor/MQTT values.
// 35 means a new sample contributes 35%; a zero-current sample resets at once.
#define DEMO_INA219_CURRENT_FILTER_PERCENT 35

#define DEMO_AT24C512_CAPACITY_BYTES     65536U
#define DEMO_AT24C512_PAGE_SIZE_BYTES    128U
#define DEMO_AT24C512_ADDRESS_BYTES      2U

#define DEMO_BATTERY_SERIES_CELLS        3
#define DEMO_BATTERY_EMPTY_MILLIVOLTS    9600
#define DEMO_BATTERY_NOMINAL_MILLIVOLTS  11100
#define DEMO_BATTERY_FULL_MILLIVOLTS     12600

// User's 18650 3S pack label: 10800 mAh. Series cells do not add Ah.
// Voltage endpoints above are a rough display scale, NOT protection thresholds.
#define DEMO_BATTERY_DESIGN_CAPACITY_MAH 10800.0F
// Positive value overrides saved NVS calibration; 0 loads NVS if available.
#define DEMO_BATTERY_MEASURED_CAPACITY_MAH 0.0F
// User confirmed INA219 moved to the whole-pack current path.
#define DEMO_BATTERY_CURRENT_MEASURES_WHOLE_PACK 1
// Optional whole-pack initial reference. -1 waits for a full/resume command.
// Prefer -1: confirm full/resume via battery commands instead of assuming SOC on every reset.
// Runtime checkpoints and measured capacity use NVS, separate from EEPROM logs.
#define DEMO_BATTERY_INITIAL_SOC_PERCENT -1.0F
#define DEMO_BATTERY_CURRENT_OFFSET_MA   0.0F
// PowerMonitor normalizes the configured INA219 wiring so discharge is positive.
#define DEMO_BATTERY_DISCHARGE_SIGN      1
#define DEMO_BATTERY_MAX_SAMPLE_GAP_MS   2500U

// ESP32 -> C1815 -> relay module: GPIO high commands relay ON.
#define DEMO_RELAY_ACTIVE_LEVEL          1

// Diagnostic frequency for the LR7843 module; confirm output on hardware.
#define DEMO_PWM_FREQUENCY_HZ            1000
#define DEMO_PWM_RESOLUTION_BITS         10

#ifdef __cplusplus
#include <cstddef>
#include "driver/i2c_master.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

namespace BoardI2c {

// Khởi tạo bus I2C theo cổng; có thể thử lại nếu lần khởi tạo trước thất bại.
esp_err_t initialize(i2c_port_t port);
// Ghi dữ liệu tới địa chỉ thiết bị; bên gọi phải giữ LockGuard của bus.
// Thời gian chờ tính bằng tick của FreeRTOS.
esp_err_t write(i2c_port_t port, uint8_t address, const uint8_t *data, size_t size, TickType_t timeout);
// Đọc dữ liệu từ thiết bị; bên gọi phải giữ LockGuard của bus.
esp_err_t read(i2c_port_t port, uint8_t address, uint8_t *data, size_t size, TickType_t timeout);
// Ghi rồi đọc trong cùng giao dịch I2C; bên gọi phải giữ LockGuard của bus.
esp_err_t writeRead(i2c_port_t port, uint8_t address, const uint8_t *tx, size_t txSize,
                    uint8_t *rx, size_t rxSize, TickType_t timeout);
// Lấy hoặc tạo mutex của cổng; không khởi tạo bus và không tự khóa mutex.
SemaphoreHandle_t getMutex(i2c_port_t port);

class LockGuard {
public:
    // Lấy khóa bus và chờ tối đa timeoutTicks; kiểm tra kết quả bằng isLocked().
    explicit LockGuard(i2c_port_t port, TickType_t timeoutTicks = pdMS_TO_TICKS(200))
        : mutex_(getMutex(port)), locked_(false)
    {
        if (mutex_ != nullptr) {
            locked_ = (xSemaphoreTake(mutex_, timeoutTicks) == pdTRUE);
        }
    }

    // Tự trả khóa khi đối tượng hết phạm vi nếu trước đó đã lấy khóa thành công.
    ~LockGuard()
    {
        if (locked_ && mutex_ != nullptr) {
            xSemaphoreGive(mutex_);
        }
    }

    LockGuard(const LockGuard &) = delete;
    LockGuard &operator=(const LockGuard &) = delete;

    // Cho biết đối tượng đã lấy được khóa bus hay chưa.
    bool isLocked() const { return locked_; }

private:
    SemaphoreHandle_t mutex_;
    bool locked_;
};

} // namespace BoardI2c
#endif
