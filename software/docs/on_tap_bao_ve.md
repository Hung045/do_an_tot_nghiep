# Phân chia ôn tập bảo vệ đồ án

Bảng [phân công theo từng file](phan_cong_tung_file.md) ghi người học chính, mức ôn và nội dung cần nắm. Dùng bảng đó khi đọc project, rồi quay lại đây để tập câu hỏi và demo.

Bám theo **Bảng phân công nhiệm vụ** trong [báo cáo đồ án](../../report/DATN_D22_NguyenDinhHung_TranAnhHoc.docx). Hai bạn cùng đọc chức năng và tiêu chí kiểm thử trong [SPEC.md](../SPEC.md), sau đó học sâu phần được giao. Khi đọc một chức năng, lần theo **đầu vào → xử lý → đầu ra → bằng chứng thử nghiệm → giới hạn** để có thể giải thích mà không cần mở mã nguồn.

## Trần Anh Học — B22DCDT128

**Phụ trách phần cứng, điều khiển động cơ, đo điện áp/dòng và ước lượng pin.** Khi trình bày, đi từ sơ đồ sa bàn ở mục 3.1 đến kết quả vận hành và giám sát nguồn ở mục 3.3.1.

| Nhóm kiến thức | File cần đọc | Nội dung cần tự giải thích |
| --- | --- | --- |
| Nguồn, mạch công suất và PCB | [Tài liệu phần cứng và file Altium](../../hardware/readme.md), [BoardConfig.h](../components/board_config/include/BoardConfig.h) | Vẽ lại đường nguồn từ pin 3S qua INA219 đến các nhánh tải. Giải thích LM2596, LR7843, vai trò C1815 và relay. Chỉ được vị trí P1, đầu nối motor và đường tín hiệu servo trên sơ đồ. Phân biệt mạch đèn thực tế trên sa bàn với phương án có driver giới hạn dòng. |
| Đọc ga và điều khiển motor | [MotorController.cpp](../components/motor_controller/MotorController.cpp#L67), [vòng điều khiển trong main.cpp](../main/main.cpp#L874) | Đi từ giá trị ADC đến tay ga %, giá trị sau lọc và PWM. Giải thích vì sao ga và PWM có thể lệch khi thay đổi ga, vì sao cần mức ≤2% để sẵn sàng, ngưỡng ≥5% để bắt đầu và chờ relay khoảng 100 ms trước khi phát PWM. |
| Đo điện áp và dòng | [PowerMonitor.cpp](../components/power_monitor/PowerMonitor.cpp#L145), [BoardConfig.h](../components/board_config/include/BoardConfig.h#L58) | Giải thích shunt R100 = 0,1 Ω và quan hệ `Vshunt = I × Rshunt`. Tính ví dụ 1 A tương ứng 100 mV trên shunt. Trên sa bàn, dương pin nối `VIN−`, `VIN+` nối tải, firmware đảo dấu để dòng xả hiển thị dương. Phân biệt giá trị tính toán với dòng thực đo. |
| SOC, SOH và kết quả đo | [BatteryEstimator.cpp](../components/power_monitor/BatteryEstimator.cpp#L52), [hướng dẫn hiệu chuẩn](battery_calibration.md), [tác vụ lưu trữ](../main/main.cpp#L305) | Giải thích SOC theo điện áp và khi nào firmware dùng tích phân dòng. Minh họa trên thang 9,6–12,6 V và biết đây là mốc hiển thị SOC. SOH cần dung lượng thực đo so với 10.800 mAh. Khi chưa hiệu chuẩn, giải thích vì sao Monitor hiện `SOH=--`. |

**Câu hỏi tự luyện**

1. **Vì sao trả tay ga về 0 mà không giảm PWM từ từ?** Khi có mẫu ga ≤2% hợp lệ, firmware bỏ qua giới hạn tốc độ thay đổi PWM, đặt PWM về 0 rồi ra lệnh ngắt relay.
2. **PWM 50% nói được gì về tốc độ xe?** Nó cho biết duty cycle của lệnh điều khiển. Tốc độ xe đọc từ GPS, còn tốc độ trục động cơ cần phép đo RPM riêng.
3. **INA219 báo 0 mA và báo `DATA_UNAVAILABLE` khác nhau thế nào?** Một trường hợp là giá trị đọc được, trường hợp còn lại là không có mẫu mới hợp lệ để kết luận về dòng.
4. **Tại sao SOC đã có nhưng SOH chưa có?** SOC điện áp ước lượng lượng pin còn lại tại thời điểm đó. SOH theo dung lượng cần biết pin thực tế còn chứa được bao nhiêu mAh so với dung lượng nhãn.

## Nguyễn Đình Hùng — B22DCDT132

**Phụ trách kiến trúc firmware, MPU6050 và đèn thích ứng, GPS, EEPROM, MQTT, web và xuất dữ liệu.** Khi trình bày, đi từ phần tích hợp ở mục 3.2 đến các kết quả ở mục 3.3.2–3.3.4.

| Nhóm kiến thức | File cần đọc | Nội dung cần tự giải thích |
| --- | --- | --- |
| Tác vụ và I²C | [main.cpp](../main/main.cpp#L51), [BoardConfig.cpp](../components/board_config/BoardConfig.cpp) | Vẽ trên giấy luồng Control → Telemetry → Network và nhánh Storage. Giải thích MPU6050 dùng bus riêng, BH1750/EEPROM/INA219 chia sẻ bus còn lại, Mutex bảo vệ giao dịch trên từng bus và tác vụ mạng tách khỏi vòng điều khiển. |
| Phát hiện nghiêng, đèn và servo | [CrashDetector.cpp](../components/crash_detector/CrashDetector.cpp#L108), [MpuHealth.h](../components/crash_detector/include/MpuHealth.h), [AdaptiveServo.cpp](../components/headlight_controller/AdaptiveServo.cpp#L75), [HeadlightController.cpp](../components/headlight_controller/HeadlightController.cpp#L136) | Phân biệt `tilt` dùng phát hiện ngã với `roll` dùng bù ngang. Giải thích ngưỡng 60° duy trì 200 ms, mục tiêu servo `90° − roll` giới hạn 20–160° và vì sao dùng hai ngưỡng 30/60 lux để bật/tắt đèn. |
| GPS và thời gian | [GpsTracker.cpp](../components/gps_tracker/GpsTracker.cpp), [VehicleClock.cpp](../components/telemetry_link/VehicleClock.cpp) | Giải thích GGA cung cấp chất lượng fix/số vệ tinh, RMC cung cấp tốc độ và dữ liệu thời gian. Nhận biết `NO_DATA`, `NO_FIX` và dữ liệu cũ. Phân biệt thời gian từ bật máy và giờ Việt Nam trên báo cáo. |
| EEPROM và bản xuất | [FlightRecorder.cpp](../components/data_logger/FlightRecorder.cpp), [cấu trúc nhật ký](eeprom_journal.md), [export_eeprom.py](../tools/export_eeprom.py), [eeprom_to_excel.py](../tools/eeprom_to_excel.py) | Lần một mẫu từ firmware đến bản ghi 64 byte, kiểm tra CRC32 và đọc lại sau ghi, rồi xuất Excel. Nhớ 890 mẫu định kỳ mỗi 5 giây, 5 ô phiên khởi động, 128 ô sự kiện và 1 ô đánh dấu. Giải thích vì sao bảo toàn vòng mẫu khi xảy ra sự cố và vì sao dòng đầu Excel có thể thiếu giờ hoặc GPS. |
| MQTT và dashboard | [TelemetryLink.cpp](../components/telemetry_link/TelemetryLink.cpp), [app.js](../web/app.js), [README dashboard](../web/README.md) | Theo dõi một bản tin từ ESP32 → Mosquitto → dashboard. ESP32 gửi MQTT qua cổng 1883 trong cấu hình LAN, trình duyệt nhận qua WebSocket cổng 9001. Dữ liệu thường dùng QoS 0, cảnh báo ngã dùng QoS 1, cả ba topic dùng `retain=false`. |

**Câu hỏi tự luyện**

1. **Vì sao mất mạng mà hệ thống vẫn khóa motor khi phát hiện nghiêng?** Vòng điều khiển ra lệnh tại ESP32. Tác vụ mạng nhận bản sao dữ liệu qua hàng đợi và chạy riêng.
2. **Chu kỳ 20 ms, 200 ms, 1 giây và 5 giây đại diện cho việc gì?** Lần lượt là chu kỳ mục tiêu của điều khiển motor/servo, nhịp tạo mẫu trực tiếp, nhịp INA219/SOC và Monitor, và nhịp mẫu EEPROM. Độ trễ tới web cần đo riêng.
3. **CRC32 và vòng lưu sự cố giải quyết hai vấn đề gì?** CRC32 phát hiện sai lệch trong dữ liệu bản ghi. Vòng mẫu đóng băng để các mẫu mới không ghi đè lịch sử gần sự cố đầu tiên, còn vùng sự kiện vẫn ghi riêng.
4. **Vì sao GPS chưa fix mà web vẫn hiển thị tay ga và pin?** Trạng thái hợp lệ của GPS độc lập với MQTT và các cảm biến còn lại.

## Phần hai người phải giải thích được

1. **Luồng chạy bình thường.** Tay ga → ADC → lọc và máy trạng thái → PWM/relay → Monitor, nhật ký và dashboard. Học giải thích đường tín hiệu và đầu ra. Hùng giải thích cách trạng thái được đưa đến các nơi hiển thị.
2. **Luồng khi có sự cố.** MPU6050 → xác nhận tilt → firmware ra lệnh PWM 0 và relay OFF → EEPROM ghi sự kiện → MQTT gửi cảnh báo khi kết nối cho phép. Hùng giải thích điều kiện phát hiện. Học giải thích khối chấp hành và cách xác nhận tải thật đã ngắt.
3. **Giới hạn của bằng chứng.** Relay OFF, PWM và góc servo trên giao diện là lệnh. Để khẳng định thời điểm tiếp điểm mở, thời điểm trục motor ngừng quay hoặc góc cơ khí thực tế, cần phép đo tương ứng. Dùng đúng bảng hoặc ảnh cho từng kết luận.

## Demo đề xuất và lịch tập

| Đoạn demo | Người nói chính | Nội dung và bằng chứng |
| --- | --- | --- |
| 1. Mở đầu | Cả hai | Nói mục tiêu trong hai câu. Học chỉ các khối trên sa bàn. Hùng chỉ luồng dữ liệu lên web và EEPROM. |
| 2. Khởi động và vận hành | Học | Giải thích `LOCKED → READY → RELAY_WAIT → RUNNING`, rồi trả ga xuống để về `READY`. Dùng Monitor hoặc video đã ghi. Đọc một ví dụ điện áp, dòng và SOC. |
| 3. Đèn thích ứng và cảnh báo | Hùng | Trình bày bù theo roll và logic phát hiện nghiêng. Minh họa khi nghiêng rồi về tâm bằng sa bàn đã chuẩn bị hoặc video. Dùng dữ liệu đã xác nhận để trình bày sự cố và quá trình ngắt motor. |
| 4. Xem từ xa và truy xuất | Hùng | Mở dashboard, chỉ GPS, trạng thái và dấu dữ liệu cũ. Mở file Excel đã kiểm tra, chỉ 5 dòng phiên và một sự kiện nếu file có. Học giải thích cột điện áp/dòng và giới hạn phép đo. |
| 5. Kết luận | Cả hai | Mỗi người nêu một kết quả có bằng chứng và một giới hạn của khối mình phụ trách. |

- **Buổi 1 — Ôn theo phần.** Mỗi người tự vẽ một sơ đồ, giải thích phần mình trong 3–4 phút và chọn hai bằng chứng từ [thư mục report](../../report).
- **Buổi 2 — Ôn chéo.** Học nói lại luồng MPU → khóa motor → gửi cảnh báo. Hùng nói lại luồng ADC → PWM → relay và phân biệt SOC/SOH. Đổi vai hỏi theo các câu tự luyện.
- **Buổi 3 — Tổng duyệt.** Chạy thứ tự demo một lần với đồng hồ bấm giờ theo thời lượng hội đồng quy định. Chuẩn bị bản dự phòng bằng video, ảnh và Excel đã kiểm tra cho các phần phụ thuộc GPS hoặc Wi-Fi.

Trước tổng duyệt, đối chiếu đúng file Excel đang được dẫn trong báo cáo. Bản Word dẫn `eeprom_20261211_124325.xlsx`, còn file đó chưa có trong `software/exports` tại lúc lập hướng dẫn này. Nếu dùng bản xuất khác, đối chiếu lại các số đếm và kết luận trong báo cáo. Phần thông số đèn cũng cần dùng đúng hiện trạng đã ghi trong tài liệu phần cứng.
