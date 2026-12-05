# SOC và SOH

SOC là dung lượng còn lại ước tính; SOH ở đây chỉ là tỷ lệ dung lượng sử dụng đo
được so với dung lượng thiết kế. Không đánh giá nội trở hoặc sức khỏe từng cell.

## Điều kiện phần cứng

- Người dùng xác nhận đã chuyển đo toàn mạch; cấu hình
  `DEMO_BATTERY_CURRENT_MEASURES_WHOLE_PACK=1`. Kiểm tra INA219 thực sự
  đo toàn bộ dòng pin, gồm tải phụ và dòng sạc nếu có. Chế độ PACK không tự xác minh dây nối.
- Người dùng báo dòng khoảng 1 A. Cấu hình INA219 hiện là 3,2 A; cần kiểm tra cả
  dòng khởi động/kẹt motor, không chỉ dòng chạy. Không coi dải đo là định mức chịu
  dòng của toàn bộ module, dây hoặc PCB.
- Xác nhận BMS, bộ sạc và giới hạn sử dụng của pack trước khi đo dung lượng.
  Chương trình không điều khiển bộ sạc/tải, không cân bằng cell và không thay BMS.
- Kiểm tra chiều dòng: xả phải dương sau hiệu chỉnh `DEMO_BATTERY_DISCHARGE_SIGN`;
  đo và nhập offset khi không có dòng qua shunt. Dung lượng 10.800 mAh phải là
  dung lượng cả pack; nối tiếp cell không cộng Ah.

## SOC

Chưa có mốc dung lượng: dùng điện áp với lọc thời gian 5 giây, nhãn VOLTAGE_EST.
Đây vẫn là ước tính tuyến tính thô, không phải đường cong pin đã hiệu chỉnh.
Mất nguồn pin/điện áp phi lý trả về chưa xác định thay vì 0% giả.

Sau khi pin thực sự đầy, dùng `battery full` để xác nhận SOC 100% và bắt đầu
đếm điện lượng. Chỉ chấp nhận khi đo PACK và dữ liệu cảm biến còn mới.
Lấy tích phân dòng có dấu: xả giảm SOC, sạc tăng SOC, giới hạn 0–100%.
Mất mẫu hoặc khoảng cách mẫu vượt 2,5 giây làm mất tính liên tục: chuyển về
VOLTAGE_EST. Xác nhận lại một mốc SOC để bắt đầu đếm lại, không tự bù dòng bị mất.

NVS lưu mốc SOC định kỳ 60 giây, không ghi EEPROM nhật ký. Sau reset không tự dùng
lại vì không biết pin sạc/xả khi ESP32 tắt. `battery resume` là xác nhận của người
dùng rằng pin không thay đổi đáng kể ngoài thời gian theo dõi; mốc lưu có thể cũ
tới khoảng một phút. Nếu không chắc, không dùng resume; xác nhận đầy ở lần sạc sau.

## Đo dung lượng để tính SOH

1. Chuyển đúng sang đo PACK; kiểm tra offset, chiều dòng, BMS và pin đầy bằng
   bộ sạc đúng loại. Gửi `battery test_full` để bắt đầu đo từ đầy.
2. Xả bằng tải phù hợp trong giới hạn do nhà sản xuất pin/BMS quy định; giữ ESP32
   và cảm biến hoạt động liên tục. Không reset, không sạc xen giữa.
3. Khi đạt điểm kết thúc sử dụng đã xác định, dừng tải và gửi `battery test_empty`
   trong khi ESP32/cảm biến vẫn hoạt động. Không chờ BMS cắt mất nguồn ESP32.
4. Chương trình tính SOH = dung lượng đo / dung lượng thiết kế × 100%, lưu dung
   lượng vào NVS và đặt SOC 0% tại mốc bạn vừa xác nhận.

Thử nghiệm phải dài ít nhất 60 giây; điều này chỉ ngăn kết thúc ngay do bấm nhầm,
không chứng minh đã xả đủ chu kỳ. Độ chính xác phụ thuộc điểm đầu/cuối và tải đo.
Dòng sạc sau hiệu chỉnh dưới −20 mA, mất mẫu hoặc gián đoạn quá 2,5 giây hủy
phép đo; không cập nhật SOH từ dữ liệu thiếu. Kết quả SOH trước đó vẫn giữ nguyên.
`battery cancel` hủy phép đo chủ động. Reset cũng kết thúc phép đo chưa hoàn tất.
Dung lượng đo chỉ tự nạp lại nếu dung lượng thiết kế trong cấu hình vẫn khớp.
Giá trị `DEMO_BATTERY_MEASURED_CAPACITY_MAH` dương do người dùng nhập được ưu tiên
hơn NVS khi khởi động. Đổi pack phải xóa/hiệu chỉnh lại dữ liệu trước khi dùng.

## Gửi lệnh từ máy tính

Đóng ESP-IDF Monitor để nhường cổng COM. Công cụ dùng pyserial đã cài:

```powershell
python tools/battery_control.py status --port COM9
python tools/battery_control.py full --port COM9
python tools/battery_control.py test_full --port COM9
python tools/battery_control.py test_empty --port COM9
python tools/battery_control.py cancel --port COM9
python tools/battery_control.py resume --port COM9
```

Chỉ chạy lệnh tương ứng với điều kiện thực tế, không chạy tuần tự tất cả các dòng.
`status` chỉ đọc trạng thái. Công cụ giữ DTR/RTS tắt để tránh chủ động reset;
một số adapter vẫn có thể gây reset khi mở cổng, cần kiểm tra trên mạch trước
khi đo dài. Nếu reset xảy ra thì phép đo không được tiếp tục tự động.
