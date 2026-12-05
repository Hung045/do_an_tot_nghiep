# Nhật ký EEPROM để xem lại hoạt động và sự cố

Firmware chính dùng AT24C256 32 KiB, SDA18/SCL19, địa chỉ 0x50.
Đây là phiên bản lưu đủ thông tin để đánh giá trước khi chọn bớt trường dữ liệu.
Mỗi bản ghi vẫn **64 byte**, phù hợp một trang EEPROM; không phải phiên bản nén 32 byte.

## Chia bộ nhớ

| Vùng | Slot | Dung lượng | Hành vi |
| --- | --- | --- | --- |
| HISTORY | 0–314 | 315 bản ghi | Ghi vòng khoảng 1 giây/bản, giữ khoảng 5 phút 15 giây |
| STARTUP | 315–319 | 5 phiên | Giữ vị trí GPS đầu tiên và thời gian nhận vị trí của 5 phiên mới nhất |
| EVENT | 320–447 | 128 sự kiện | Ghi khi có sự kiện; đầy thì ghi đè sự kiện cũ nhất |
| PRE | 448–510 | 63 bản ghi | Cửa sổ khoảng 63 giây trước sự cố đầu tiên; dừng ghi khi đóng băng |
| MARKER | 511 | 1 bản ghi | Giữ thời điểm/thông tin sự cố đóng băng hoặc lệnh mở lại |

Tổng 512 × 64 = 32768 byte. Các vùng sự kiện/PRE không bị nhật ký HISTORY ghi đè.
EVENT vẫn hữu hạn: nhiều hơn 128 sự kiện sẽ ghi đè sự kiện cũ, kể cả BOOT/FIRST_FIX.
PRE và MARKER giữ qua reset cho đến khi người dùng gõ `eeprom arm`.
PRE chỉ cập nhật mẫu ngoài SENSOR_WAIT/FAULT_LOCKED và chưa chốt ngã; mẫu sau lỗi
không được ghi vào PRE trong lúc bản sự kiện còn chờ ghi.
Sau reset, PRE có thể chứa các mẫu cuối của phiên trước; dùng cột `session` để phân biệt.
Nếu mới khởi động đã gặp lỗi, PRE có thể chưa có đủ dữ liệu hoặc chưa có mẫu của phiên này.

## Các sự kiện

- `BOOT`: đánh dấu phiên khởi động mới, uptime 0 và mã nguyên nhân reset của ESP-IDF.
  GPS chưa có số đo tại thời điểm này; không điền tọa độ 0,0 như một vị trí hợp lệ.
- `FIRST_FIX`: lần đầu GPS có tọa độ hợp lệ trong phiên, kèm uptime thực tế.
- `START`: chuyển sang RUNNING, ghi lệnh motor và vị trí gần nhất nếu có.
- `STATE`: các chuyển trạng thái khác, ví dụ trả ga về READY.
- `MPU_LOST`: bắt đầu SENSOR_WAIT vì mất mẫu MPU; đóng băng PRE.
- `RECOVERED`: MPU phục hồi, xe về LOCKED để chờ trả ga.
- `CRASH`: phát hiện ngã; `FAULT`: khóa vì lỗi khác. Cả hai đóng băng PRE nếu chưa đóng băng.

Sự kiện đi qua FIFO riêng 16 phần tử; không chờ đến kỳ ghi 1 giây.
Task lưu trữ thử ghi sự kiện đang chờ tối đa mỗi 250 ms, sau thao tác I2C đang chạy.
Không ghi I2C trong task điều khiển motor. Mất nguồn trước khi ghi xong vẫn có thể mất
sự kiện trong RAM; đây không phải bảo đảm lưu sự cố khi nguồn bị cắt đột ngột.
Khi FIFO đầy/không có task lưu trữ, Monitor báo `dropped=...`, không che giấu mất bản tin.

## Thông tin trong bản ghi

Góc tilt, roll và lệnh servo được làm tròn về số nguyên khi hiển thị Monitor/web,
gửi MQTT và xuất CSV/Excel. Phần tính toán điều khiển và dữ liệu EEPROM vẫn giữ
độ phân giải gốc; thay đổi này không lượng tử hóa đầu vào bù góc hay ngưỡng an toàn.

| Cột khi xuất | Ý nghĩa / độ phân giải |
| --- | --- |
| `seq`, `session` | Số thứ tự và phiên khởi động; không phải ngày giờ thực |
| `uptime_ms`, `kind` | Thời gian tính từ reset và loại mẫu/sự kiện |
| `state`, `fault`, `reset` | Trạng thái xe, nhóm lỗi, nguyên nhân reset (chỉ BOOT) |
| `throttle_pct`, `pwm_permille` | Ga 1%; PWM 0,1%, là lệnh điều khiển |
| `tilt_deg`, `roll_deg` | Góc đo 0,01°; khi MPU không hợp lệ để `nan` |
| `servo_cmd_deg` | Góc lệnh servo 0,01°, không phải góc trục đo thực tế |
| `voltage_v`, `current_ma` | Điện áp 1 mV, dòng 1 mA; INA219 với shunt R100 được cấu hình đo toàn bộ dòng pin/mạch |
| `lat`, `lon` | Tọa độ bước 0,0000001°; đây là độ phân giải lưu, không phải độ chính xác GPS |
| `gps_age_ms` | Tuổi của vị trí hợp lệ gần nhất; trống khi chưa biết |
| `speed_mps`, `sat` | Tốc độ bước 0,01 m/s, số vệ tinh đi kèm số đo GPS |
| `light_pct`, `lux` | Lệnh độ sáng đèn và số đo ánh sáng |
| `power_age_ms` | Tuổi mẫu nguồn sử dụng trong bản ghi; trống khi không có |
| `flags` | Cờ hợp lệ, ngã, relay, servo và đèn — xem bên dưới |

Số đo dùng giá trị nguyên có hệ số: dòng giới hạn ±32767 mA, góc ±327,67°,
điện áp tối đa 65,534 V, tốc độ tối đa 655,34 m/s, lux tối đa 65534.
Giá trị ngoài miền bị chặn; phù hợp miền đo hiện tại nhưng cần sửa định dạng nếu mở rộng.
CRC32 kiểm tra 60 byte đầu; mỗi lần ghi đều đọc lại để đối chiếu đủ 64 byte.
Số đo nguồn và GPS là mẫu gần nhất, không phải mọi cảm biến đều được lấy đồng thời.
Không lưu SOC vì có thể tính lại từ điện áp; SOH là cấu hình tĩnh, không ghi mỗi giây.

Các bit `flags` (giá trị cộng lại):

| Giá trị | Ý nghĩa khi bật |
| --- | --- |
| 1 | Mẫu MPU hợp lệ |
| 2 | Mẫu nguồn hợp lệ |
| 4 | GPS đang có fix hợp lệ và tuổi vị trí <5 giây |
| 8 | Có vị trí đã biết, có thể là vị trí cũ |
| 16 | Đã chốt sự kiện ngã |
| 32 | Lệnh relay ON |
| 64 / 128 | Servo sẵn sàng / đang bù góc |
| 256 / 512 | Đầu ra đèn hợp lệ / đèn cảnh báo lỗi |

`state`: 0 LOCKED, 1 READY, 2 RELAY_WAIT, 3 RUNNING, 4 SENSOR_WAIT, 5 FAULT_LOCKED.
`fault`: 0 không lỗi, 1 thiếu MPU, 2 mất mẫu/timeout MPU, 3 ADC ga,
4 đầu ra/khởi tạo, 5 ngã, 6 cấp phát task, 7 khác.
Khi lỗi MPU, bản sự kiện có thể không có góc hợp lệ; xem các mẫu PRE trước đó.
Nếu chỉ có bit 8 mà không có bit 4, tọa độ là vị trí cũ: đọc `gps_age_ms`, không coi
đó là vị trí chính xác lúc sự cố. Không có bit 8 thì tọa độ để trống.

## Ngày giờ thực tế

Firmware ghi định dạng JNL3, vẫn 64 byte/bản. Bytes 56–59 lưu `utc_seconds`
(Unix UTC, giây); 0 nghĩa là chưa đồng bộ. CRC vẫn bao phủ trường này.
JNL2 và TLM1 cũ vẫn đọc được, không suy diễn ngày giờ từ các byte dự phòng cũ.
Không cần xóa EEPROM; firmware cũ không đọc được bản ghi JNL3.

Khi Wi-Fi có IP, ESP32 khởi động NTP qua `pool.ntp.org` (cần Internet).
Nếu chưa có NTP hoặc lần đồng bộ NTP gần nhất đã quá một giờ, GPS có thể cập nhật
đồng hồ tối đa mỗi phút từ bản tin RMC có checksum, trạng thái A, tọa độ và
ngày giờ hợp lệ. Chỉ hỗ trợ năm 2024–2099; GGA không đủ thông tin ngày tháng.
Monitor báo `UTC synchronized via NTP` hoặc `UTC synchronized via GPS` khi đồng bộ.
Thời gian GPS lấy theo giây, có độ trễ UART; đây không phải đồng hồ chính xác PPS.

Sau đồng bộ, đồng hồ tiếp tục chạy dù mất mạng/GPS, có thể trôi theo thời gian.
Sau reset phải đồng bộ lại; bản ghi trước đồng bộ (thường gồm BOOT) để trống ngày giờ,
không tự gán thời gian lúc xuất file. `uptime_ms` và `session` vẫn dùng để đối chiếu
trình tự vì đồng bộ giờ có thể làm đồng hồ nhảy tiến/lùi.

Excel/CSV chỉ hiển thị cột `time` theo giờ Việt Nam (UTC+7), định dạng
`YYYY-MM-DD HH:MM:SS`. Ngày giờ hiển thị dưới dạng văn bản để tránh Excel tự đổi múi giờ.
Không lưu thêm SOC/SOH trong thay đổi này.

## Xuất thẳng ra Excel qua USB

Excel/CSV chỉ xuất bảng gọn 18 cột. `slot`, `seq`, uptime, mã số và các cờ rời
không hiển thị; dữ liệu vẫn sắp theo session/seq trước khi rút gọn.
`record` chỉ hiển thị Khởi động, Đang hoạt động, Sự cố hoặc Phục hồi.
Sự kiện MPU_LOST/CRASH/FAULT thuộc Sự cố, RECOVERED thuộc Phục hồi;
các mẫu định kỳ và thay đổi thông thường thuộc Đang hoạt động (không có nghĩa motor
đang chạy; xem cột state). FROZEN/ARMED không hiển thị trong bảng xuất.
Cột `state` hiển thị tiếng Anh: LOCKED, READY, RUNNING, SENSOR_WAIT.
LOCKED và FAULT_LOCKED được gộp thành LOCKED khi xuất; nguyên nhân lỗi vẫn ở diagnostics.
RELAY_WAIT được hiển thị gộp thành READY; khoảng chờ relay trong firmware vẫn giữ nguyên.
`diagnostics` diễn giải tiếng Việt, gộp lỗi MPU và việc tạm dừng bù góc,
không hiển thị tuổi mẫu nguồn ở bảng gọn. Dữ liệu nguồn/đèn không hợp lệ vẫn được
ghi rõ, không tự kết luận linh kiện hỏng. BOOT không diễn giải các cờ mặc định
thành hàng loạt lỗi. Mã nguyên nhân reset vẫn có trong sự kiện BOOT thô;
5 dòng đầu bảng gọn tập trung vào vị trí và giờ GPS đầu tiên.
`gps` gộp trạng thái vị trí và tuổi tính bằng giây; link bản đồ vẫn bấm được.
`time` hiển thị giờ Việt Nam, `pwm_pct` tính bằng %, `speed_kmh` tính bằng km/h.
Các số đo khác giữ cột riêng để lọc và vẽ biểu đồ. Thay đổi cách hiển thị cột
không cần flash; riêng vùng STARTUP mới cần firmware mới. Không gộp các dòng HISTORY/PRE vì chúng
thuộc vùng lưu khác nhau. Công cụ không có tùy chọn xuất bảng đầy đủ.

Năm dòng dữ liệu đầu tiên (dưới tiêu đề) là `Khởi động`, lấy từ vùng STARTUP
riêng, phiên mới nhất trước. Giờ và vị trí được bổ sung độc lập: khi có giờ thực
từ NTP/GPS, lưu giờ Việt Nam đầu tiên biết được trong phiên, kể cả chưa có vị trí.
Không tính ngược giờ bật nguồn từ uptime; giờ này không nhất thiết trùng lúc nhận
vị trí. Khi có GPS hợp lệ đầu tiên, lưu tọa độ. Vị trí giữ nguyên đến hết phiên, không bị HISTORY
hay EVENT ghi đè. Phiên thứ sáu thay phiên cũ nhất. Xe có thể đã di chuyển trước
khi bắt được GPS; đây không phải bằng chứng vị trí chính xác lúc bật nguồn.
Nếu lúc có vị trí chưa đồng bộ giờ, vẫn giữ vị trí và bổ sung giờ khi đồng bộ được.
BOOT/FIRST_FIX không lặp lại ở phần nhật ký bên dưới. Chưa đủ 5 phiên thì chừa
dòng ghi chưa có dữ liệu, không suy đoán từ các mẫu định kỳ.

Cần build và flash firmware mới để dùng vùng STARTUP (magic JST1). Năm ô HISTORY
cũ 315–319 không được dùng làm phiên khởi động; các vùng khác giữ nguyên.
File dump cũ chưa có STARTUP sẽ có 5 dòng chưa có dữ liệu khởi động.
CRC loại bản ghi hỏng; mất điện đúng lúc ghi có thể làm mất mục đang cập nhật.

Đóng ESP-IDF Monitor để nhường cổng COM. Tại terminal trong `software`, cài một lần:

```powershell
python -m pip install pyserial
```

Mỗi lần lấy dữ liệu, chạy (thay COM9 bằng cổng của ESP32):

```powershell
python tools/eeprom_to_excel.py --port COM9
```

Công cụ tự gửi `eeprom dump`, chờ kết thúc và tạo `exports/eeprom_<thời gian>.xlsx`
cùng file `.log` gốc. Mở file `.xlsx` bằng Excel, không cần copy Monitor hay chọn dấu phân cách.
Dòng tiêu đề được cố định, có bộ lọc, các giá trị số được lưu dưới dạng số.
Các file xuất mới có thêm `gps_map_url`: bấm vào link trong Excel để mở Google Maps.
Link được tạo trên máy tính từ tọa độ có sẵn, không chiếm thêm EEPROM.
`gps_age_s` là tuổi vị trí tính bằng giây; `gps_position_status` gồm:
`CURRENT` (GPS hợp lệ, tuổi dưới 5 giây), `LAST_KNOWN` (vị trí đã biết, không còn
được xác nhận mới), `AGE_UNKNOWN` (có tọa độ nhưng không biết tuổi, kể cả bản ghi cũ),
`NO_POSITION` (không có tọa độ hợp lệ, link để trống).
Vị trí cũ vẫn có link, không được coi là vị trí chính xác tại thời điểm sự cố.
CSV cũng có ba cột này; file Excel cũ cần được xuất lại để có link.
Firmware phải có chức năng nhận lệnh `eeprom dump`. Công cụ không flash, không gửi `eeprom arm`.
Một số mạch USB-UART có thể reset khi mở cổng; công cụ chờ và thử gửi lại nếu chưa bắt đầu đọc.
Nếu EEPROM không có bản ghi hợp lệ, công cụ báo lỗi và giữ log, không tạo bảng dữ liệu giả.
Nếu chip báo `WRITE_ERROR`, dữ liệu đọc được có thể chỉ là bản ghi cũ.

Có thể chuyển log đã lưu mà không cần ESP32 hoặc thư viện pyserial:

```powershell
python tools/eeprom_to_excel.py --log monitor.txt
```

## Cách xem và xuất

1. Flash firmware chính rồi mở ESP-IDF Monitor.
2. Gõ **`eeprom dump`** rồi Enter (ký tự có thể không hiện khi gõ).
3. Chờ `EEPROM DUMP END`. Mỗi dòng bắt đầu bằng `EEPROM_CSV` là một bản ghi.
   Việc đọc từng slot chạy xen kẽ với đọc INA219 và ghi nhật ký, không dừng motor.
4. Copy toàn bộ đoạn gồm cả dòng tiêu đề vào `monitor.txt`, rồi chạy từ `software`:

   ```powershell
   python tools/export_eeprom.py monitor.txt -o eeprom.csv
   ```

5. Mở `eeprom.csv` bằng Excel/LibreOffice. Script sắp theo phiên và số thứ tự,
   thêm tên trạng thái/mã lỗi, tách cờ thành các cột dễ đọc. `nan` được đổi thành ô trống.

Bản dump trực tiếp có thứ tự slot vật lý, chưa phải thứ tự thời gian. HISTORY/PRE
có thể có cùng `seq` vì là hai bản sao của cùng mẫu. Khi dump lúc xe đang chạy,
slot bị ghi đè trong lúc đọc có thể bị bỏ qua; số dòng bỏ qua được báo cuối dump.
Đây không phải ảnh chụp bất biến của toàn bộ bộ nhớ. Các vùng PRE đang đóng băng
và MARKER được giữ nguyên nếu không gõ lệnh mở lại.

Sau khi đã lưu dữ liệu sự cố ra máy tính và xử lý nguyên nhân, gõ
**`eeprom arm`** rồi Enter để cho phép PRE ghi đè trở lại. Lệnh này không xóa EVENT
hoặc HISTORY ngay; nó cho phép các mẫu tiếp theo thay dần PRE cũ. Không gõ lệnh
này trước khi xuất dữ liệu bạn muốn giữ. Reset thông thường không tự mở lại PRE.

## Định dạng cũ và kiểm thử

Không xóa toàn bộ chip khi nâng cấp. Bản ghi cũ `TLM1` còn CRC hợp lệ được xuất
với loại `LEGACY`, phiên 0 (không biết), chỉ có các trường mà định dạng cũ đã lưu.
Các bản cũ sẽ bị ghi đè dần khi các vùng mới hoạt động; nên xuất sớm sau khi nâng cấp.
Với định dạng `JNL2`/`JNL3`, khởi động quét CRC để phục hồi số thứ tự, phiên và vị trí ghi.
Nếu sự kiện đã ghi thành công nhưng mất điện trước marker, code phục hồi trạng thái
đóng băng từ sự kiện và mẫu PRE. Không bảo đảm giữ bản đang ghi khi mất điện.

Kiểm thử trên máy: `python tests/flight_recorder_host_test.py [đường-dẫn-g++]`.
Trên mạch cần thử thêm: khởi động có/không có GPS, trả ga/chạy, lỗi MPU, reset rồi
dump, đối chiếu PRE còn giữ và lệnh `eeprom arm` hoạt động đúng. Chưa kiểm chứng
độ bền ghi lâu dài hoặc lỗi nguồn trên phần cứng bằng các test giả lập.

Muốn chọn thêm/bớt trường: xem `JournalRecord` trong
`components/data_logger/include/FlightRecorder.h`; bảng mã 64 byte nằm trong
`FlightRecorder.cpp`. Thay đổi bố trí byte phải đổi phiên bản/magic và phần đọc,
không chỉ xóa trường trong struct. Giảm dung lượng bản ghi là bước sau khi chốt thông tin cần giữ.
