# Firmware và dashboard giám sát xe điện

Đây là bản phần mềm bàn giao của đồ án tốt nghiệp. Firmware ESP32 điều khiển motor và đèn trên sa bàn, ghi nhật ký EEPROM, đọc GPS và gửi dữ liệu đến dashboard qua Wi‑Fi/MQTT.

- [Đặc tả hệ thống](SPEC.md) — Trạng thái điều khiển, chu kỳ xử lý và định dạng nhật ký.
- [Tài liệu phần cứng](../hardware/readme.md) — Schematic, PCB Altium và kết nối. Tra thông số đang dùng trong [BoardConfig.h](components/board_config/include/BoardConfig.h).
- [Báo cáo đồ án](../report/DATN_D22_NguyenDinhHung_TranAnhHoc.pdf) — Thiết kế, thử nghiệm và phạm vi của nguyên mẫu.

| Thư mục | Nội dung |
| --- | --- |
| `main/` | Khởi tạo firmware và điều phối các tác vụ FreeRTOS. |
| `components/` | Các module điều khiển, cảm biến, lưu trữ và kết nối. |
| `web/` | Dashboard web tĩnh. |
| `tools/` | Công cụ xuất nhật ký EEPROM sang CSV và Excel. |
| `tests/` | Kiểm thử MotorController trên máy tính. |

## Build và nạp ESP32

1. Mở thư mục `software` bằng VS Code cùng extension ESP-IDF. Project dùng **ESP-IDF 5.5.5**, target `esp32` và cấu hình flash mặc định 4 MB trong `sdkconfig.defaults`.
2. Nếu dùng dashboard, mở **ESP-IDF: SDK Configuration Editor → Vehicle telemetry**. Nhập SSID và mật khẩu Wi‑Fi 2,4 GHz, rồi điền URI broker theo mục bên dưới. Có thể để trống URI để kiểm tra riêng Wi‑Fi.
3. Chọn cổng COM và lần lượt dùng các nút **Build**, **Flash**, **Monitor**. Hoặc chạy lệnh trong **ESP-IDF Terminal** tại thư mục `software`:

   ```powershell
   idf.py build
   idf.py -p COM9 flash monitor
   ```

   Thay `COM9` bằng cổng thực tế. Nếu dùng thư mục build riêng, thêm cùng tham số `-B` cho cả build và flash. Ví dụ `idf.py -B build/verified build` và `idf.py -B build/verified -p COM9 flash monitor`.

## Chạy dashboard

1. Kết nối ESP32, laptop và điện thoại (nếu dùng) vào cùng một Wi‑Fi riêng. Trên laptop, chạy `ipconfig` để lấy IPv4 của card Wi‑Fi. Đặt **MQTT broker URI** trong cấu hình ESP32 thành `mqtt://<IPv4-laptop>:1883`. Build và nạp lại khi thay đổi cấu hình.
2. Chạy Mosquitto trên laptop với hai listener sau. Cấu hình cho phép truy cập ẩn danh dành cho mạng thử nghiệm riêng. [Tài liệu Mosquitto](https://mosquitto.org/man/mosquitto-conf-5.html)

   ```conf
   listener 1883 0.0.0.0
   protocol mqtt
   listener 9001 0.0.0.0
   protocol websockets
   allow_anonymous true
   ```

3. Mở PowerShell tại `software` và chạy HTTP server:

   ```powershell
   python -m http.server 8000 --bind 0.0.0.0 --directory web
   ```

4. Trên laptop mở `http://127.0.0.1:8000/`. Trên điện thoại mở `http://<IPv4-laptop>:8000/`. Giữ laptop chạy Mosquitto và HTTP server. Trình duyệt truy cập cổng `8000` để tải trang rồi dùng cổng `9001` để nhận MQTT qua WebSocket. MQTT.js và lớp bản đồ cần truy cập Internet để tải.
5. Đợi Monitor hiện `Connected to MQTT broker` và dashboard hiện **Broker đã kết nối · đang nghe telemetry**. Mục **Chi tiết kỹ thuật** hiển thị thời gian hoạt động, tình trạng EEPROM và bản tin gần nhất để đối chiếu với Monitor.

Trên Windows, dùng quy tắc tường lửa mạng **Private** cho Wi‑Fi riêng tin cậy. Cổng `1883` dành cho ESP32 gửi MQTT. Cổng `8000` và `9001` cần truy cập từ điện thoại khi xem qua mạng nội bộ. Khi đổi Wi‑Fi, kiểm tra lại địa chỉ laptop và sửa URI broker nếu IP thay đổi. Nếu trang mở nhưng thiếu dữ liệu, kiểm tra cổng WebSocket `9001` và kết nối MQTT của ESP32.

## Đọc dữ liệu giám sát

- **Động cơ và servo.** PWM, relay và góc servo là lệnh điều khiển. Theo cấu hình mặc định, roll ổn định ở +20° cho góc mục tiêu khoảng 110°, roll −20° cho khoảng 70°. Khi dựng thẳng, mục tiêu về 90°.
- **GPS.** `NO_DATA` là chưa nhận byte UART, `INVALID_NMEA` là chưa có câu NMEA hợp lệ gần đây, `NO_NAV` là chưa có GGA/RMC gần đây, `NO_FIX` là chưa xác định được vị trí và `STALE` là dữ liệu đã cũ. Tốc độ hiển thị theo km/h khi có GPS hợp lệ.
- **Pin.** INA219 shunt R100 đo dòng toàn mạch với dấu dương theo chiều xả. SOC theo điện áp dùng mốc 9,6–12,6 V. `DATA_UNAVAILABLE` báo thiếu số đo nguồn hợp lệ. SOH nằm ngoài phạm vi kết quả của đồ án và được để trống khi thiếu giá trị dung lượng thực đo.

## Xuất EEPROM

Đóng ESP-IDF Monitor để giải phóng cổng COM. Từ thư mục `software`, chạy:

```powershell
python -m pip install pyserial
python tools/eeprom_to_excel.py --port COM9
```

Công cụ lưu file `.xlsx` và log gốc trong `exports/`. Sử dụng lệnh `eeprom dump` trong Monitor nếu cần đọc CSV trực tiếp. Từ file log đã thu, có thể xuất lại bằng:

```powershell
python tools/eeprom_to_excel.py --log monitor.txt -o eeprom.xlsx
python tools/export_eeprom.py monitor.txt -o eeprom.csv
```

Năm dòng đầu dưới tiêu đề dành cho các phiên khởi động gần nhất. Cột `time` dùng giờ Việt Nam và cột `gps_map_url` chứa vị trí GPS đầu tiên của phiên khi có fix. Cột `diagnostics` giải thích các bản ghi chẩn đoán. Sau sự cố, vòng mẫu tự mở lại khi xe chạy và các mẫu `RUNNING` tiếp tục được ghi mỗi 5 giây. Lần xuất tiếp theo sẽ đưa các mẫu mới vào Excel. Lệnh `eeprom arm` vẫn cho phép mở vòng ghi thủ công.

## Trình diễn trên sa bàn

1. Kiểm tra các trạng thái `LOCKED → READY → RELAY_WAIT → RUNNING`, rồi trả ga thấp để quan sát lệnh dừng.
2. Thay đổi ánh sáng và góc nghiêng để xem đèn và servo. Đối chiếu cảnh báo sự cố trên Monitor với dashboard.
3. Kiểm tra vị trí GPS, tốc độ và dữ liệu INA219 khi có số đo hợp lệ. Xuất EEPROM và đối chiếu giờ, vị trí cùng nguyên nhân chuyển trạng thái với log.

Lưu `sdkconfig.defaults`, CMake và Kconfig trong Git. Giữ thư mục build, file `sdkconfig` và cấu hình Wi‑Fi thực tế ở máy đang thử.
