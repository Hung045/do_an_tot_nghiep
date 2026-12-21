# Firmware và dashboard giám sát xe điện

Firmware ESP32 đọc cảm biến, điều khiển motor và đèn trên sa bàn, ghi nhật ký EEPROM và gửi dữ liệu đến dashboard qua Wi-Fi/MQTT. Dashboard chỉ giám sát. Xem [SPEC.md](SPEC.md) để biết hành vi và tiêu chí kiểm thử, [tài liệu phần cứng](../hardware/readme.md) để đấu nối và [BoardConfig.h](components/board_config/include/BoardConfig.h) để tra cấu hình thực tế trong code.

## Build và nạp ESP32

1. Mở thư mục `software` bằng VS Code với ESP-IDF 5.5.5. Target là `esp32`, flash mặc định 4 MB trong `sdkconfig.defaults`.
2. Nếu dùng dashboard, chạy `idf.py menuconfig` hoặc mở **ESP-IDF: SDK Configuration Editor**. Trong **Vehicle telemetry**, nhập SSID, mật khẩu Wi-Fi 2,4 GHz và URI broker theo hướng dẫn bên dưới. Để trống URI khi chỉ muốn thử Wi-Fi. Khi đổi cấu hình, build và nạp lại.
3. Chọn đúng cổng COM. Trong ESP-IDF Terminal tại `software`, chạy:

   ```powershell
   idf.py build
   idf.py -p COM9 flash monitor
   ```

   Thay `COM9` bằng cổng của bạn. Có thể dùng các nút **Build**, **Flash** và **Monitor** trong VS Code.

Nếu CMake báo cache cũ hoặc dùng sai toolchain, có thể build vào thư mục mới bằng `idf.py -B build/verified build`. Nạp và mở Monitor từ đúng thư mục đó với `idf.py -B build/verified -p COM9 flash monitor`.

## Chạy dashboard

ESP32 gửi MQTT vào Mosquitto trên máy tính. Trình duyệt tải trang từ HTTP server trên cùng máy và nhận MQTT qua WebSocket.

1. Cho ESP32 và máy tính kết nối cùng một mạng nội bộ tin cậy. Chạy `ipconfig` trên máy tính để lấy IPv4 của card Wi-Fi đang dùng. Đặt **MQTT broker URI** trong firmware thành `mqtt://<IPv4-máy-tính>:1883`.
2. Thêm hai listener vào cấu hình Mosquitto, rồi khởi động lại broker với cấu hình đó:

   ```text
   listener 1883 0.0.0.0
   protocol mqtt
   listener 9001 0.0.0.0
   protocol websockets
   allow_anonymous true
   ```

   Dùng cấu hình này trên mạng thử nghiệm riêng và giữ các cổng trong mạng nội bộ. Trên Windows, cho phép Mosquitto/Python trên kết nối Private của mạng thử nghiệm nếu cần. Xem [cấu hình Mosquitto](https://mosquitto.org/man/mosquitto-conf-5.html).

3. Từ thư mục `software`, mở PowerShell khác để phục vụ trang web:

   ```powershell
   python -m http.server 8000 --bind 0.0.0.0 --directory web
   ```

4. Mở `http://127.0.0.1:8000` trên máy tính hoặc `http://<IPv4-máy-tính>:8000` trên điện thoại cùng LAN. Dashboard dùng tên máy từ URL để kết nối tới cổng WebSocket `9001`. MQTT.js và nền bản đồ cần Internet để tải. Dùng **Ctrl+F5** sau khi cập nhật giao diện.
5. Trong Monitor, xác nhận `Wi-Fi connected, IP=...` rồi `Connected to MQTT broker`. Mở **Chi tiết kỹ thuật** trên web để so sánh trạng thái, ga và các số đo với Monitor.

### Truy cập dashboard qua HTTPS

Khi triển khai trang qua HTTPS, dashboard mặc định kết nối `wss://<hostname>/mqtt`.
Nếu broker dùng máy chủ hoặc đường dẫn khác, đặt endpoint WSS không chứa thông tin
đăng nhập trong tham số `broker`, ví dụ `?broker=wss%3A%2F%2F<broker-host>%2Fmqtt`.
Cần cấu hình DNS, TLS và broker phù hợp. Không mở broker anonymous ra Internet
hoặc đưa mật khẩu vào URL hay mã nguồn tĩnh. Giới hạn quyền broker chỉ đọc
`vehicle/#`; dữ liệu GPS có thể tiết lộ vị trí. Nếu cần dữ liệu riêng tư, dùng
VPN, access proxy hoặc backend có xác thực để bảo vệ cả dashboard và WebSocket.

### Xử lý lỗi kết nối

| Hiện tượng | Kiểm tra |
| --- | --- |
| ESP32 có IP nhưng MQTT timeout | So URI trên firmware đã nạp với IPv4 máy tính. Kiểm tra Mosquitto đang lắng nghe cổng `1883` và firewall cho phép ESP32 truy cập. Một số hotspot chặn các thiết bị cùng mạng liên lạc với nhau. |
| Trang mở được nhưng chưa nhận dữ liệu | Kiểm tra listener WebSocket `9001`, thông báo kết nối broker trên web và Monitor. Có thể kiểm tra dữ liệu từ broker bằng `mosquitto_sub -h localhost -p 1883 -t "vehicle/#" -v`. |
| Web có dữ liệu nhưng vị trí hoặc tốc độ còn trống | Xem trạng thái GPS trong Monitor. `NO_DATA` là chưa có byte UART. `INVALID_NMEA` là chưa có câu NMEA hợp lệ gần đây. `NO_NAV` là chưa có GGA/RMC gần đây. `NO_FIX` là đã nhận dữ liệu định vị nhưng chưa có tọa độ hợp lệ. `STALE` là luồng GPS đã cũ. |
| Mất kết nối khi đang theo dõi | Web báo dữ liệu cũ sau khoảng 5 giây. Kiểm tra broker và kết nối lại. Điều khiển cục bộ và ghi EEPROM chạy qua các tác vụ riêng. |

## Đọc dữ liệu giám sát

| Luồng | Chu kỳ hoặc cách gửi |
| --- | --- |
| Điều khiển motor và servo | Chu kỳ mục tiêu 20 ms. Cập nhật đèn khoảng 100 ms. |
| Dữ liệu trực tiếp | Tạo mẫu khoảng 200 ms (5 Hz) và ngay khi trạng thái điều khiển thay đổi. `vehicle/motor` và `vehicle/telemetry` dùng QoS 0. |
| Cảnh báo ngã | `vehicle/event` dùng QoS 1. Cả ba topic dùng `retain=false`. Dashboard đăng ký `vehicle/#`. |
| INA219, SOC và Monitor | Cập nhật khoảng mỗi giây. Số đo nguồn quá 2,5 giây bị coi là cũ. |
| EEPROM | Ghi mẫu mỗi 5 giây khi vòng mẫu hoạt động. Sự kiện được ghi qua hàng đợi riêng. |

Chu kỳ 200 ms là nhịp tạo mẫu, còn thời điểm nhận trên dashboard phụ thuộc mạng. Các mẫu trực tiếp có thể bị bỏ qua khi đường truyền gián đoạn. PWM, relay và góc servo hiển thị là **lệnh điều khiển**. Việc xác nhận đáp ứng thực tế cần quan sát hoặc đo trên sa bàn.

**Pin.** INA219 shunt R100 đo dòng toàn pack theo cấu hình hiện tại. Firmware đảo dấu để dòng xả hiển thị dương. `DATA_UNAVAILABLE` hoặc `power_valid:false` cho biết chưa có số đo hợp lệ. SOC theo điện áp dùng thang tuyến tính 9,6–12,6 V, dành cho hiển thị. Tích phân dòng cần mẫu liên tục và một mốc SOC đã xác nhận. SOH nằm ngoài phạm vi trình bày hiện tại. Firmware còn giữ trường hiển thị SOH và để trống khi chưa có dung lượng thực đo.

## Xuất EEPROM

AT24C512N có **64 KiB**, gồm 890 ô mẫu định kỳ, 5 ô phiên khởi động, 128 ô sự kiện và một ô đánh dấu bảo toàn lịch sử. Mỗi bản ghi JNL3 có 64 byte, kiểm tra CRC và đọc lại sau ghi. Vòng mẫu đầy giữ khoảng **74 phút 10 giây** ở chu kỳ 5 giây. Khi có sự cố, firmware đóng băng vòng mẫu qua reset và vẫn lưu sự kiện riêng.

Từ `software`, đóng ESP-IDF Monitor để giải phóng cổng COM, sau đó chạy:

```powershell
python -m pip install pyserial
python tools/eeprom_to_excel.py --port COM9
```

File `.xlsx` và log gốc được đặt trong `exports/`. Nếu đã có log đầy đủ từ lệnh `eeprom dump` trong Monitor, có thể xuất lại mà không cần kết nối ESP32:

```powershell
python tools/eeprom_to_excel.py --log monitor.txt -o eeprom.xlsx
python tools/export_eeprom.py monitor.txt -o eeprom.csv
```

Năm dòng dữ liệu đầu là tóm tắt các phiên khởi động gần nhất. Giờ Việt Nam (UTC+7) và vị trí GPS được điền theo dữ liệu hợp lệ đã ghi. Ô trống biểu thị chưa có dữ liệu tương ứng. Sau khi lưu bản xuất sự cố, dùng `eeprom arm` trong Monitor để mở lại vòng mẫu nếu muốn ghi tiếp.

## Kiểm tra trên sa bàn

- Đối chiếu cách đấu nguồn, relay và đèn theo [tài liệu phần cứng](../hardware/readme.md) trước khi thử. Dùng [danh sách kiểm thử trong SPEC.md](SPEC.md) làm tiêu chí.
- Kiểm tra `LOCKED → READY → RELAY_WAIT → RUNNING`, sau đó về ga thấp để xác nhận lệnh PWM 0 và relay OFF.
- Kiểm tra đèn theo mức sáng và MG90S theo góc nghiêng. Với cấu hình mặc định, roll +20° cho lệnh khoảng 70°, roll −20° cho lệnh khoảng 110° và khi về thẳng thì lệnh về 90°.
- Lưu Monitor, dashboard và EEPROM trong cùng một lần thử để đối chiếu. Ghi rõ phiên bản firmware và tách số đo thực tế khỏi các lệnh hiển thị.

Khi đưa code lên Git, giữ `sdkconfig.defaults` và các file CMake/Kconfig. `build/`, `sdkconfig` và mật khẩu Wi-Fi được giữ cục bộ.
