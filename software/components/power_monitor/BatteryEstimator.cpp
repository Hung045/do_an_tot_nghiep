#include "BatteryEstimator.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace {
// Kiểm tra giá trị hữu hạn và lớn hơn 0, dùng để xác thực cấu hình và điện áp.
bool positiveFinite(float value) {
    return std::isfinite(value) && value > 0.0F;
}

// Giới hạn một tỉ lệ phần trăm trong khoảng 0–100.
double clampPercent(double value) {
    return std::clamp(value, 0.0, 100.0);
}

// Tính dòng xả trung bình giữa hai mẫu theo nội suy tuyến tính; tách tại điểm
// bằng 0 để không tính phần dòng sạc vào dung lượng đã xả.
double positiveMean(double first, double last) {
    if (first <= 0.0 && last <= 0.0) return 0.0;
    if (first >= 0.0 && last >= 0.0) return (first + last) * 0.5;
    if (first > 0.0) return 0.5 * first * (first / (first - last));
    return 0.5 * last * (last / (last - first));
}
}  // namespace

// Chuẩn bị cấu hình và xác định có thể tính SOC/SOH theo dữ liệu hiện có hay không.
BatteryEstimator::BatteryEstimator(BatteryConfig config) : config_(config) {
    voltageConfigValid_ = positiveFinite(config_.emptyVolts) &&
                          positiveFinite(config_.fullVolts) &&
                          config_.fullVolts > config_.emptyVolts;
    counterEligible_ = config_.measuresWholePack && config_.maxGapMs > 0 &&
                       std::isfinite(config_.currentOffsetMa) &&
                       (config_.dischargeSign == 1 || config_.dischargeSign == -1);

    const bool designValid = positiveFinite(config_.designCapacityMah);
    const bool measuredValid = positiveFinite(config_.measuredCapacityMah);
    capacityMah_ = measuredValid ? config_.measuredCapacityMah
                                : (designValid ? config_.designCapacityMah : 0.0);
    coulombEligible_ = counterEligible_ && designValid && capacityMah_ > 0.0 &&
                       std::isfinite(config_.initialSocPercent) &&
                       config_.initialSocPercent >= 0.0F &&
                       config_.initialSocPercent <= 100.0F;
    if (coulombEligible_) socPercent_ = config_.initialSocPercent;

    // This is a supplied capacity measurement, never learned from voltage or
    // motor-only current. Unknown capacity must stay unknown, not become 100%.
    if (designValid && measuredValid) {
        sohPercent_ = static_cast<float>(clampPercent(
            100.0 * config_.measuredCapacityMah / config_.designCapacityMah));
    }
}

// Xử lý mẫu mới, cập nhật dung lượng đã xả và chọn cách ước lượng SOC phù hợp.
BatteryEstimate BatteryEstimator::update(float voltage, float rawCurrentMa,
                                         bool sampleValid, uint32_t nowMs) {
    BatteryEstimate result;
    result.sohPercent = sohPercent_;
    result.sohValid = sohPercent_ >= 0.0F;
    result.dischargedMah = static_cast<float>(std::min(
        dischargedMah_, static_cast<double>(std::numeric_limits<float>::max())));

    if (!sampleValid || !positiveFinite(voltage) || !std::isfinite(rawCurrentMa) ||
        (voltageConfigValid_ && (voltage < config_.emptyVolts * 0.5F || voltage > config_.fullVolts * 1.1F))) {
        if (testing_) {
            testing_ = false;
            testFailed_ = true;
        }
        voltageFilterReady_ = false;
        continuityLost_ = true;
        hasPrevious_ = false;
        return result;
    }

    if (!voltageFilterReady_ || config_.voltageFilterMs == 0) {
        filteredVoltage_ = voltage;
    } else {
        const double elapsed = static_cast<uint32_t>(nowMs - voltageAt_);
        const double alpha = elapsed / (config_.voltageFilterMs + elapsed);
        filteredVoltage_ += static_cast<float>(alpha * (voltage - filteredVoltage_));
    }
    voltageAt_ = nowMs;
    voltageFilterReady_ = true;

    if (counterEligible_ && !continuityLost_) {
        const double currentMa = (static_cast<double>(rawCurrentMa) -
                                  config_.currentOffsetMa) * config_.dischargeSign;
        // A discharge capacity test cannot include charging or missing samples.
        if (testing_ && currentMa < -20.0) {
            testing_ = false;
            testFailed_ = true;
        }
        if (hasPrevious_) {
            // Unsigned subtraction intentionally handles the uint32_t wrap.
            const uint32_t elapsedMs = nowMs - previousMs_;
            if (elapsedMs > config_.maxGapMs) {
                if (testing_) {
                    testing_ = false;
                    testFailed_ = true;
                }
                continuityLost_ = true;
                hasPrevious_ = false;
            } else {
                if (testing_ && testDurationMs_ <= UINT32_MAX - elapsedMs) {
                    testDurationMs_ += elapsedMs;
                }
                const double hours = static_cast<double>(elapsedMs) / 3600000.0;
                dischargedMah_ += positiveMean(previousCurrentMa_, currentMa) * hours;
                if (coulombEligible_) {
                    const double netMah = (previousCurrentMa_ + currentMa) * 0.5 * hours;
                    socPercent_ = clampPercent(socPercent_ - 100.0 * netMah / capacityMah_);
                }
            }
        }
        if (!continuityLost_) {
            previousMs_ = nowMs;
            previousCurrentMa_ = currentMa;
            hasPrevious_ = true;
            result.countingValid = true;
            result.dischargedMah = static_cast<float>(std::min(
                dischargedMah_, static_cast<double>(std::numeric_limits<float>::max())));
        }
    }

    if (coulombEligible_ && !continuityLost_) {
        result.socPercent = static_cast<float>(socPercent_);
        result.socValid = true;
        result.method = BatterySocMethod::CoulombCount;
    } else if (voltageConfigValid_) {
        result.socPercent = static_cast<float>(clampPercent(
            100.0 * (static_cast<double>(filteredVoltage_) - config_.emptyVolts) /
            (static_cast<double>(config_.fullVolts) - config_.emptyVolts)));
        result.socValid = true;
        result.method = BatterySocMethod::VoltageEstimate;
    }
    return result;
}

// Đặt lại mốc SOC và phép đếm dòng nếu giá trị và cấu hình hợp lệ.
bool BatteryEstimator::setSoc(float percent) {
    if (!counterEligible_ || !positiveFinite(config_.designCapacityMah) || capacityMah_ <= 0 ||
        !std::isfinite(percent) || percent < 0 || percent > 100 || testing_) return false;
    socPercent_ = percent;
    coulombEligible_ = true;
    continuityLost_ = false;
    hasPrevious_ = false;
    testFailed_ = false;
    return true;
}

// Cập nhật dung lượng đo thực tế và tính SOH theo dung lượng thiết kế.
bool BatteryEstimator::setMeasuredCapacity(float mah) {
    if (testing_ || !positiveFinite(mah) || !positiveFinite(config_.designCapacityMah)) return false;
    config_.measuredCapacityMah = mah;
    capacityMah_ = mah;
    sohPercent_ = static_cast<float>(clampPercent(100.0 * mah / config_.designCapacityMah));
    return true;
}

// Bắt đầu phép thử dung lượng với mốc pin đã sạc đầy.
bool BatteryEstimator::beginCapacityTest() {
    if (!setSoc(100)) return false;
    testing_ = true;
    testFailed_ = false;
    testDurationMs_ = 0;
    dischargedMah_ = 0;
    return true;
}

// Kết thúc phép thử hợp lệ và lưu dung lượng xả đo được.
bool BatteryEstimator::finishCapacityTest() {
    if (!testing_ || testFailed_ || testDurationMs_ < 60000 || dischargedMah_ <= 0) return false;
    testing_ = false;
    if (!setMeasuredCapacity(static_cast<float>(dischargedMah_))) return false;
    return setSoc(0);
}

// Dừng phép thử dung lượng và xóa trạng thái lỗi của phép thử.
void BatteryEstimator::cancelCapacityTest() {
    testing_ = false;
    testFailed_ = false;
}
