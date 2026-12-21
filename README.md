# Đồ án tốt nghiệp — hệ thống giám sát xe điện

Project gồm firmware ESP32 trong `software/` và tài liệu/sơ đồ phần cứng trong `hardware/`. Hệ thống prototype giám sát trạng thái xe, điều khiển motor và đèn, phát hiện nghiêng bằng MPU6050, đọc GPS, đo điện áp/dòng bằng INA219, ghi nhật ký EEPROM và gửi telemetry qua Wi-Fi/MQTT.

## Cấu hình phần cứng đã thống nhất

- ESP32 DOIT DevKit V1.
- GPIO33: biến trở tay ga; GPIO32: PWM LR7843; GPIO25: PWM đèn tại P1 (sa bàn hiện nối LED trực tiếp; xem yêu cầu cấp dòng trong tài liệu phần cứng); GPIO26 HIGH: C1815 bật relay; GPIO27: tín hiệu MG90S.
- Servo MG90S: tâm 90°, giới hạn lệnh 20–160°; ánh xạ xung danh định 500–2500 µs cho 0–180°.
- INA219 với shunt R100 (100 mΩ), cấu hình đo dòng toàn pack. Dương pin nối VIN−, VIN+ nối tải. Dòng xả được quy ước dương trong firmware. EEPROM thay chip AT24C512N, 64 KiB.
- Động cơ GA25-370 qua module LR7843 và tiếp điểm relay đúng dòng định mức.
- Pin 18650 3S, dung lượng nhãn 10800 mAh; mốc hiển thị điện áp 9,6–12,6 V.
- LM2596 hạ áp; relay điều khiển qua C1815.
- PCB được làm thủ công. Kiểm tra đối chiếu chân và đường nguồn với schematic trước khi cấp tải.

## Tài liệu

- Firmware, build/flash và cấu hình: [software/README.md](software/README.md)
- Đặc tả hành vi và pin map: [software/SPEC.md](software/SPEC.md)
- Tài liệu phần cứng: [hardware/readme.md](hardware/readme.md)
- Kiểm tra hiệu chuẩn pin: [software/docs/battery_calibration.md](software/docs/battery_calibration.md)

Firmware hiện là prototype. INA219 chưa tự bảo vệ quá dòng; SOC/SOH và thời gian phản hồi cần được đánh giá bằng phép đo thực tế. Không ghi kết quả thử nghiệm chưa đo được thành số liệu báo cáo.
