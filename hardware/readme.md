# Phần cứng hệ thống giám sát xe điện

Mạch dùng ESP32 DOIT DevKit V1. Sơ đồ nguyên lý và PCB được thiết kế bằng Altium Designer; PCB được người thực hiện làm thủ công.

## File thiết kế

- [Project Altium](ic_xe_dien/ic_xe_dien.PrjPcb)
- [Schematic](ic_xe_dien/ic_xe_dien.SchDoc)
- [PCB](ic_xe_dien/PCB2.PcbDoc)

## Thành phần và nguồn

ESP32, biến trở tay ga, module điều khiển motor LR7843, relay 5 V qua transistor C1815, đèn LED 3,3 V / 1 W, servo MG90S, MPU6050, BH1750, INA219, EEPROM AT24C512N và GPS NEO-6M.

Pin sử dụng là pack 18650 3S, dung lượng nhãn 10800 mAh. Firmware dùng 9,6 V và 12,6 V làm mốc thấp/cao cho ước lượng hiển thị pin. Module LM2596 hạ áp pack xuống 5 V cho các tải phù hợp; ESP32 và các module phải được cấp đúng điện áp. Servo dùng nguồn 5 V riêng đủ dòng, nối chung GND với ESP32. Biến trở lấy 3,3 V.

INA219 địa chỉ 0x40, shunt R100 (100 mΩ), được cấu hình đo dòng toàn bộ mạch/pin. Trên sa bàn, dương pin nối VIN− và VIN+ nối tải. Firmware đảo dấu số đo để dòng xả hiển thị dương. Các nhánh cần đo phải đi qua shunt. INA219 chỉ đo lường, không ngắt quá dòng.

## Sơ đồ chân theo firmware

| Chức năng | GPIO ESP32 |
|---|---:|
| Tay ga (ADC1 channel 5) | 33 |
| PWM động cơ LR7843 | 32 |
| PWM đèn tại P1 | 25 |
| C1815 điều khiển relay (HIGH = relay ON) | 26 |
| Tín hiệu servo MG90S | 27 |
| MPU6050 SDA / SCL | 21 / 22 |
| BH1750, EEPROM, INA219 SDA / SCL | 18 / 19 |
| GPS: ESP32 TX → GPS RX | 17 |
| GPS: ESP32 RX ← GPS TX | 16 |

MPU6050 dùng I2C0, địa chỉ 0x68. BH1750, INA219 và EEPROM dùng I2C1; địa chỉ lần lượt 0x23 (hoặc 0x5C), 0x40 và 0x50. GPS dùng UART2 ở 9600 baud. Cấu hình firmware nằm trong [BoardConfig.h](../software/components/board_config/include/BoardConfig.h).

## Hoạt động chính

- Motor nhận PWM theo biến trở; relay đóng/ngắt tải qua tầng C1815. Mức GPIO26 HIGH ra lệnh relay ON.
- Đèn pha trên sa bàn là LED 3,3 V / 1 W nối trực tiếp vào GPIO25 qua P1. Tháo LED khỏi kết nối trực tiếp trước khi cấp nguồn thử. Khi cần chạy đèn công suất, dùng GPIO25 làm tín hiệu PWM cho driver giới hạn dòng và cấp nguồn LED qua driver.
- Servo MG90S bù nghiêng ngang theo tỷ lệ lệnh 1:1, tâm 90°, giới hạn lệnh 20–160°. Firmware ánh xạ danh định 500–2500 µs cho 0–180°; khi xe thẳng, mục tiêu trở về 90°. Góc cơ khí thực tế cần kiểm tra sau lắp.
- Module GPS GY-NEO6MV2 cấp nguồn `3V3`.
- Nghiêng từ 60° liên tục 200 ms làm hệ thống khóa motor theo logic firmware.

## Tiến độ phần cứng

- Schematic và PCB 1 mặt (không câu dây thủ công, 0 via) đã được thiết kế trên Altium Designer và gia công thủ công.
- Đã thử tích hợp đọc MPU6050, BH1750, EEPROM, INA219 và điều khiển các đầu ra; đã ghi nhận GPS `FIX` ngoài trời và tốc độ `SPEED` trong log, nhưng chưa thử nghiệm thực tế đi đường trên xe thật.
- MG90S đã được thử bằng project riêng và điều khiển trên sa bàn; bảng sai số hiệu chuẩn định lượng bằng thiết bị chuẩn (DMM, oscilloscope, lux kế) và dung lượng xả SOH chưa thực hiện xong.
- Chưa ghi nhận kết quả ERC/DRC và biên bản kiểm tra điện chi tiết sau khi làm PCB thủ công.

Trước khi cấp nguồn toàn mạch, kiểm tra chập nguồn, cực tính và thông mạch GND; đo các đường 5 V/3,3 V; xác nhận INA219 thực sự nằm trên đường dòng toàn mạch. Thử từng khối trước khi nối tải motor.

Firmware và hướng dẫn nạp: [software/README.md](../software/README.md).
