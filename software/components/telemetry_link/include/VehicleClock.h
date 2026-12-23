#pragma once
#include <cstdint>
namespace VehicleClock {
// Khởi động hoặc khởi động lại đồng bộ giờ qua NTP khi có IP.
void startNtp();
// Kiểm tra và ghi log trạng thái chờ NTP trong telemetryTask mà không chặn tác vụ.
void poll();
// Nhận giờ UTC từ GPS để dùng khi thiếu giờ NTP mới.
void offerGps(uint32_t utcSeconds);
// Trả giờ Unix theo UTC hoặc 0 nếu chưa có giờ hợp lệ.
uint32_t now();
}
