# Web theo dõi ESP32

Giao diện chính gồm trạng thái xe, mức điều khiển PWM/tay ga, góc nghiêng,
GPS, bản đồ và sự kiện gần nhất. Mở **Chi tiết kỹ thuật** để xem ADC,
relay, bộ lọc, trạng thái module, biểu đồ và JSON MQTT. PWM là duty lệnh,
không phải công suất điện đo được. Khối nguồn hiển thị điện áp, dòng, SOC/SOH;
khối ánh sáng hiển thị các lệnh đèn/servo gửi qua MQTT.

Bản đồ dùng Leaflet/OpenStreetMap và cần Internet để tải ảnh nền. Nút
**Bám theo xe** cho phép dừng tự dịch chuyển bản đồ để xem vùng khác.
Khi mất định vị hoặc không nhận telemetry cảm biến trong 5 giây, điểm GPS
cũ được làm mờ và có thông báo. Đường nối giữ tối đa 100 vị trí nhận gần
nhất trong phiên mở trang; dao động GPS khi đứng yên cũng có thể tạo đường.
Sau khi cập nhật các file web, nhấn Ctrl+F5 trong trình duyệt; không cần
nạp lại firmware cho thay đổi giao diện này.

Giao diện chỉ đọc dữ liệu thật từ `vehicle/motor`, `vehicle/telemetry` và
`vehicle/event`; không gửi lệnh điều
khiển. Laptop chạy Mosquitto và web server; laptop và điện thoại có thể cùng
mở dashboard khi kết nối chung một mạng Wi-Fi/LAN.

1. Cấu hình Mosquitto để nhận kết nối trong mạng nội bộ. Ví dụ trong file
   cấu hình Mosquitto:

   ```text
   listener 1883 0.0.0.0
   protocol mqtt
   listener 9001 0.0.0.0
   protocol websockets
   allow_anonymous true
   ```

   `allow_anonymous true` chỉ phù hợp cho mạng thử nghiệm tin cậy. Khởi động
   lại Mosquitto sau khi sửa cấu hình.
2. Tại thư mục gốc `software`, chạy:

   ```powershell
   python -m http.server 8000 --bind 0.0.0.0 --directory web
   ```

3. Tìm địa chỉ IPv4 của laptop bằng `ipconfig`. Nếu Windows Firewall hỏi,
   chỉ cho phép Python/Mosquitto trên mạng Private tin cậy.
4. Trên laptop, mở `http://127.0.0.1:8000`. Trên điện thoại cùng Wi-Fi, mở
   `http://<IPv4-của-laptop>:8000`, ví dụ `http://192.168.1.20:8000`.
   Dashboard tự kết nối WebSocket tới cùng địa chỉ laptop ở cổng 9001.
5. Đặt MQTT broker URI của firmware thành `mqtt://<IPv4-của-laptop>:1883`
   trong menuconfig, rồi build và flash lại để ESP32 gửi dữ liệu qua broker
   trong mạng LAN.
6. ESP32 tạo mẫu trực tiếp khoảng mỗi 200 ms (5 lần/giây) và ngay khi trạng thái
   điều khiển đổi. `vehicle/motor` và `vehicle/telemetry` gửi ở QoS 0. Cảnh báo
   ngã gửi qua `vehicle/event` ở QoS 1. Cả ba topic đều dùng `retain=false`.
   Tốc độ nhận trên web phụ thuộc đường truyền. Monitor in khoảng mỗi giây.
   INA219/SOC cập nhật khoảng mỗi giây. EEPROM ghi mẫu định kỳ mỗi 5 giây khi
   vòng mẫu đang hoạt động, còn sự kiện đi qua hàng đợi riêng. Trạng thái ghi
   EEPROM phản ánh kết quả lần ghi gần nhất.
   Xoay biến trở và so sánh với Monitor. Dashboard
   hiển thị ga/PWM, trạng thái relay, pha điều khiển, thời gian hoạt động và
   biểu đồ 60 mẫu telemetry gần nhất (khoảng 12 giây khi mạng ổn định).
7. Ngắt ESP32 để kiểm tra cảnh báo dữ liệu cũ sau 5 giây; kết nối lại để
   xác nhận dữ liệu tiếp tục cập nhật. Cảnh báo cũng nêu khi lệnh relay/PWM
   không nhất quán với pha điều khiển. Đây chỉ là kiểm tra telemetry, không
   thay thế bảo vệ phần cứng hay xác nhận trạng thái thực tế của relay.
   Ctrl+C dừng HTTP server.

Khi chưa có MPU6050, có thể kiểm tra riêng giao diện sự kiện bằng cách gửi một
bản tin thủ công từ PowerShell:

```powershell
& "<Mosquitto-install-folder>\mosquitto_pub.exe" -h localhost -p 1883 -t "vehicle/event" -m '{"event":"crash_detected","gps_valid":false,"latitude_deg":null,"longitude_deg":null}'
```

Dashboard phải hiển thị "Phát hiện xe ngã", thời điểm nhận và thông báo chưa
có vị trí GPS hợp lệ.

MQTT.js 5.10.4 được tải từ CDN unpkg; laptop cần Internet khi tải trang.
Nếu không tải được thư viện, trang hiển thị thông báo lỗi. Cổng 8000 phục
vụ HTML, cổng 1883 nhận MQTT từ ESP32, cổng 9001 nhận MQTT qua WebSocket từ
các trình duyệt. Nếu điện thoại không kết nối được, kiểm tra cả hai thiết bị
cùng mạng, router không bật client/AP isolation, Mosquitto đang lắng nghe
trên LAN và firewall cho phép các cổng trên mạng Private.

Chỉ dùng cấu hình anonymous trên mạng nội bộ tin cậy. Không cấu hình
port-forwarding hoặc mở các cổng này ra Internet.

## Truy cập qua Internet

Để mở dashboard bằng tên miền từ ngoài mạng LAN, cần triển khai trang trên
hosting HTTPS và có broker MQTT hỗ trợ WebSocket bảo mật (WSS). Trang tự dùng
`wss://<hostname>/mqtt` khi mở bằng HTTPS; nếu broker ở host hoặc path khác,
thêm endpoint không chứa thông tin đăng nhập vào query `broker`, ví dụ:
`https://<domain>/?broker=wss%3A%2F%2F<broker-host>%2Fmqtt`.

Không đưa mật khẩu vào URL, JavaScript hoặc mã nguồn tĩnh. Endpoint phải được
giới hạn chỉ đọc topic `vehicle/#`; dữ liệu GPS có thể tiết lộ vị trí xe. Không
mở broker laptop bằng port-forwarding và không bật anonymous trên Internet.
Nếu cần dữ liệu riêng tư, đặt dashboard và WebSocket sau cùng một cổng xác thực
(VPN hoặc access proxy) hoặc dùng backend làm trung gian; trang tĩnh đơn thuần
không thể giữ bí mật credential được gửi xuống trình duyệt. Cần cấu hình DNS,
TLS và broker theo nhà cung cấp hosting trước khi URL công khai hoạt động.

Giá trị relay và PWM là lệnh phần mềm, không phải phản hồi phần cứng hay RPM.
Cảnh báo dữ liệu cũ dựa trên thời gian trình duyệt nhận bản tin hợp lệ gần
nhất; `uptime_ms` là thời gian chạy của ESP32, không phải giờ trên laptop.

## Chẩn đoán GPS

Firmware gửi thêm `gps_status`, `gps_rx_bytes`, `gps_nmea_ok`, `gps_rejected`,
`gps_rx_age_ms` và `gps_nmea_age_ms` trong `vehicle/telemetry`. Xem JSON trong
phần chi tiết để theo dõi bộ đếm. Số byte/bản tin là tổng từ lúc khởi tạo;
tuổi dữ liệu `-1` nghĩa là chưa nhận lần nào.

| Trạng thái | Ý nghĩa và bước kiểm tra |
| --- | --- |
| `INIT_ERROR` | Không khởi tạo được UART |
| `NO_DATA` | Chưa nhận byte: kiểm tra nguồn, GND, TX GPS → D16 |
| `INVALID_NMEA` | Có byte mới nhưng chưa có NMEA đúng checksum trong 5 giây; kiểm tra baud 9600, dây và định dạng đầu ra GPS |
| `NO_NAV` | Có NMEA mới nhưng chưa có GGA/RMC được nhận dạng gần đây |
| `NO_FIX` | Có GGA/RMC mới nhưng chưa có vị trí hợp lệ; thử anten ở nơi thoáng trời |
| `FIX_OK` | Có vị trí hợp lệ chưa quá 5 giây |
| `STALE` | Từng nhận UART nhưng không có byte mới ít nhất 5 giây |
| `UART_ERROR` | Lệnh đọc UART bị lỗi |

Thông báo dữ liệu cũ của toàn dashboard vẫn độc lập với trạng thái GPS:
MQTT đang cập nhật không có nghĩa GPS đã định vị. Firmware cũ không có các
trường chẩn đoán vẫn hiển thị được, nhưng không phân biệt được mất UART và
chưa có fix. Sau khi cập nhật web, nhấn Ctrl+F5.

## Đèn pha và MG90S

### Phục hồi MPU và khóa an toàn

`vehicle/motor` có trạng thái `SENSOR_WAIT`: MPU đang lỗi/phục hồi và lệnh động cơ
phải là relay OFF, PWM 0%. Nếu phục hồi ổn định trong 200 ms, hệ thống về `LOCKED`
và yêu cầu đọc được tay ga <=2%, không cần giữ 1 giây. Nếu quá hạn, hệ thống chốt `FAULT_LOCKED`,
ngừng đọc MPU đến khi reset và gửi `fault_reason` để web hiện nguyên nhân.
Trong lúc khóa, `mpu_valid:false` không đồng nghĩa cảm biến đã hỏng; việc đọc
đã tạm dừng có chủ đích. Không bỏ khóa để thử động cơ khi chưa xử lý nguyên nhân.

Khối **Ánh sáng và hướng chiếu** nhận trường `lighting` trong `vehicle/telemetry`
mỗi khoảng 200 ms. Servo vẫn được điều khiển cục bộ theo chu kỳ 20 ms; web chỉ
hiển thị nên không dùng chuyển động trên web để đánh giá độ trễ cơ khí.

- `output_valid`: lần cập nhật PWM đèn thành công và mẫu còn mới.
- `ambient_lux`: độ sáng BH1750; `-1` khi chưa có số đo hợp lệ.
- `duty_pct`: lệnh độ sáng 0–100%; `fault_blink` báo chế độ nhấp nháy cảnh báo.
- `servo_ready`, `servo_tracking`: bộ phát PWM sẵn sàng và đang bám góc MPU.
- `roll_valid`, `roll_deg`: góc nghiêng ngang có dấu và tình trạng mẫu MPU.
- `servo_cmd_deg`, `servo_target_deg`: góc lệnh hiện tại và mục tiêu; không phải
  góc đo được từ servo. Không có phản hồi xác nhận servo đã được cắm hoặc quay.

Sau 5 giây không nhận telemetry, khối này mờ đi và báo dữ liệu cũ. Firmware cũ
không có `lighting` sẽ hiện chưa có dữ liệu, không suy đoán trạng thái đèn.
Sau khi flash và cập nhật web, nhấn **Ctrl+F5**.

### Kiểm tra trên bàn

1. Ngắt nguồn tải động cơ. MG90S: tín hiệu GPIO27, nguồn ổn áp riêng khoảng 5 V,
   GND nguồn servo nối chung GND ESP32. Không cấp MG90S bằng 3V3 hoặc pin 3S trực tiếp.
2. Khởi động khi MPU nằm phẳng, chưa gắn tay servo/đèn. Xác nhận lệnh gần 90°,
   sau đó tắt nguồn và lắp tay servo để đèn hướng thẳng. Trục servo đặt dọc thân xe
   để đèn nghiêng bù trái/phải; dùng đèn nhẹ và để dây đủ chùng.
3. Nghiêng MPU lần lượt trái/phải khoảng 15–30°. Góc mục tiêu và góc lệnh phải
   đổi mượt và ngược chiều roll theo tỷ lệ 1:1, trong giới hạn lệnh 20–160°.
   Roll +20° → lệnh khoảng 70°, roll −20° → khoảng 110°. Về phẳng thì trở về giữa.
   Đây là lệnh, cần kiểm tra góc thật; servo quay nhiều vòng ở bài thử độc lập
   chưa đáp ứng yêu cầu giữ vị trí. Bộ lọc gyro/gia tốc không bảo đảm giữ ngang
   khi cua kéo dài hoặc chuyển động mạnh, và không bù chúi/ngửa bằng một trục.
4. Nếu quay ngược hướng mong muốn, đổi `DEMO_SERVO_DIRECTION` từ `1` thành `-1`
   trong `BoardConfig.h`, build/flash lại. Nếu mặt phẳng lắp bị lệch, chỉnh
   `DEMO_SERVO_ROLL_ZERO_DEG` theo góc roll đo khi xe đứng thẳng.
5. Che BH1750 xuống dưới 30 lux: đèn tăng sáng; chiếu sáng lên trên 60 lux:
   đèn giảm sáng. Khoảng 30–60 lux giữ trạng thái trước để tránh chớp liên tục.
6. Nghiêng trên 60° lâu hơn 200 ms: khóa an toàn, đèn nhấp nháy, servo về giữa.
   Dựng lại, trả ga về 0 và reset để chạy tiếp. Kiểm tra đèn/servo thực tế,
   đo trực tiếp để đối chiếu với lệnh trên web. Chỉ thử với LED công suất sau
   khi lắp driver giới hạn dòng theo [tài liệu phần cứng](../../hardware/readme.md).

## Trạng thái INA219

`battery_soc_pct` là SOC ước tính theo điện áp pack 3S. `battery_soh_pct` chỉ
có sau khi firmware hoàn tất một chu kỳ xả từ mức đầy đến ngưỡng cutoff cấu hình đủ điều kiện
và lưu dung lượng học được trong NVS; trước đó web hiển thị “chưa hiệu chuẩn”.
SOH không suy ra trực tiếp từ điện áp và không đại diện cho trạng thái từng cell.

`power_available` cho biết INA219 khởi tạo thành công; `power_valid` cho biết
lần đọc hiện tại thành công và các giá trị hữu hạn. Khi đọc lỗi, firmware gửi
`power_valid:false`, `bus_voltage_v:null`, `current_ma:null`; web hiện
"Lỗi đọc INA219" và không hiển thị số 0 giả. Giá trị 0 V/0 mA đọc thành công
vẫn được hiển thị bình thường, nhưng không xác nhận đường đo tải đã nối đúng.
Số đo dòng còn phụ thuộc cấu hình shunt đúng với module.
Firmware cũ thiếu `power_valid` được ghi rõ là chưa có xác nhận số đo.

## SOC và SOH của pin

Pin hiện tại: 18650 3S, nhãn 10800 mAh, mốc điện áp hiển thị 9,6–12,6 V. INA219 với shunt R100 (100 mΩ) được cấu hình đo dòng toàn bộ mạch/pin; cấu hình firmware không tự xác minh cách đấu dây thực tế.
SOC đang là ước lượng thô theo điện áp, có thể giảm khi tải chạy và tăng lại
khi tải dừng. SOH hiện chưa xác định vì chưa đo dung lượng thực tế; không mặc
định là 100%. Cấu hình và cách nhập dung lượng nằm trong phần Battery SOC / SOH
của `software/README.md` và các hằng `DEMO_BATTERY_*` trong `BoardConfig.h`.

Trường `battery` trong `vehicle/telemetry`:

| Trường | Ý nghĩa |
| --- | --- |
| `soc_pct` | 0–100 hoặc `null` khi chưa có SOC hợp lệ |
| `soh_pct` | Tỷ lệ dung lượng thực đo/danh định, 0–100; `null` khi chưa đo |
| `soc_method` | `voltage_estimate`, `coulomb_count` hoặc `unavailable` |
| `discharged_mah` | Lượng xả tích lũy quan sát trong phiên; `null` với mạch hiện tại |
| `counting_valid` | Chỉ đúng khi đo toàn pin và quan sát dòng không bị gián đoạn |
| `current_scope` | `pack` trên cấu hình hiện tại; `motor` chỉ để nhận diện dữ liệu từ firmware cũ |

Firmware loại số đo cũ quá 2,5 giây; web ẩn SOC khi `power_valid:false`
hoặc không nhận telemetry trong 5 giây. SOH đã nhập là tỷ lệ tĩnh nên vẫn
có thể hiển thị khi mất số đo điện áp. Firmware cũ thiếu `battery` vẫn dùng được,
nhưng không hiển thị SOC/SOH giả. Nhấn Ctrl+F5 sau khi cập nhật web.

Kiểm tra: khi đứng yên so điện áp INA219 với đồng hồ; đối chiếu SOC trên Monitor
và web; ngắt kết nối dữ liệu để xác nhận SOC bị ẩn và thông báo dữ liệu cũ.
Thư mục host-test cũ không có trong checkout hiện tại; kiểm tra web bằng telemetry thật,
ngắt kết nối để xác nhận dữ liệu cũ bị ?n, và kiểm tra SOC/SOH chưa biết.
