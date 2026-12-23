#pragma once

#include <cstdint>

// Voltage-only SOC is a rough loaded-voltage estimate, not an OCV fuel gauge.
// Capacity and current direction must describe the whole pack, not one load.
struct BatteryConfig {
    float emptyVolts = 9.6F;
    float fullVolts = 12.6F;
    float designCapacityMah = 0.0F;
    float measuredCapacityMah = 0.0F;
    float initialSocPercent = -1.0F;
    float currentOffsetMa = 0.0F;
    int dischargeSign = 1;
    bool measuresWholePack = false;
    uint32_t maxGapMs = 2500;
    uint32_t voltageFilterMs = 0; // Optional smoothing, not an OCV correction.
};

enum class BatterySocMethod { Unavailable, VoltageEstimate, CoulombCount };

struct BatteryEstimate {
    float socPercent = -1.0F;
    float sohPercent = -1.0F;
    float dischargedMah = 0.0F;
    BatterySocMethod method = BatterySocMethod::Unavailable;
    bool socValid = false;
    bool sohValid = false;
    bool countingValid = false;
};

class BatteryEstimator {
public:
    // Kiểm tra cấu hình, chọn dung lượng dùng để tính và khởi tạo SOC/SOH nếu đủ dữ liệu.
    explicit BatteryEstimator(BatteryConfig config);

    // Cập nhật ước lượng pin theo điện áp, dòng thô và thời điểm đo (ms).
    // Cần gọi cả khi đọc lỗi; dòng sau hiệu chỉnh dương biểu thị pin đang xả.
    // Khi mất mẫu, phép đếm dòng bị ngắt đến khi setSoc đặt lại mốc; các mẫu
    // hợp lệ sau đó có thể ước lượng SOC từ điện áp nếu cấu hình phù hợp.
    BatteryEstimate update(float voltage, float rawCurrentMa, bool sampleValid,
                           uint32_t nowMs);
    // Đặt mốc SOC 0–100% và khôi phục phép đếm nếu cấu hình hợp lệ, không đang thử pin.
    bool setSoc(float percent);
    // Lưu dung lượng đo được (mAh), cập nhật SOH so với dung lượng thiết kế.
    bool setMeasuredCapacity(float mah);
    // Bắt đầu đo dung lượng sau khi người vận hành xác nhận pin đã sạc đầy.
    bool beginCapacityTest();
    // Kết thúc đo sau khi xác nhận pin hết mức sử dụng; cần ít nhất 60 giây dữ liệu hợp lệ.
    bool finishCapacityTest();
    // Hủy phép thử và xóa trạng thái báo lỗi của phép thử.
    void cancelCapacityTest();
    // Cho biết phép thử dung lượng có đang chạy hay không.
    bool capacityTestActive() const { return testing_; }
    // Cho biết phép thử có bị hủy do mẫu lỗi, mất liên tục hoặc dòng sạc vượt 20 mA.
    bool capacityTestFailed() const { return testFailed_; }
    // Trả về dung lượng đã xả tích lũy (mAh), kể từ lần bắt đầu thử gần nhất nếu có.
    float testDischargedMah() const { return static_cast<float>(dischargedMah_); }
    // Trả về dung lượng đo được đang lưu trong cấu hình (mAh).
    float measuredCapacityMah() const { return config_.measuredCapacityMah; }

private:
    BatteryConfig config_;
    bool voltageConfigValid_ = false;
    bool counterEligible_ = false;
    bool coulombEligible_ = false;
    bool continuityLost_ = false;
    bool hasPrevious_ = false;
    uint32_t previousMs_ = 0;
    double previousCurrentMa_ = 0.0;
    double capacityMah_ = 0.0;
    double socPercent_ = 0.0;
    double dischargedMah_ = 0.0;
    float sohPercent_ = -1.0F;
    bool testing_ = false, testFailed_ = false;
    uint32_t testDurationMs_ = 0;
    bool voltageFilterReady_ = false;
    float filteredVoltage_ = 0;
    uint32_t voltageAt_ = 0;
};
