#pragma once

#include <cstddef>
#include <cstdint>

#include "esp_err.h"

// Page-level EEPROM I/O. FlightRecorder owns the record format and scan.
class DataLogger {
    friend class FlightRecorder;
    esp_err_t readBytes(uint16_t address, uint8_t *data, size_t length);
    esp_err_t writeBytes(uint16_t address, const uint8_t *data, size_t length);
};
