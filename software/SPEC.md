## 1. Hệ thống cần làm gì?

| Phần | Hành vi hiện có trong code |
|---|---|
| Động cơ | Điều khiển PWM 0–100% theo biến trở, qua relay và LR7843 |
| Khởi động | Giữ đầu ra tắt đến khi đọc được ga ≤2%; không cần giữ 1 giây |
| Chạy/dừng | Ga và ga sau lọc ≥5% thì đóng relay, chờ 100 ms rồi chạy; ga ≤2% thì ra lệnh PWM 0 và relay OFF trong vòng xử lý đó |
| Phát hiện ngã | MPU nghiêng ≥60° liên tục 200 ms → khóa động cơ và cảnh báo |
| MPU lỗi | Dừng ngay; cần 3 mẫu tốt trải trên ≥40 ms trong hạn 200 ms để phục hồi; yêu cầu ga về 0 trước khi chạy lại |
| Khóa lỗi | Lỗi MPU kéo dài, thiếu MPU bắt buộc, lỗi ADC/đầu ra hoặc ngã → `FAULT_LOCKED`; sửa nguyên nhân rồi reset |
| Đèn | Dưới 30 lux bật, trên 60 lux tắt, ở giữa giữ trạng thái; mất BH1750 thì bật dự phòng; khóa lỗi thì nhấp nháy |
| Servo | Bù ngang tuyệt đối 1:1 theo roll kết hợp gyro + gia tốc kế: mục tiêu 90° − roll; tâm 90°, giới hạn 20–160° (bù danh định tối đa ±70°); về tâm khi roll sau lọc ≤0,5°, rời tâm khi ≥1° (trị tuyệt đối); giữ mục tiêu nếu thay đổi <0,25°; mất dữ liệu/khóa lỗi thì về tâm |
| GPS | Đọc vị trí và tốc độ, hiển thị bản đồ; phân biệt chưa nhận dữ liệu GPS, chưa có fix và dữ liệu cũ |
| INA219 | Đo điện áp và dòng toàn mạch/pin qua shunt R100 (100 mΩ), cấu hình PACK; chưa ngắt quá dòng |
| SOC/SOH | Pin 18650 3S, nhãn 10800 mAh, mốc hiển thị 9,6–12,6 V: SOC điện áp có lọc hoặc tích phân dòng khi INA219 đo toàn mạch và xác nhận mốc; SOH từ dung lượng nhập/chu kỳ đo đầy–cạn có xác nhận; NVS lưu dung lượng và checkpoint SOC |
| EEPROM AT24C512N | 64 KiB (1024 × 64 byte), địa chỉ I2C mặc định 0x50, trang ghi 128 byte, địa chỉ ô nhớ 16 bit; 890 mẫu định kỳ ghi mỗi 5 giây (khoảng 74 phút 10 giây), 5 phiên khởi động riêng, 128 sự kiện và 1 marker; mẫu chỉ ghi một lần; INA219/SOC vẫn cập nhật mỗi giây; đọc được bản ghi cũ; CRC + đọc lại sau ghi; vòng mẫu đóng băng qua reset khi có sự cố đến khi gõ `eeprom arm` |
| MQTT/web | Theo dõi trạng thái và cảnh báo; web không điều khiển xe; mất mạng không chặn task điều khiển |

Trạng thái xe: `LOCKED → READY → RELAY_WAIT → RUNNING`.
Trả ga về 0 → `READY`; MPU đang phục hồi → `SENSOR_WAIT`; lỗi chốt → `FAULT_LOCKED`.
Ga về 0 không tự xóa `FAULT_LOCKED`. Relay/PWM/góc servo trên web là **lệnh**, không phải phản hồi phần cứng.

Roll dùng complementary filter 500 ms, gyro ±250°/s và gia tốc ±2g; bỏ hiệu chỉnh gia tốc
khi độ lớn nằm ngoài 0,8–1,2g. Mất mẫu hoặc khoảng đọc >100 ms thì khởi tạo lại roll từ gia tốc.
Tilt phát hiện ngã vẫn tính từ gia tốc theo logic cũ. Đây là ước lượng một trục, không bảo đảm
giữ ngang khi cua kéo dài, tăng tốc mạnh hoặc đồng thời chúi/ngửa; chưa có phản hồi góc đèn.
Trục servo đặt dọc thân xe, MPU X hướng trước/Y ngang/Z lên. MG90S loại vị trí đã chạy trong bài thử riêng. Sau khi lắp, cần xác nhận chiều bù và góc cơ khí thực tế.

## 2. Chu kỳ xử lý, giám sát và lưu trữ

| Hạng mục | Hành vi hiện tại |
|---|---|
| Điều khiển động cơ và servo | Chu kỳ mục tiêu 20 ms |
| Điều khiển đèn | Khoảng 100 ms giữa các lần cập nhật |
| Mẫu dữ liệu trực tiếp | Khoảng 200 ms (5 Hz) và tạo mẫu ngay khi trạng thái điều khiển thay đổi |
| INA219/SOC và Monitor | Cập nhật khoảng mỗi giây |
| Nhật ký EEPROM | Mẫu định kỳ mỗi 5 giây khi vòng mẫu đang hoạt động. Sự kiện qua hàng đợi riêng |
| MQTT | Trạng thái động cơ trên `vehicle/motor` và dữ liệu hệ thống trên `vehicle/telemetry` dùng QoS 0. Cảnh báo ngã trên `vehicle/event` dùng QoS 1. Cả ba topic dùng `retain=false` |
| Dữ liệu cũ | Web cảnh báo sau 5 giây không nhận dữ liệu. Số đo nguồn quá 2,5 giây mất tính hợp lệ |

Chu kỳ tạo mẫu và độ trễ hiển thị trên web là hai chỉ tiêu riêng. Độ trễ hiển thị
phụ thuộc kết nối thực tế. Hàng đợi mạng ưu tiên mẫu mới nhất và bỏ mẫu quá 1,5 giây trước khi gửi.
Đơn vị chung: góc °, điện áp V, dòng mA, tốc độ m/s, thời gian ms.
Dùng cờ hợp lệ và `null` cho số đo không hợp lệ theo schema hiện có; lux -1 là chưa biết.
Trạng thái ghi EEPROM là kết quả hoàn tất gần nhất, không xác nhận từng bản tin web đã lưu.

Nhật ký có BOOT (phiên + nguyên nhân reset), FIRST_FIX, START, chuyển trạng thái,
mất/phục hồi MPU, CRASH và FAULT. Lưu vị trí GPS gần nhất kèm tuổi/cờ hợp lệ,
ga/PWM, nguồn, tilt/roll, lệnh servo/đèn và mã lỗi. Uptime không phải ngày giờ thực;
JNL3 lưu thêm UTC theo giây khi đã đồng bộ NTP/GPS, Excel hiển thị UTC+7.
Gõ `eeprom dump` + Enter trong Monitor để xem CSV. Xem [hướng dẫn xuất EEPROM](README.md#xuất-eeprom) để lưu CSV hoặc Excel. Vùng EVENT ghi vòng riêng;
Vòng mẫu giữ dữ liệu gần sự cố đầu tiên cho đến khi người dùng mở lại, không tự bảo vệ mọi sự cố sau đó. Khi đã đóng băng, mẫu định kỳ dừng ghi; sự kiện vẫn tiếp tục được lưu.

## 3. Kiểm thử trước khi coi là hoàn thành

Các ô dưới đây **chưa xác nhận đạt toàn bộ trên phiên bản hiện tại**.

- [ ] Reset khi ga cao: động cơ không tự chạy; về 0 rồi tăng ga mới chạy.
- [ ] Trả ga ≤2%: PWM về 0, relay thực tế ngắt được tải.
- [ ] MPU lỗi/ngã: dừng động cơ, đèn cảnh báo, servo hướng giữa, sự kiện được gửi khi có mạng.
- [ ] Thay đổi ánh sáng và nghiêng MPU: đèn/servo hoạt động đúng, không kẹt cơ khí.
- [ ] GPS có fix, mất fix, mất UART: Monitor và web phân biệt đúng.
- [ ] INA219 được đối chiếu với đồng hồ; EEPROM ghi và đọc lại đúng sau reset.
- [ ] BOOT/FIRST_FIX/START/FAULT ghi đúng; dump sau reset còn vòng mẫu đóng băng; thử `eeprom arm` sau khi đã xuất dữ liệu.
- [ ] SOC trên Monitor/web ghi rõ ước lượng điện áp; SOH chưa đo hiện chưa xác định; mất số đo hoặc dữ liệu cũ thì SOC không còn hiển thị như dữ liệu mới.
- [ ] Mất mạng/broker: điều khiển cục bộ tiếp tục, web báo cũ và cập nhật lại khi kết nối phục hồi.
- [ ] Chạy cùng động cơ/servo: kiểm tra reset, timeout và độ trễ web; lưu log để đối chiếu.

Mỗi lần thử ghi ngày, phiên bản firmware, phần cứng và kết quả.
Tắt nguồn trước khi thay đổi kết nối phần cứng để chuẩn bị bài thử.

## 4. Tình trạng và việc còn lại

**Đã từng quan sát:** motor chạy theo ga; MPU/BH1750 đọc được; GPS có FIX;
web nhận dữ liệu. Đây chưa phải nghiệm thu độ ổn định toàn hệ thống.

**Cần kiểm chứng lại trên mạch sau các lần thay module:** độ ổn định I2C khi tất cả cảm biến cùng hoạt động, lỗi ghi EEPROM và timeout MQTT. Các lần thử trước từng ghi nhận INA219/EEPROM không sẵn sàng; chưa kết luận đó là lỗi hiện tại.
Chưa có phản hồi relay/servo, đo RPM, bảo vệ quá dòng hoặc OTA.
SOC/SOH đã có phần mềm hiển thị nhưng chưa hiệu chuẩn/nghiệm thu trên pin thực:
SOC hiện là thang điện áp tuyến tính, không phải đường cong xả của cell.
SOH theo dung lượng = dung lượng thực đo / 10800 mAh × 100%, giới hạn 0–100%; chưa có số đo nên để trống.
Chỉ bật tích phân dòng khi đo được toàn bộ dòng pin và biết SOC ban đầu;
đã cấu hình PACK sau khi người dùng chuyển dây, chờ xác nhận mốc SOC. Mất mẫu quá 2,5 giây hoặc đọc lỗi thì ngừng
tích phân trong phiên chạy đó; đọc lại được sẽ dùng ước lượng điện áp.
Checkpoint SOC và dung lượng đo lưu trong NVS, không chiếm EEPROM nhật ký.
Sau reset chỉ khôi phục SOC khi người dùng xác nhận bằng `battery resume`;
không tự suy đoán dòng trong thời gian tắt máy. `battery test_full/test_empty`
đo dung lượng với điểm đầu/cuối do người dùng xác nhận; dữ liệu thiếu bị loại.
Xem mục pin trong [README phần mềm](README.md#đọc-dữ-liệu-giám-sát). Các giá trị này không thay thế BMS.

**Đề xuất, chưa coi là đã triển khai:**

1. Thêm lỗi MQTT chi tiết, RSSI, reconnect và thời gian gửi.
2. Tối ưu chu kỳ gửi dữ liệu nhanh/chậm sau khi đo độ trễ.
3. Công bố INA219 trước khi chờ EEPROM; phân biệt ghi đang chờ/thành công/lỗi/cũ.
4. Nhấp nháy đèn theo thời gian thực thay vì đếm lần gọi.
5. Tự thử lại cảm biến bus phụ với khoảng nghỉ tăng dần.
6. Thêm test tích hợp rồi tách nhỏ `main.cpp`.
