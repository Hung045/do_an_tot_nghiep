# Hiệu chuẩn SOC/SOH cho pack 3S

Firmware hiện cấu hình pack Li-ion 18650 3S, dung lượng nhãn 10.800 mAh,
điện áp hiển thị 9,6–12,6 V và INA219 R100 đo trên đường dòng toàn pack.
SOC điện áp là ước lượng tuyến tính, không phải phần trăm dung lượng chính xác.
SOH chỉ có giá trị sau khi đo được dung lượng sử dụng thực tế; firmware không
tự suy ra SOH từ điện áp hay tự mặc định 100%.

## Kiểm tra trước khi hiệu chuẩn

- Xác nhận đường dòng đi qua INA219 theo chiều pin dương → `VIN-`, `VIN+` →
  tải/xe; mọi nhánh tải và sạc phải nằm sau cảm biến. Firmware đảo dấu đọc để
  dòng xả hiển thị là số dương.
- Module đang cấu hình R100 (0,1 Ω), thang đo dòng tối đa 3,2 A. Không dùng
  phép đo nếu dòng có thể vượt thang đo hoặc shunt nóng bất thường. INA219 không
  thay thế BMS, cầu chì hay bảo vệ quá dòng.
- Đo dung lượng bằng bộ phân tích pin hoặc tải điện tử phù hợp pack 3S, có BMS
  hoạt động và bộ sạc Li-ion 3S. Không xả bằng cách ghì motor, làm kẹt motor,
  hoặc cố tình kích BMS.
- Chỉ thực hiện phép thử có kiểm soát, tại nơi thông thoáng, có người theo dõi.
  Dừng nếu pack, dây hoặc shunt nóng, phồng, có mùi, hoặc điện áp bất thường.

## Gửi lệnh

Đóng ESP-IDF Monitor trước khi dùng script vì cổng COM chỉ mở được bởi một ứng
dụng tại một thời điểm. Từ thư mục `software` chạy, ví dụ:

```powershell
python tools/battery_control.py status --port COM9
```

Các lệnh tương ứng cũng có thể nhập trực tiếp trong Monitor (mỗi lệnh kết thúc
bằng Enter): `battery status`, `battery full`, `battery test_full`,
`battery test_empty`, `battery cancel`, `battery resume`.

| Lệnh | Tác dụng |
| --- | --- |
| `status` | In phạm vi đo, dung lượng đã biết, trạng thái phép thử và mAh xả tích lũy. |
| `full` | Xác nhận SOC = 100% sau khi đã sạc đầy; không đo dung lượng/SOH. |
| `test_full` | Bắt đầu phép đo từ pack đã sạc đầy; xóa mAh phép thử trước đó. |
| `test_empty` | Kết thúc khi tải phân tích đã đạt điểm kết thúc sử dụng được; ghi dung lượng đo và tính SOH. Cần ít nhất 60 giây dữ liệu liên tục hợp lệ. |
| `cancel` | Hủy phép thử hiện tại. |
| `resume` | Dùng SOC checkpoint đã lưu sau khi xác nhận đó vẫn là cùng pack và không bị sạc/xả khi tắt nguồn. |

## Quy trình dung lượng

1. Tắt/nép tải của xe và nối pack với bộ phân tích tải sao cho dòng xả toàn pack
   vẫn đi qua INA219. Giữ ESP32 và INA219 hoạt động để ghi nhận dòng. Không để
   bộ phân tích vượt giới hạn điện áp/dòng của pack, INA219 hoặc shunt.
2. Sạc pack bằng bộ sạc 3S đến khi bộ sạc báo hoàn tất theo quy trình của pack.
   Khi điện áp INA219 đọc mới và hợp lệ, gửi `battery test_full`.
3. Xả qua bộ phân tích theo điều kiện dòng và điện áp kết thúc do nhà sản xuất
   cell/pack quy định. Không mặc định 9,6 V là ngưỡng an toàn cho mọi cell;
   đây chỉ là mốc hiển thị SOC đã thống nhất trong project.
4. Khi bộ phân tích kết thúc ở ngưỡng sử dụng an toàn, gửi `battery test_empty`.
   Đọc phản hồi `BATTERY command=... OK` và `BATTERY scope=PACK | capacity=...`.
   Nếu dữ liệu bị ngắt quá 2,5 giây, lỗi cảm biến, hoặc phát hiện sạc trong lúc
   thử, firmware đánh dấu phép thử `INVALID`; sửa nguyên nhân rồi đo lại từ đầy.
5. Sau phép thử hợp lệ, SOH theo dung lượng là
   `100 × dung lượng đo được / 10.800 mAh`, giới hạn 0–100%, và được lưu trong
   NVS theo cấu hình dung lượng thiết kế hiện tại. Ví dụ 8.640 mAh tương ứng
   80%; đây chỉ là ví dụ tính toán.

Phép thử đang chạy không được khôi phục sau reset. SOC checkpoint chỉ được lưu
định kỳ trong NVS; firmware không tự dùng lại sau reset vì không biết pin đã
được sạc/xả trong thời gian tắt. Khi thay pack hoặc đổi dung lượng nhãn, phải
hiệu chuẩn lại; không coi SOH là phép đo điện trở trong hay đánh giá đầy đủ độ
an toàn của pin.

`test_empty` chỉ xác nhận rằng người vận hành cho phép kết thúc phép thử; firmware
không tự phát hiện điểm cạn pin và không tự ngắt tải. Tải phân tích phải có cơ
chế ngắt riêng đúng thông số pack.
