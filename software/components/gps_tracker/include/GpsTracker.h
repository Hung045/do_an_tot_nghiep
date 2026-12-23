#pragma once

#include <cstddef>
#include <cstdint>

#include "ProjectTypes.h"
#include "GpsDiagnostics.h"
#include "esp_err.h"
#include "freertos/FreeRTOS.h"

// Đọc GPS qua UART và lưu vị trí, tốc độ, giờ UTC cùng trạng thái nhận dữ liệu.
class GpsTracker {
public:
    // Cấu hình UART và đặt lại trạng thái nhận GPS.
    esp_err_t initialize();
    // Đọc dữ liệu đang chờ và trả vị trí hợp lệ gần nhất.
    esp_err_t readFix(GpsFix *fix);
    // Lấy trạng thái GPS trong cùng tác vụ với readFix() để chia sẻ cho các tác vụ khác.
    GpsDiagnostics diagnostics() const;
    // Trả số mili giây kể từ khi nhận vị trí hợp lệ gần nhất.
    uint32_t fixAgeMs() const;
    // Trả giờ UTC khi dữ liệu thời gian GPS còn mới.
    uint32_t utcSeconds() const;

private:
    // Gom từng byte UART thành một câu NMEA.
    void consumeByte(uint8_t byte);
    // Kiểm tra và xử lý câu GGA hoặc RMC đã nhận đủ.
    void parseLine();

    char line_[128] = {};
    size_t lineLength_ = 0;
    GpsFix latestFix_ = {};
    TickType_t lastFixAt_ = 0;
    uint32_t utcSeconds_ = 0;
    TickType_t utcReceivedAt_ = 0;
    bool initialized_ = false;
    bool uartError_ = false;
    bool receivedAny_ = false;
    bool receivedNmea_ = false;
    bool receivedNavigation_ = false;
    bool receivedGga_ = false;
    TickType_t lastRxAt_ = 0;
    TickType_t lastNmeaAt_ = 0;
    TickType_t lastNavigationAt_ = 0;
    TickType_t lastGgaAt_ = 0;
    TickType_t lastSpeedAt_ = 0;
    GpsDiagnostics diagnostics_ = {};
};
