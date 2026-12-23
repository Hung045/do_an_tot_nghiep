#pragma once

#include <cstddef>
#include <cstdint>

#include "esp_err.h"

// Đọc và ghi byte trên EEPROM cho FlightRecorder.
class DataLogger {
    friend class FlightRecorder;
    // Đọc một dãy byte bắt đầu từ địa chỉ EEPROM đã cho.
    esp_err_t readBytes(uint16_t address, uint8_t *data, size_t length);
    // Ghi một dãy byte, tự chia theo ranh giới từng trang EEPROM.
    esp_err_t writeBytes(uint16_t address, const uint8_t *data, size_t length);
};
