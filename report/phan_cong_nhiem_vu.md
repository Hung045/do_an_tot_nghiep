# Phân công ôn tập theo từng file

Nguồn phân công là Bảng phân công nhiệm vụ trong [bản báo cáo Word](../../report/DATN_D22_NguyenDinhHung_TranAnhHoc.docx). **Học = Trần Anh Học (B22DCDT128)** và **Hùng = Nguyễn Đình Hùng (B22DCDT132)**. Bảng có 84 file hiện diện trong bộ mã nguồn, thiết kế và hồ sơ của repo, gồm 24 file Học học chính, 49 file Hùng học chính và 11 file ôn chung. Số file khác nhau vì một phần việc thiết kế mạch nằm trong ít file Altium, còn mỗi module firmware có mã nguồn, header và cấu hình build riêng.

**Học kỹ** là có thể lần luồng và trả lời phản biện. **Đọc hiểu** là nêu được đầu vào, đầu ra hoặc dùng được làm bằng chứng. **Tham khảo** là biết file dùng vào việc gì. Người học chính chịu trách nhiệm giải thích chi tiết, người còn lại nắm các điểm giao tiếp với phần mình.

Phạm vi gồm file đang theo dõi trong Git và file báo cáo/Excel mới hiện diện. Cấu hình cục bộ `sdkconfig`, thư mục `build`, bản sao build và cache là dữ liệu sinh ra khi làm việc. Hai bạn chỉ cần biết tác dụng của chúng. Các tài liệu nhị phân được phân công theo vai trò trong project, chưa nghiệm thu PCB hay phát lại video trong lần rà soát này.

## Cây thư mục và người giám sát

**[Học]** hoặc **[Hùng]** cho biết người theo dõi file, đối chiếu khi có thay đổi và giải thích nội dung khi bảo vệ. **[Cả hai]** ở một thư mục có nghĩa là mỗi người theo dõi các file được ghi tên mình bên trong. Với file ghi **[Cả hai]**, hai bạn kiểm tra cùng nhau. Bảng bên dưới giải thích phần cần nắm ở từng file.

```text
do_an_tot_nghiep/
├── .vscode/  [Hùng]
│   └── settings.json  [Hùng]
├── hardware/  [Học]
│   ├── ic_xe_dien/  [Học]
│   │   ├── __Previews/  [Học]
│   │   │   └── ic_xe_dien.SchDocPreview  [Học]
│   │   ├── ic_xe_dien.PrjPcb  [Học]
│   │   ├── ic_xe_dien.PrjPcbStructure  [Học]
│   │   ├── ic_xe_dien.SchDoc  [Học]
│   │   ├── PCB2.PcbDoc  [Học]
│   │   └── Project Outputs for ic_xe_dien/  [Học]
│   │       ├── ic_xe_dien.xlsx  [Học]
│   │       └── pcb_manual.pdf  [Học]
│   └── readme.md  [Học]
├── README.md  [Cả hai]
├── report/  [Cả hai]
│   ├── check_turnitin_DATN_D22_NguyenDinhHung_TranAnhHoc .pdf  [Cả hai]
│   ├── DATN_D22_NguyenDinhHung_TranAnhHoc.docx  [Cả hai]
│   ├── DATN_D22_NguyenDinhHung_TranAnhHoc.pdf  [Cả hai]
│   ├── log_monitor_locked.PNG  [Học]
│   ├── log_monitor_ready.PNG  [Học]
│   ├── log_monitor_running.PNG  [Học]
│   ├── readme.md  [Cả hai]
│   ├── video_locked.mp4  [Học]
│   ├── video_running.mp4  [Học]
│   ├── web_dashboard_locked.png  [Hùng]
│   ├── web_dashboard_ready.png  [Hùng]
│   └── web_dashboard_running.png  [Hùng]
└── software/  [Cả hai]
    ├── .clangd  [Hùng]
    ├── .gitignore  [Hùng]
    ├── .vscode/  [Hùng]
    │   └── launch.json  [Hùng]
    ├── CMakeLists.txt  [Hùng]
    ├── components/  [Cả hai]
    │   ├── board_config/  [Cả hai]
    │   │   ├── BoardConfig.cpp  [Hùng]
    │   │   ├── CMakeLists.txt  [Hùng]
    │   │   └── include/  [Học]
    │   │       └── BoardConfig.h  [Học]
    │   ├── crash_detector/  [Hùng]
    │   │   ├── CMakeLists.txt  [Hùng]
    │   │   ├── CrashDetector.cpp  [Hùng]
    │   │   └── include/  [Hùng]
    │   │       ├── CrashDetector.h  [Hùng]
    │   │       └── MpuHealth.h  [Hùng]
    │   ├── data_logger/  [Hùng]
    │   │   ├── CMakeLists.txt  [Hùng]
    │   │   ├── DataLogger.cpp  [Hùng]
    │   │   ├── FlightRecorder.cpp  [Hùng]
    │   │   └── include/  [Hùng]
    │   │       ├── DataLogger.h  [Hùng]
    │   │       └── FlightRecorder.h  [Hùng]
    │   ├── gps_tracker/  [Hùng]
    │   │   ├── CMakeLists.txt  [Hùng]
    │   │   ├── GpsTracker.cpp  [Hùng]
    │   │   └── include/  [Hùng]
    │   │       ├── GpsTracker.h  [Hùng]
    │   │       └── GpsUtc.h  [Hùng]
    │   ├── headlight_controller/  [Hùng]
    │   │   ├── AdaptiveServo.cpp  [Hùng]
    │   │   ├── CMakeLists.txt  [Hùng]
    │   │   ├── HeadlightController.cpp  [Hùng]
    │   │   └── include/  [Hùng]
    │   │       ├── AdaptiveServo.h  [Hùng]
    │   │       └── HeadlightController.h  [Hùng]
    │   ├── motor_controller/  [Học]
    │   │   ├── CMakeLists.txt  [Học]
    │   │   ├── include/  [Học]
    │   │   │   └── MotorController.h  [Học]
    │   │   └── MotorController.cpp  [Học]
    │   ├── power_monitor/  [Học]
    │   │   ├── BatteryEstimator.cpp  [Học]
    │   │   ├── CMakeLists.txt  [Học]
    │   │   ├── include/  [Học]
    │   │   │   ├── BatteryEstimator.h  [Học]
    │   │   │   └── PowerMonitor.h  [Học]
    │   │   └── PowerMonitor.cpp  [Học]
    │   ├── project_types/  [Hùng]
    │   │   ├── CMakeLists.txt  [Hùng]
    │   │   └── include/  [Hùng]
    │   │       ├── BatteryTelemetryJson.h  [Hùng]
    │   │       ├── GpsDiagnostics.h  [Hùng]
    │   │       └── ProjectTypes.h  [Hùng]
    │   └── telemetry_link/  [Hùng]
    │       ├── CMakeLists.txt  [Hùng]
    │       ├── include/  [Hùng]
    │       │   ├── TelemetryLink.h  [Hùng]
    │       │   └── VehicleClock.h  [Hùng]
    │       ├── Kconfig.projbuild  [Hùng]
    │       ├── TelemetryLink.cpp  [Hùng]
    │       └── VehicleClock.cpp  [Hùng]
    ├── docs/  [Cả hai]
    │   ├── battery_calibration.md  [Học]
    │   ├── eeprom_journal.md  [Hùng]
    │   ├── on_tap_bao_ve.md  [Cả hai]
    │   └── phan_cong_tung_file.md  [Cả hai]
    ├── exports/  [Hùng]
    │   ├── eeprom_20261211_170421.xlsx  [Hùng]
    │   └── eeprom_20261211_200926.xlsx  [Hùng]
    ├── main/  [Cả hai]
    │   ├── CMakeLists.txt  [Hùng]
    │   └── main.cpp  [Cả hai]
    ├── README.md  [Cả hai]
    ├── sdkconfig.defaults  [Hùng]
    ├── SPEC.md  [Cả hai]
    ├── tools/  [Cả hai]
    │   ├── battery_control.py  [Học]
    │   ├── eeprom_to_excel.py  [Hùng]
    │   ├── export_eeprom.py  [Hùng]
    │   └── generate_report_docx.py  [Cả hai]
    └── web/  [Hùng]
        ├── app.js  [Hùng]
        ├── index.html  [Hùng]
        ├── README.md  [Hùng]
        └── style.css  [Hùng]
```

## Phần cứng và cấu hình mạch

| File | Học chính | Mức ôn | Việc cần nắm |
| --- | --- | --- | --- |
| [readme.md](../../hardware/readme.md) | Học | Học kỹ | Kiến trúc nguồn, linh kiện, sơ đồ chân và những gì đã kiểm chứng trên sa bàn. |
| [ic_xe_dien.PrjPcb](../../hardware/ic_xe_dien/ic_xe_dien.PrjPcb) | Học | Tham khảo | File mở project Altium. Biết mở đúng schematic và PCB. |
| [ic_xe_dien.PrjPcbStructure](../../hardware/ic_xe_dien/ic_xe_dien.PrjPcbStructure) | Học | Tham khảo | Thông tin cấu trúc project Altium. |
| [ic_xe_dien.SchDoc](../../hardware/ic_xe_dien/ic_xe_dien.SchDoc) | Học | Học kỹ | Lần đường nguồn, tay ga, PWM, relay và các đầu nối. Chỉ ra phần đi dây thực tế ngoài sơ đồ nếu có. |
| [PCB2.PcbDoc](../../hardware/ic_xe_dien/PCB2.PcbDoc) | Học | Học kỹ | Giải thích bố trí các khối, đường nguồn, đầu nối và cách đối chiếu với bo thủ công. |
| [ic_xe_dien.SchDocPreview](../../hardware/ic_xe_dien/__Previews/ic_xe_dien.SchDocPreview) | Học | Tham khảo | Bản xem trước do Altium tạo. |
| [ic_xe_dien.xlsx](../../hardware/ic_xe_dien/Project%20Outputs%20for%20ic_xe_dien/ic_xe_dien.xlsx) | Học | Đọc hiểu | Danh sách linh kiện từ Altium gồm ký hiệu, footprint, số lượng. Đối chiếu với module đang lắp. |
| [pcb_manual.pdf](../../hardware/ic_xe_dien/Project%20Outputs%20for%20ic_xe_dien/pcb_manual.pdf) | Học | Tham khảo | Bản xuất PCB phục vụ thi công và minh họa. |
| [BoardConfig.h](../components/board_config/include/BoardConfig.h) | Học | Học kỹ | Học nắm sơ đồ chân, PWM, mức kích relay và cấu hình INA219/battery. Hùng nắm cấu hình I²C, GPS và servo. |
| [BoardConfig.cpp](../components/board_config/BoardConfig.cpp) | Hùng | Học kỹ | Cách khởi tạo từng bus, Mutex, handle từng thiết bị và thông tin khi giao dịch lỗi. |
| [CMakeLists.txt](../components/board_config/CMakeLists.txt) | Hùng | Tham khảo | Khai báo thành phần cấu hình và phụ thuộc GPIO/I²C/FreeRTOS. |

## Động cơ, đo nguồn và pin

| File | Học chính | Mức ôn | Việc cần nắm |
| --- | --- | --- | --- |
| [MotorController.cpp](../components/motor_controller/MotorController.cpp) | Học | Học kỹ | Đọc ADC, đổi thành phần trăm, phát duty LEDC và điều khiển relay. |
| [MotorController.h](../components/motor_controller/include/MotorController.h) | Học | Đọc hiểu | API đọc tay ga, đặt PWM, bật/ngắt nguồn và cách `main.cpp` gọi. |
| [CMakeLists.txt](../components/motor_controller/CMakeLists.txt) | Học | Tham khảo | Khai báo module điều khiển và phụ thuộc ADC/driver. |
| [PowerMonitor.cpp](../components/power_monitor/PowerMonitor.cpp) | Học | Học kỹ | Khởi tạo INA219, kiểm tra thanh ghi, đọc điện áp/dòng, xử lý dấu, lọc và báo mẫu lỗi. |
| [PowerMonitor.h](../components/power_monitor/include/PowerMonitor.h) | Học | Đọc hiểu | Kiểu `PowerReading`, trường dòng thô/dòng lọc và API lấy mẫu. |
| [BatteryEstimator.cpp](../components/power_monitor/BatteryEstimator.cpp) | Học | Học kỹ | SOC theo điện áp hoặc tích phân dòng, điều kiện mất liên tục và quy trình đo dung lượng để tính SOH. |
| [BatteryEstimator.h](../components/power_monitor/include/BatteryEstimator.h) | Học | Đọc hiểu | Cấu hình pin, trạng thái ước lượng và API hiệu chuẩn. |
| [CMakeLists.txt](../components/power_monitor/CMakeLists.txt) | Học | Tham khảo | Đăng ký driver INA219 và bộ ước lượng pin trong cùng component. |
| [battery_calibration.md](../docs/battery_calibration.md) | Học | Đọc hiểu | Quy trình hiệu chuẩn cùng điều kiện để giải thích vì sao SOH chưa có số đo. |
| [battery_control.py](../tools/battery_control.py) | Học | Đọc hiểu | Cách gửi `status`, `full`, `test_full`, `test_empty`, `cancel` và `resume` qua COM. |

## Kiến trúc, phát hiện sự cố và đèn

| File | Học chính | Mức ôn | Việc cần nắm |
| --- | --- | --- | --- |
| [main.cpp](../main/main.cpp) | Cả hai | Học kỹ | Luồng tích hợp. Học phần motor và pin, Hùng phần tác vụ, cảm biến và giám sát. Xem bảng chia theo hàm bên dưới. |
| [CMakeLists.txt](../main/CMakeLists.txt) | Hùng | Tham khảo | Khai báo `main.cpp` và các component firmware mà main gọi. |
| [CrashDetector.cpp](../components/crash_detector/CrashDetector.cpp) | Hùng | Học kỹ | Đọc MPU6050, tách tilt và roll, lọc bù và xác nhận nghiêng kéo dài. |
| [CrashDetector.h](../components/crash_detector/include/CrashDetector.h) | Hùng | Đọc hiểu | Đầu ra nghiêng và trạng thái sự cố mà vòng điều khiển sử dụng. |
| [MpuHealth.h](../components/crash_detector/include/MpuHealth.h) | Hùng | Học kỹ | Ba trạng thái sức khỏe MPU và tiêu chí phục hồi. Học nắm hậu quả đối với PWM/relay. |
| [CMakeLists.txt](../components/crash_detector/CMakeLists.txt) | Hùng | Tham khảo | Khai báo component phát hiện sự cố. |
| [HeadlightController.cpp](../components/headlight_controller/HeadlightController.cpp) | Hùng | Học kỹ | Đọc lux, quyết định theo hai ngưỡng, hiệu chỉnh độ sáng và nhấp nháy khi lỗi. |
| [HeadlightController.h](../components/headlight_controller/include/HeadlightController.h) | Hùng | Đọc hiểu | API đọc lux, đặt PWM và cập nhật đèn tự động. |
| [AdaptiveServo.cpp](../components/headlight_controller/AdaptiveServo.cpp) | Hùng | Học kỹ | Từ roll đến góc mục tiêu và độ rộng xung; giới hạn góc, tốc độ và về tâm. |
| [AdaptiveServo.h](../components/headlight_controller/include/AdaptiveServo.h) | Hùng | Đọc hiểu | Đầu vào của thuật toán, góc lệnh và trạng thái tracking. |
| [CMakeLists.txt](../components/headlight_controller/CMakeLists.txt) | Hùng | Tham khảo | Build gộp thuật toán đèn và servo. |

## GPS, nhật ký, MQTT, dashboard và công cụ xuất

| File | Học chính | Mức ôn | Việc cần nắm |
| --- | --- | --- | --- |
| [GpsTracker.cpp](../components/gps_tracker/GpsTracker.cpp) | Hùng | Học kỹ | UART2, checksum NMEA, tách GGA/RMC, tọa độ, tốc độ, vệ tinh và dữ liệu cũ. |
| [GpsTracker.h](../components/gps_tracker/include/GpsTracker.h) | Hùng | Đọc hiểu | API lấy vị trí và trạng thái để cung cấp cho Monitor, nhật ký và MQTT. |
| [GpsUtc.h](../components/gps_tracker/include/GpsUtc.h) | Hùng | Đọc hiểu | Chuyển ngày/giờ từ bản tin GPS sang thời gian UTC. |
| [CMakeLists.txt](../components/gps_tracker/CMakeLists.txt) | Hùng | Tham khảo | Đăng ký module GPS và liên kết driver/cấu hình/kiểu dữ liệu. |
| [DataLogger.cpp](../components/data_logger/DataLogger.cpp) | Hùng | Học kỹ | Đọc/ghi EEPROM qua I²C, chia đoạn theo trang và chờ chip sẵn sàng. |
| [DataLogger.h](../components/data_logger/include/DataLogger.h) | Hùng | Đọc hiểu | Giao diện truy cập EEPROM mà FlightRecorder sử dụng. |
| [FlightRecorder.cpp](../components/data_logger/FlightRecorder.cpp) | Hùng | Học kỹ | Mã hóa bản ghi, CRC32, đọc lại, vòng ghi mẫu, sự kiện, phiên khởi động và bảo toàn lịch sử trước sự cố. |
| [FlightRecorder.h](../components/data_logger/include/FlightRecorder.h) | Hùng | Học kỹ | Các loại bản ghi, cờ hợp lệ và cách chia slot AT24C512N. |
| [CMakeLists.txt](../components/data_logger/CMakeLists.txt) | Hùng | Tham khảo | Build lớp truy cập chip và lớp quản lý nhật ký. |
| [ProjectTypes.h](../components/project_types/include/ProjectTypes.h) | Hùng | Đọc hiểu | Các kiểu dữ liệu dùng chung cho GPS, cảm biến, sự kiện, đèn và pin. Học nắm trường liên quan số đo pin. |
| [GpsDiagnostics.h](../components/project_types/include/GpsDiagnostics.h) | Hùng | Đọc hiểu | Các trạng thái GPS, bộ đếm và tuổi dữ liệu chẩn đoán. |
| [BatteryTelemetryJson.h](../components/project_types/include/BatteryTelemetryJson.h) | Hùng | Đọc hiểu | Chuyển SOC/SOH sang JSON, dùng `null` khi dữ liệu không hợp lệ. Học đối chiếu với Monitor. |
| [CMakeLists.txt](../components/project_types/CMakeLists.txt) | Hùng | Tham khảo | Đăng ký thư mục header dùng chung. |
| [TelemetryLink.cpp](../components/telemetry_link/TelemetryLink.cpp) | Hùng | Học kỹ | Vào Wi‑Fi, kết nối MQTT, gửi JSON trên từng topic và phân biệt dữ liệu thường với cảnh báo. |
| [TelemetryLink.h](../components/telemetry_link/include/TelemetryLink.h) | Hùng | Đọc hiểu | API khởi tạo và gửi trạng thái motor, dữ liệu hệ thống, sự kiện. |
| [VehicleClock.cpp](../components/telemetry_link/VehicleClock.cpp) | Hùng | Đọc hiểu | Lấy giờ qua SNTP/GPS và cung cấp giờ thực cho nhật ký. |
| [VehicleClock.h](../components/telemetry_link/include/VehicleClock.h) | Hùng | Tham khảo | Giao diện đồng hồ dùng trong firmware. |
| [Kconfig.projbuild](../components/telemetry_link/Kconfig.projbuild) | Hùng | Đọc hiểu | Các mục Wi‑Fi và MQTT URI trong menuconfig và lý do cần nạp lại sau khi đổi cấu hình. |
| [CMakeLists.txt](../components/telemetry_link/CMakeLists.txt) | Hùng | Tham khảo | Phụ thuộc Wi‑Fi, MQTT, NVS và mã đồng hồ. |
| [index.html](../web/index.html) | Hùng | Đọc hiểu | Bố cục dashboard, vùng dữ liệu, bản đồ và cảnh báo. |
| [app.js](../web/app.js) | Hùng | Học kỹ | Đăng ký topic, kiểm tra payload, cập nhật các ô và bản đồ, đánh dấu dữ liệu cũ. |
| [style.css](../web/style.css) | Hùng | Tham khảo | Bố cục hiển thị và cách thể hiện trạng thái trên dashboard. |
| [README.md](../web/README.md) | Hùng | Đọc hiểu | Cách chạy dashboard, trình diễn MQTT và kiểm tra mất/kết nối lại. |
| [eeprom_journal.md](../docs/eeprom_journal.md) | Hùng | Học kỹ | Dung lượng và cách chia vùng, điều kiện ngừng ghi mẫu, cách xuất đọc. |
| [export_eeprom.py](../tools/export_eeprom.py) | Hùng | Học kỹ | Đọc log CSV thô, lọc dữ liệu, sắp xếp bản ghi và tạo 5 dòng phiên khởi động. |
| [eeprom_to_excel.py](../tools/eeprom_to_excel.py) | Hùng | Đọc hiểu | Lấy dump qua COM hoặc từ file log, chuyển sang bảng Excel. |

## Cấu hình chung, báo cáo và bằng chứng

| File | Học chính | Mức ôn | Việc cần nắm |
| --- | --- | --- | --- |
| [README.md](../../README.md) | Cả hai | Đọc hiểu | Mục tiêu nguyên mẫu, cấu hình chung và đường dẫn đến tài liệu chính. |
| [settings.json](../../.vscode/settings.json) | Hùng | Tham khảo | Chọn cấu hình workspace và thư mục nguồn cho công cụ phát triển. |
| [README.md](../README.md) | Cả hai | Đọc hiểu | Học đọc pin map, motor, nguồn. Hùng đọc tác vụ, build, MQTT, GPS và nhật ký. |
| [SPEC.md](../SPEC.md) | Cả hai | Học kỹ | Hành vi đã triển khai, ngưỡng, chu kỳ và danh sách kiểm thử. |
| [CMakeLists.txt](../CMakeLists.txt) | Hùng | Tham khảo | Điểm vào của hệ thống build ESP-IDF và tên ứng dụng. |
| [sdkconfig.defaults](../sdkconfig.defaults) | Hùng | Tham khảo | Cấu hình mặc định gồm target ESP32, flash và số máy chủ SNTP. |
| [.clangd](../.clangd) | Hùng | Tham khảo | Cấu hình phân tích mã cho editor. |
| [.gitignore](../.gitignore) | Hùng | Tham khảo | Danh mục artifact build, cấu hình và log cục bộ bị bỏ qua. |
| [launch.json](../.vscode/launch.json) | Hùng | Tham khảo | Cấu hình gắn debugger. |
| [generate_report_docx.py](../tools/generate_report_docx.py) | Cả hai | Tham khảo | Công cụ tạo bản thảo Word. Đầu vào `docs/report_80_100.md` chưa có trong workspace hiện tại. Dùng bản Word trong report để ôn. |
| [on_tap_bao_ve.md](../docs/on_tap_bao_ve.md) | Cả hai | Đọc hiểu | Lộ trình học, câu hỏi và kịch bản demo chung. |
| [phan_cong_tung_file.md](../docs/phan_cong_tung_file.md) | Cả hai | Đọc hiểu | Bảng phân công đọc từng file. |
| [DATN_D22_NguyenDinhHung_TranAnhHoc.docx](../../report/DATN_D22_NguyenDinhHung_TranAnhHoc.docx) | Cả hai | Học kỹ | Bảng phân công gốc và các chương. Mỗi người đánh dấu hình, bảng và kết quả mà mình có thể giải thích. |
| [DATN_D22_NguyenDinhHung_TranAnhHoc.pdf](../../report/DATN_D22_NguyenDinhHung_TranAnhHoc.pdf) | Cả hai | Đọc hiểu | Bản PDF đối chiếu bố cục, hình và số trang trước buổi bảo vệ. |
| [check_turnitin_DATN_D22_NguyenDinhHung_TranAnhHoc .pdf](../../report/check_turnitin_DATN_D22_NguyenDinhHung_TranAnhHoc%20.pdf) | Cả hai | Tham khảo | Tài liệu kiểm tra tương đồng trong hồ sơ nộp. |
| [readme.md](../../report/readme.md) | Cả hai | Tham khảo | File trống trong workspace hiện tại. |
| [log_monitor_locked.PNG](../../report/log_monitor_locked.PNG) | Học | Đọc hiểu | Bằng chứng để giải thích LOCKED, ga và lệnh motor. Hùng đọc thêm trạng thái cảm biến. |
| [log_monitor_ready.PNG](../../report/log_monitor_ready.PNG) | Học | Đọc hiểu | Bằng chứng để giải thích READY và điều kiện chờ ga. |
| [log_monitor_running.PNG](../../report/log_monitor_running.PNG) | Học | Đọc hiểu | Bằng chứng để giải thích RUNNING, tay ga, PWM và relay. |
| [video_locked.mp4](../../report/video_locked.mp4) | Học | Tham khảo | Tư liệu dự phòng cho đoạn demo khóa khởi động. |
| [video_running.mp4](../../report/video_running.mp4) | Học | Tham khảo | Tư liệu dự phòng cho đoạn demo vận hành. |
| [web_dashboard_locked.png](../../report/web_dashboard_locked.png) | Hùng | Đọc hiểu | Ảnh minh họa dashboard ở LOCKED, đối chiếu với log của Học. |
| [web_dashboard_ready.png](../../report/web_dashboard_ready.png) | Hùng | Đọc hiểu | Ảnh minh họa dashboard ở READY, đối chiếu với log của Học. |
| [web_dashboard_running.png](../../report/web_dashboard_running.png) | Hùng | Đọc hiểu | Ảnh minh họa dashboard ở RUNNING, đối chiếu với log của Học. |
| [eeprom_20261211_170421.xlsx](../exports/eeprom_20261211_170421.xlsx) | Hùng | Đọc hiểu | Bản xuất để luyện đọc trạng thái, thời gian và GPS. Học giải thích cột nguồn, ga và PWM. |
| [eeprom_20261211_200926.xlsx](../exports/eeprom_20261211_200926.xlsx) | Hùng | Đọc hiểu | Bản xuất thứ hai để luyện giải thích phiên thiếu giờ và mã reset. Học đối chiếu các mục liên quan nguồn. |

## Chia phần học trong main.cpp

| Đoạn code | Học chính | Điểm bàn giao |
| --- | --- | --- |
| [`app_main` và khởi tạo tác vụ](../main/main.cpp#L1005) | Hùng | NVS, khởi động điều khiển, thứ tự khởi tạo các khối và kiến trúc FreeRTOS. |
| [`controlTask` và `rampDuty`](../main/main.cpp#L679) | Học | Đọc ga, lọc, trạng thái khởi động, PWM/relay và phản ứng khi nhận điều kiện khóa. |
| [Nhánh giám sát MPU trong `controlTask`](../main/main.cpp#L837) | Hùng | Tiêu chí xác nhận MPU lỗi/ngã và tín hiệu khiến Học phải dừng motor. |
| [`headlightTask`](../main/main.cpp#L205) và [cập nhật servo](../main/main.cpp#L947) | Hùng | Đọc ánh sáng, cập nhật bù góc và trạng thái đèn. Học nắm phần mạch chấp hành. |
| [`storageTask`](../main/main.cpp#L305) | Cả hai | Học giải thích INA219, SOC/SOH và NVS. Hùng giải thích ghi mẫu, FIFO sự kiện, đóng băng và dump. |
| [`journalConsoleTask`](../main/main.cpp#L278) | Cả hai | Học nắm nhóm lệnh `battery`, Hùng nắm `eeprom dump` và `eeprom arm`. |
| [`telemetryTask`](../main/main.cpp#L468) và [`networkTask`](../main/main.cpp#L151) | Hùng | Ghép mẫu, kiểm tra độ mới, dựng Monitor và chuyển bản tin ra broker mà vòng điều khiển không phải chờ. |

Mỗi người chuẩn bị **hai luồng để trình bày**. Học đi từ tay ga đến motor, rồi từ INA219 đến SOC. Hùng đi từ MPU đến lệnh dừng, rồi từ một bản ghi đến cả dashboard và Excel. Với từng luồng, mở file chính trước, chỉ ra file giao tiếp ở đầu và cuối, rồi chọn một log hoặc số liệu thực nghiệm làm bằng chứng.

Bản Word hiện dẫn `eeprom_20261211_124325.xlsx` nhưng chưa có file đó trong `software/exports`. Hai bạn nên dùng đúng file được trích khi tập giải thích bảng số liệu, hoặc đối chiếu lại theo bản xuất thay thế. Trước khi tập phần mạch đèn, thống nhất theo [tài liệu phần cứng](../../hardware/readme.md), vì Word vẫn có đoạn ghi LED 3 W qua tầng công suất.
