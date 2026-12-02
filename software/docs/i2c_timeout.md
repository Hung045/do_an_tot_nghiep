# Kiểm tra timeout I²C

Timeout từng xảy ra cả khi motor/servo không hoạt động. Chưa đủ bằng chứng để
quy nguyên nhân cho motor, nguồn hay phần mềm. Driver dùng bus MPU riêng và mutex
cho từng bus; không tự cho motor chạy lại sau mất MPU.
Theo yêu cầu thử nghiệm, timeout đọc MPU tăng từ 20 lên 30 ms. Chu kỳ điều khiển
mục tiêu vẫn 20 ms nên một lần đọc lỗi có thể kéo dài vòng lặp; thời hạn phục hồi
200 ms giữ nguyên. So sánh số lỗi trong cùng điều kiện trước/sau thay đổi, không
coi hết log timeout là bằng chứng nguồn và đường dây đã ổn định.

Firmware bổ sung log khi giao dịch trả về lỗi hoặc giao dịch thành công sau lỗi.
ESP-IDF 5.5.5 có thể trả ESP_ERR_INVALID_STATE sau hardware timeout, không chỉ
ESP_ERR_TIMEOUT. Vì INVALID_STATE cũng có thể do lỗi giao dịch khác, log dùng tên
ERROR kèm mã lỗi gốc, không gọi mọi lỗi là timeout. Các lần bị từ chối trong cooldown
không được đếm thêm. Log lỗi được giới hạn tối đa một dòng mỗi 2 giây trên từng bus:

```text
BoardI2c: I2C0 ERROR addr=0x68 op=WRITE_READ err=ESP_ERR_INVALID_STATE elapsed=... ms | SDA21=1 SCL22=1 (after driver) | total=...
BoardI2c: I2C0 transfer OK addr=0x68 after ... error(s); total=...
```

- I2C0, 0x68: MPU6050, SDA21/SCL22.
- I2C1, 0x40: INA219; 0x23/0x5C: BH1750; 0x50: EEPROM, SDA18/SCL19.
- Mức SDA/SCL được lấy sau khi driver trả về, có thể sau phục hồi. Cả hai bằng 1
  không chứng minh tín hiệu sạch lúc lỗi; mức 0 là dấu hiệu cần kiểm tra đường bus.
- Một giao dịch thành công trên bus chung không xác nhận tất cả thiết bị đã phục hồi.
- Cảnh báo GPIO conflict trong ESP-IDF có thể do cấu hình lại chân khi driver phục hồi.
  Nó không tự chứng minh code đã phân công trùng GPIO; project có kiểm tra trùng chân khi build.

## Lần thử tiếp theo

1. Flash firmware mới, giữ nguyên cấu hình 100 kHz và thử khi motor/servo không hoạt động.
   Ghi log từ khởi động đến ít nhất một timeout và phục hồi. Giữ cả dòng BoardI2c,
   MPU RECOVERING/RECOVERED và log driver trước đó.
2. Ngắt nguồn trước khi chỉnh dây. Kiểm tra mối hàn/giắc SDA, SCL, GND và dây nguồn
   của đúng thiết bị trong log; dùng dây ngắn, tránh tiếp xúc lỏng.
3. Đo nguồn 3,3 V ngay tại module so với GND của module; đồng hồ thường có thể bỏ lỡ
   sụt áp ngắn. Nếu có oscilloscope, kiểm tra nguồn và cạnh SDA/SCL tại thời điểm lỗi.
4. Kiểm tra module có điện trở kéo lên SDA/SCL chưa và chúng kéo lên 3,3 V, không phải 5 V.
   Không thêm nhiều bộ kéo lên song song khi chưa biết các điện trở sẵn có.
5. Nếu lỗi bus phụ, thử từng module riêng sau khi ngắt nguồn và thay đổi đấu dây;
   module bị tháo sẽ báo thiếu là bình thường. Nếu lỗi MPU, thử dây ngắn và module MPU
   khác để phân biệt module với đường dây/nguồn.

Không tắt khóa an toàn MPU để thử. Chỉ coi đã khắc phục sau khi chạy thử phần cứng
đủ lâu trong cùng điều kiện từng gây lỗi, không chỉ vì build hoặc test giả lập thành công.

Kiểm thử transport: `python tests/board_i2c_host_test.py <đường-dẫn-g++>`.
