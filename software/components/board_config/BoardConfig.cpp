#include "BoardConfig.h"

#include <atomic>
#include <algorithm>
#include "esp_log.h"
#include "freertos/task.h"

namespace BoardI2c {
namespace {

struct BusState {
    std::atomic<SemaphoreHandle_t> mutex{nullptr};
    i2c_master_bus_handle_t handle = nullptr; // All state protected by bus mutex.
    i2c_master_dev_handle_t devices[128] = {};
    bool coolingDown = false;
    TickType_t failedAt = 0;
    uint32_t errorCount = 0;
    uint32_t pendingErrors = 0;
    bool reportedError = false;
    TickType_t lastReportAt = 0;
};

BusState buses[2];
static_assert(DEMO_MPU_I2C_PORT == I2C_NUM_0 && DEMO_AUX_I2C_PORT == I2C_NUM_1);
constexpr gpio_num_t assignedPins[] = {
    DEMO_MPU_I2C_SDA_GPIO, DEMO_MPU_I2C_SCL_GPIO,
    DEMO_AUX_I2C_SDA_GPIO, DEMO_AUX_I2C_SCL_GPIO,
    DEMO_THROTTLE_GPIO, DEMO_MOTOR_PWM_GPIO, DEMO_HEADLIGHT_PWM_GPIO,
    DEMO_RELAY_GPIO, DEMO_GPS_UART_TX_GPIO, DEMO_GPS_UART_RX_GPIO,
    DEMO_HEADLIGHT_SERVO_GPIO
};
// Kiểm tra tại thời điểm biên dịch để các thiết bị không dùng trùng chân GPIO.
constexpr bool pinsAreUnique()
{
    for (unsigned i = 0; i < sizeof(assignedPins) / sizeof(assignedPins[0]); ++i) {
        for (unsigned j = i + 1; j < sizeof(assignedPins) / sizeof(assignedPins[0]); ++j) {
            if (assignedPins[i] == assignedPins[j]) return false;
        }
    }
    return true;
}
static_assert(pinsAreUnique(), "I2C pins conflict with another peripheral");

// Chỉ chấp nhận hai cổng I2C đã cấu hình cho bo mạch.
bool validPort(i2c_port_t port)
{
    return port == DEMO_MPU_I2C_PORT || port == DEMO_AUX_I2C_PORT;
}

} // namespace

// Lấy hoặc tạo mutex dùng chung cho cổng I2C.
SemaphoreHandle_t getMutex(i2c_port_t port)
{
    if (!validPort(port)) return nullptr;
    auto &slot = buses[static_cast<unsigned>(port)].mutex;
    SemaphoreHandle_t mutex = slot.load();
    if (mutex == nullptr) {
        // Allocate outside a critical section. If another task wins the race,
        // discard our unused mutex and use the already-published one.
        SemaphoreHandle_t candidate = xSemaphoreCreateMutex();
        if (candidate == nullptr) return nullptr;
        if (slot.compare_exchange_strong(mutex, candidate)) {
            mutex = candidate;
        } else {
            vSemaphoreDelete(candidate);
        }
    }
    return mutex;
}

// Khởi tạo bus I2C với cặp chân tương ứng và kiểm tra trạng thái đường truyền.
esp_err_t initialize(i2c_port_t port)
{
    if (!validPort(port)) return ESP_ERR_INVALID_ARG;
    if (getMutex(port) == nullptr) return ESP_ERR_NO_MEM;
    LockGuard lock(port, pdMS_TO_TICKS(500));
    if (!lock.isLocked()) return ESP_ERR_TIMEOUT;
    auto &bus = buses[static_cast<unsigned>(port)];
    if (bus.handle != nullptr) return ESP_OK;

    const bool isMpu = port == DEMO_MPU_I2C_PORT;
    i2c_master_bus_config_t config = {};
    config.i2c_port = port;
    config.sda_io_num = isMpu ? DEMO_MPU_I2C_SDA_GPIO : DEMO_AUX_I2C_SDA_GPIO;
    config.scl_io_num = isMpu ? DEMO_MPU_I2C_SCL_GPIO : DEMO_AUX_I2C_SCL_GPIO;
    config.clk_source = I2C_CLK_SRC_DEFAULT;
    config.glitch_ignore_cnt = 7;
    config.flags.enable_internal_pullup = true;

    const esp_err_t err = i2c_new_master_bus(&config, &bus.handle);
    if (err != ESP_OK) {
        // Do not hide a failed/foreign driver installation or mark it ready.
        ESP_LOGE("BoardI2c", "I2C%d init failed: %s", static_cast<int>(port), esp_err_to_name(err));
        return err;
    }
    ESP_LOGI("BoardI2c", "I2C%d new master driver %s: SDA=%d SCL=%d, %lu Hz",
             static_cast<int>(port), isMpu ? "MPU6050" : "BH1750/EEPROM/INA219",
             config.sda_io_num, config.scl_io_num,
             static_cast<unsigned long>(DEMO_I2C_FREQUENCY_HZ));
    const int sdaLevel = gpio_get_level(config.sda_io_num);
    const int sclLevel = gpio_get_level(config.scl_io_num);
    if (sdaLevel == 0 || sclLevel == 0) {
        ESP_LOGW("BoardI2c", "I2C%d BUS NOT IDLE after init: SDA%d=%d SCL%d=%d; check short, wiring, pull-ups, or a device holding the line",
                 static_cast<int>(port), config.sda_io_num, sdaLevel,
                 config.scl_io_num, sclLevel);
    } else {
        ESP_LOGI("BoardI2c", "I2C%d idle lines HIGH: SDA%d=%d SCL%d=%d",
                 static_cast<int>(port), config.sda_io_num, sdaLevel,
                 config.scl_io_num, sclLevel);
    }
    return ESP_OK;
}

namespace {
// Lấy hoặc đăng ký thiết bị theo địa chỉ; tạm từ chối nếu bus đang chờ sau lỗi.
// Hàm này được gọi khi bên ngoài đã giữ khóa của bus.
esp_err_t deviceFor(i2c_port_t port, uint8_t address, i2c_master_dev_handle_t *device)
{
    if (!validPort(port) || address > 0x7f) return ESP_ERR_INVALID_ARG;
    auto &bus = buses[static_cast<unsigned>(port)];
    if (!bus.handle) return ESP_ERR_INVALID_STATE;
    const TickType_t cooldown = pdMS_TO_TICKS(port == DEMO_MPU_I2C_PORT ? 20 : 100);
    if (bus.coolingDown && static_cast<TickType_t>(xTaskGetTickCount() - bus.failedAt) < cooldown)
        return ESP_ERR_TIMEOUT;
    bus.coolingDown = false;
    if (!bus.devices[address]) {
        i2c_device_config_t config = {};
        config.dev_addr_length = I2C_ADDR_BIT_LEN_7;
        config.device_address = address;
        config.scl_speed_hz = DEMO_I2C_FREQUENCY_HZ;
        const esp_err_t err = i2c_master_bus_add_device(bus.handle, &config, &bus.devices[address]);
        if (err != ESP_OK) return err;
    }
    *device = bus.devices[address];
    return ESP_OK;
}

// Ghi nhận kết quả giao dịch, giới hạn log lỗi và đặt thời gian chờ khi bus lỗi.
esp_err_t finish(i2c_port_t port, uint8_t address, const char *operation,
                 TickType_t startedAt, int sdaBefore, int sclBefore,
                 esp_err_t err)
{
    auto &bus = buses[static_cast<unsigned>(port)];
    const TickType_t now = xTaskGetTickCount();
    if (err != ESP_OK) {
        // IDF 5.5 can report a hardware I2C timeout as INVALID_STATE. Back off
        // on either result so a wedged bus is not hammered by every sensor task.
        if (err == ESP_ERR_TIMEOUT || err == ESP_ERR_INVALID_STATE) {
            bus.coolingDown = true;
            bus.failedAt = now;
        }
        ++bus.errorCount;
        ++bus.pendingErrors;
        if (!bus.reportedError || static_cast<TickType_t>(now-bus.lastReportAt) >= pdMS_TO_TICKS(2000)) {
            const bool mpu = port == DEMO_MPU_I2C_PORT;
            const gpio_num_t sda = mpu ? DEMO_MPU_I2C_SDA_GPIO : DEMO_AUX_I2C_SDA_GPIO;
            const gpio_num_t scl = mpu ? DEMO_MPU_I2C_SCL_GPIO : DEMO_AUX_I2C_SCL_GPIO;
            const int sdaAfter = gpio_get_level(sda);
            const int sclAfter = gpio_get_level(scl);
            const char *lineDiagnosis =
                sdaBefore == 0 ? "SDA_LOW_BEFORE_TRANSFER" :
                sclBefore == 0 ? "SCL_LOW_BEFORE_TRANSFER" :
                sdaAfter == 0 ? "SDA_WENT_LOW_DURING_TRANSFER" :
                sclAfter == 0 ? "SCL_WENT_LOW_DURING_TRANSFER" :
                "LINES_HIGH_CHECK_DEVICE_ACK_OR_SIGNAL_QUALITY";
            ESP_LOGW("BoardI2c", "I2C%d ERROR addr=0x%02X op=%s err=%s elapsed=%lu ms | pre[SDA%d=%d SCL%d=%d] post[SDA=%d SCL=%d] diagnosis=%s | total=%lu",
                     static_cast<int>(port), address, operation, esp_err_to_name(err),
                     static_cast<unsigned long>((now-startedAt)*portTICK_PERIOD_MS),
                     static_cast<int>(sda), sdaBefore, static_cast<int>(scl), sclBefore,
                     sdaAfter, sclAfter, lineDiagnosis,
                     static_cast<unsigned long>(bus.errorCount));
            bus.reportedError = true;
            bus.lastReportAt = now;
        }
    } else if (err == ESP_OK && bus.pendingErrors) {
        ESP_LOGI("BoardI2c", "I2C%d transfer OK addr=0x%02X after %lu error(s); total=%lu",
                 static_cast<int>(port), address, static_cast<unsigned long>(bus.pendingErrors),
                 static_cast<unsigned long>(bus.errorCount));
        bus.pendingErrors = 0;
    }
    // No retry loops or driver delete/reset while tasks are using device handles.
    return err;
}

// Đổi tick sang mili giây và giới hạn thời gian chờ trong khoảng 1–1000 ms.
int timeoutMs(TickType_t ticks)
{
    // Never pass -1 (wait forever), even if a caller supplies portMAX_DELAY.
    return static_cast<int>(std::min<uint64_t>(1000, std::max<uint64_t>(1,
        static_cast<uint64_t>(ticks) * portTICK_PERIOD_MS)));
}
}

// Gửi dữ liệu đến thiết bị trên bus khi bên gọi đã giữ khóa.
esp_err_t write(i2c_port_t port, uint8_t address, const uint8_t *data, size_t size, TickType_t timeout)
{
    if (!data || !size) return ESP_ERR_INVALID_ARG;
    i2c_master_dev_handle_t device = nullptr;
    const esp_err_t err = deviceFor(port, address, &device);
    if (err != ESP_OK) return err;
    const TickType_t startedAt = xTaskGetTickCount();
    const bool mpu = port == DEMO_MPU_I2C_PORT;
    const gpio_num_t sda = mpu ? DEMO_MPU_I2C_SDA_GPIO : DEMO_AUX_I2C_SDA_GPIO;
    const gpio_num_t scl = mpu ? DEMO_MPU_I2C_SCL_GPIO : DEMO_AUX_I2C_SCL_GPIO;
    const int sdaBefore = gpio_get_level(sda);
    const int sclBefore = gpio_get_level(scl);
    const esp_err_t transferErr = i2c_master_transmit(device, data, size, timeoutMs(timeout));
    return finish(port, address, "WRITE", startedAt, sdaBefore, sclBefore, transferErr);
}

// Đọc dữ liệu từ thiết bị trên bus khi bên gọi đã giữ khóa.
esp_err_t read(i2c_port_t port, uint8_t address, uint8_t *data, size_t size, TickType_t timeout)
{
    if (!data || !size) return ESP_ERR_INVALID_ARG;
    i2c_master_dev_handle_t device = nullptr;
    const esp_err_t err = deviceFor(port, address, &device);
    if (err != ESP_OK) return err;
    const TickType_t startedAt = xTaskGetTickCount();
    const bool mpu = port == DEMO_MPU_I2C_PORT;
    const gpio_num_t sda = mpu ? DEMO_MPU_I2C_SDA_GPIO : DEMO_AUX_I2C_SDA_GPIO;
    const gpio_num_t scl = mpu ? DEMO_MPU_I2C_SCL_GPIO : DEMO_AUX_I2C_SCL_GPIO;
    const int sdaBefore = gpio_get_level(sda);
    const int sclBefore = gpio_get_level(scl);
    const esp_err_t transferErr = i2c_master_receive(device, data, size, timeoutMs(timeout));
    return finish(port, address, "READ", startedAt, sdaBefore, sclBefore, transferErr);
}

// Ghi rồi đọc dữ liệu trong cùng giao dịch khi bên gọi đã giữ khóa.
esp_err_t writeRead(i2c_port_t port, uint8_t address, const uint8_t *tx, size_t txSize,
                    uint8_t *rx, size_t rxSize, TickType_t timeout)
{
    if (!tx || !txSize || !rx || !rxSize) return ESP_ERR_INVALID_ARG;
    i2c_master_dev_handle_t device = nullptr;
    const esp_err_t err = deviceFor(port, address, &device);
    if (err != ESP_OK) return err;
    const TickType_t startedAt = xTaskGetTickCount();
    const bool mpu = port == DEMO_MPU_I2C_PORT;
    const gpio_num_t sda = mpu ? DEMO_MPU_I2C_SDA_GPIO : DEMO_AUX_I2C_SDA_GPIO;
    const gpio_num_t scl = mpu ? DEMO_MPU_I2C_SCL_GPIO : DEMO_AUX_I2C_SCL_GPIO;
    const int sdaBefore = gpio_get_level(sda);
    const int sclBefore = gpio_get_level(scl);
    const esp_err_t transferErr =
        i2c_master_transmit_receive(device, tx, txSize, rx, rxSize, timeoutMs(timeout));
    return finish(port, address, "WRITE_READ", startedAt, sdaBefore, sclBefore, transferErr);
}

} // namespace BoardI2c
