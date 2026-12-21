#include "DataLogger.h"

#include <algorithm>
#include <cstring>

#include "BoardConfig.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

namespace {
constexpr i2c_port_t kI2cPort = DEMO_AUX_I2C_PORT;
constexpr uint32_t kWriteCycleDelayMs = 22;
} // namespace

esp_err_t DataLogger::readBytes(uint16_t address, uint8_t *data, size_t length)
{
    if (data == nullptr || length == 0U ||
        (static_cast<size_t>(address) + length) > DEMO_AT24C512_CAPACITY_BYTES) {
        return ESP_ERR_INVALID_ARG;
    }

    BoardI2c::LockGuard lock(kI2cPort, pdMS_TO_TICKS(250));
    if (!lock.isLocked()) {
        return ESP_ERR_TIMEOUT;
    }

    const uint8_t addressBytes[] = {
        static_cast<uint8_t>(address >> 8),
        static_cast<uint8_t>(address & 0xFFU),
    };
    return BoardI2c::writeRead(
        kI2cPort,
        DEMO_AT24C512_ADDRESS,
        addressBytes,
        sizeof(addressBytes),
        data,
        length,
        pdMS_TO_TICKS(200));
}

esp_err_t DataLogger::writeBytes(
    uint16_t address,
    const uint8_t *data,
    size_t length)
{
    if (data == nullptr || length == 0U ||
        (static_cast<size_t>(address) + length) > DEMO_AT24C512_CAPACITY_BYTES) {
        return ESP_ERR_INVALID_ARG;
    }

    while (length > 0U) {
        const size_t pageOffset = address % DEMO_AT24C512_PAGE_SIZE_BYTES;
        const size_t pageSpace = DEMO_AT24C512_PAGE_SIZE_BYTES - pageOffset;
        const size_t chunkLength = std::min(length, pageSpace);

        uint8_t transaction[DEMO_AT24C512_PAGE_SIZE_BYTES + 2U] = {};
        transaction[0] = static_cast<uint8_t>(address >> 8);
        transaction[1] = static_cast<uint8_t>(address & 0xFFU);
        std::memcpy(transaction + 2, data, chunkLength);

        {
            BoardI2c::LockGuard lock(kI2cPort, pdMS_TO_TICKS(250));
            if (!lock.isLocked()) {
                return ESP_ERR_TIMEOUT;
            }

            const esp_err_t err = BoardI2c::write(
                kI2cPort,
                DEMO_AT24C512_ADDRESS,
                transaction,
                chunkLength + 2U,
                pdMS_TO_TICKS(200));
            if (err != ESP_OK) {
                return err;
            }
        }
        // Allow a margin beyond the AT24C512N's specified write-cycle time.
        // A fixed delay avoids probe transactions on the shared sensor bus.
        vTaskDelay(pdMS_TO_TICKS(kWriteCycleDelayMs) + 1);

        address = static_cast<uint16_t>(address + chunkLength);
        data += chunkLength;
        length -= chunkLength;
    }
    return ESP_OK;
}
