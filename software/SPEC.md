# Đặc tả hệ thống giám sát xe điện

Đồ án đã hoàn thành ở phạm vi nguyên mẫu trên sa bàn. ESP32 xử lý cảm biến, điều khiển động cơ và đèn, lưu nhật ký sự cố và truyền dữ liệu đến dashboard. Xem [báo cáo đồ án](../report/DATN_D22_NguyenDinhHung_TranAnhHoc.pdf) để tra thiết kế và kết quả thử nghiệm.

## 1. Chức năng và trạng thái điều khiển

| Khối | Hành vi của firmware |
| --- | --- |
| Tay ga và động cơ | Tay ga qua lọc điều khiển PWM trong dải 0–100%. Relay đóng khi ga và ga sau lọc đạt từ 5%. Sau 100 ms chờ relay, firmware bắt đầu điều chỉnh PWM. Ga về ≤2% thì lệnh PWM về 0 và relay về OFF ngay trong chu kỳ điều khiển. |
| Khởi động | Sau khi bật nguồn, động cơ bị khóa đến khi tay ga về ≤2%. |
| Phát hiện ngã | MPU6050 phát hiện `tilt ≥60°` liên tục 200 ms, chốt lỗi, tắt PWM và relay, ghi sự kiện và xếp cảnh báo MQTT. |
| Phục hồi MPU6050 | Khi lỗi đọc, firmware dừng motor và chuyển sang `SENSOR_WAIT`. Cần ít nhất 3 mẫu tốt trải trên ít nhất 40 ms trong hạn 200 ms. Khi phục hồi, tay ga phải về ≤2% để mở khóa lại. |
| Đèn pha | BH1750 đo độ rọi. Dưới 30 lux, đèn tăng dần đến 100%. Trên 60 lux, đèn giảm dần về 0%. Trong khoảng 30–60 lux, giữ trạng thái bật hoặc tắt đã chọn. Khi thiếu số đo, đèn bật dự phòng. Khi khóa lỗi, đèn nhấp nháy. |
| Servo MG90S | Bù nghiêng ngang 1:1 theo roll đã lọc. Cấu hình mặc định cho mục tiêu `90° + roll`, giới hạn lệnh 20–160° và tốc độ đổi góc 50°/s. Servo hướng về 90° khi mất dữ liệu, khóa lỗi hoặc trị tuyệt đối của roll đạt 60°. |
| GPS | Cung cấp vị trí, tốc độ và số vệ tinh. Hệ thống phân biệt mất UART, NMEA lỗi, chưa có fix và dữ liệu cũ. Dashboard hiển thị vị trí và tốc độ khi GPS hợp lệ. |
| Điện áp, dòng điện và SOC | INA219 với shunt R100 (100 mΩ) đo dòng toàn bộ mạch. SOC của pin 18650 3S, dung lượng danh định 10.800 mAh, được ước lượng theo điện áp có lọc với mốc 9,6–12,6 V. Firmware có thể tích phân dòng khi đã xác nhận SOC ban đầu và có mẫu liên tục. |

Trình tự khởi động thông thường là `LOCKED → READY → RELAY_WAIT → RUNNING`. Trả ga về ≤2% khi đang chạy đưa hệ thống về `READY`. Các lỗi nghiêm trọng như thiếu MPU6050, quá hạn phục hồi, lỗi ADC hoặc đầu ra và sự kiện ngã làm hệ thống vào `FAULT_LOCKED`. Sau khi xử lý nguyên nhân, khởi động lại ESP32 để xóa khóa lỗi.

Servo dùng hai ngưỡng quanh tâm để giảm rung. Trị tuyệt đối của roll sau lọc ≤0,5° đưa mục tiêu về 90° và ≥1° cho phép bù góc trở lại. Thay đổi mục tiêu dưới 0,25° được bỏ qua. MPU6050 kết hợp gyro và gia tốc kế để tính roll. Khi gia tốc tổng ngoài 0,8–1,2 g, bộ lọc tạm bỏ bước hiệu chỉnh từ gia tốc kế. Sau khi mất mẫu hoặc gián đoạn trên 100 ms, roll được khởi tạo lại từ gia tốc kế.

## 2. Chu kỳ xử lý và truyền dữ liệu

| Luồng | Chu kỳ hoặc chính sách |
| --- | --- |
| Điều khiển motor, MPU6050 và servo | Chu kỳ mục tiêu 20 ms. |
| Đèn pha và BH1750 | Cập nhật lệnh đèn khoảng mỗi 100 ms, đọc độ rọi khoảng mỗi 200 ms. |
| Monitor và INA219/SOC | Cập nhật khoảng mỗi giây. Số đo nguồn quá 2,5 giây được đánh dấu cũ. |
| Mẫu giám sát | Tạo khoảng mỗi 200 ms và ngay khi trạng thái điều khiển đổi. Tác vụ mạng ưu tiên mẫu mới nhất và kiểm tra ngưỡng tuổi mẫu 1,5 giây trước khi gửi. |
| MQTT | `vehicle/motor` và `vehicle/telemetry` dùng QoS 0. Cảnh báo ngã trên `vehicle/event` dùng QoS 1. Cả ba topic dùng `retain=false`. |
| Dashboard | Đăng ký `vehicle/#` qua WebSocket. Hiển thị cảnh báo khi dữ liệu quá 5 giây. Tác vụ mạng chạy riêng với điều khiển và lưu trữ. |

Chu kỳ tạo mẫu là thông số của firmware. Thời gian dữ liệu tới dashboard phụ thuộc kết nối. Bản tin dùng cờ hợp lệ, giá trị `null` cho các số đo không hợp lệ theo từng trường và `-1` cho độ rọi chưa xác định. PWM, relay và góc servo trên dashboard là lệnh phần mềm. Tốc độ từ GPS được truyền theo m/s và hiển thị theo km/h.

## 3. Nhật ký EEPROM và xuất dữ liệu

EEPROM AT24C512N có **64 KiB**, địa chỉ I²C `0x50`, trang ghi 128 byte và địa chỉ bộ nhớ 16 bit. Các bản ghi 64 byte được kiểm tra CRC và đọc lại sau ghi.

| Vùng | Số ô | Nội dung |
| --- | --- | --- |
| Mẫu định kỳ | 890 | Ghi vòng mỗi 5 giây, tương đương khoảng **74 phút 10 giây** khi vòng mẫu hoạt động liên tục. |
| Phiên khởi động | 5 | Lưu các phiên gần nhất, nguyên nhân reset, giờ hợp lệ đầu tiên của phiên và vị trí GPS đầu tiên nếu có. Vị trí có thể được xác định sau khi xe đã bật nguồn. |
| Sự kiện | 128 | Ghi vòng các sự kiện bật nguồn, GPS có fix lần đầu, bắt đầu chạy, đổi trạng thái, mất/phục hồi MPU, ngã và lỗi. |
| Dấu bảo toàn | 1 | Duy trì trạng thái đóng băng hoặc mở vòng mẫu sau reset. |

Sự kiện mất MPU, ngã hoặc lỗi đóng băng vòng mẫu. Vùng sự kiện vẫn tiếp tục ghi. Khi xe chạy lại và có mẫu `RUNNING` sau sự cố, firmware tự mở vòng ghi và tiếp tục lấy mẫu mỗi 5 giây. Mẫu mới dần ghi đè các ô cũ theo thứ tự vòng. Có thể dùng `eeprom arm` để mở vòng ghi thủ công.

Nhật ký lưu ga, PWM, relay, tilt/roll, lệnh servo và đèn, điện áp/dòng, GPS và chẩn đoán. Thời điểm được lưu theo UTC khi đã đồng bộ NTP hoặc GPS. File CSV/Excel hiển thị giờ Việt Nam (UTC+7), đặt tối đa 5 phiên khởi động gần nhất ở đầu bảng và để trống giờ hoặc link bản đồ khi phiên thiếu dữ liệu tương ứng. Xem [hướng dẫn xuất EEPROM](README.md#xuất-eeprom).

## 4. Phạm vi đánh giá

Phạm vi của đồ án là giám sát và thử nghiệm điều khiển trên sa bàn. Kết quả và minh chứng trong [báo cáo](../report/DATN_D22_NguyenDinhHung_TranAnhHoc.pdf) là cơ sở để đối chiếu các chức năng khi trình diễn.

- Góc servo và trạng thái relay hiển thị dựa trên lệnh điều khiển. Đáp ứng cơ khí của đèn và tiếp điểm relay được quan sát trên sa bàn.
- SOC là giá trị ước lượng phục vụ giám sát. SOH do firmware hỗ trợ tùy dữ liệu dung lượng thực đo, nằm ngoài phạm vi kết quả của đồ án. NVS lưu dung lượng và mốc SOC đã ghi nhận. Mạch BMS đảm nhiệm bảo vệ bộ pin.
- Dashboard phục vụ theo dõi qua mạng nội bộ. Điều khiển xe chạy trong firmware. Hiệu quả bù sáng khi vào cua hoặc tăng tốc kéo dài nằm ngoài phạm vi thử nghiệm trên sa bàn.
