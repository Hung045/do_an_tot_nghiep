#include "BatteryEstimator.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace {
bool positiveFinite(float value) {
    return std::isfinite(value) && value > 0.0F;
}

double clampPercent(double value) {
    return std::clamp(value, 0.0, 100.0);
}

// Mean positive current under the linear segment between two samples. Splitting
// at zero avoids counting charging as discharge when current changes sign.
double positiveMean(double first, double last) {
    if (first <= 0.0 && last <= 0.0) return 0.0;
    if (first >= 0.0 && last >= 0.0) return (first + last) * 0.5;
    if (first > 0.0) return 0.5 * first * (first / (first - last));
    return 0.5 * last * (last / (last - first));
}
}  // namespace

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

BatteryEstimate BatteryEstimator::update(float voltage, float rawCurrentMa,
                                         bool sampleValid, uint32_t nowMs) {
    BatteryEstimate result;
    result.sohPercent = sohPercent_;
    result.sohValid = sohPercent_ >= 0.0F;
    result.dischargedMah = static_cast<float>(std::min(
        dischargedMah_, static_cast<double>(std::numeric_limits<float>::max())));

    if (!sampleValid || !positiveFinite(voltage) || !std::isfinite(rawCurrentMa)) {
        continuityLost_ = true;
        hasPrevious_ = false;
        return result;
    }

    if (counterEligible_ && !continuityLost_) {
        const double currentMa = (static_cast<double>(rawCurrentMa) -
                                  config_.currentOffsetMa) * config_.dischargeSign;
        if (hasPrevious_) {
            // Unsigned subtraction intentionally handles the uint32_t wrap.
            const uint32_t elapsedMs = nowMs - previousMs_;
            if (elapsedMs > config_.maxGapMs) {
                continuityLost_ = true;
                hasPrevious_ = false;
            } else {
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
            100.0 * (static_cast<double>(voltage) - config_.emptyVolts) /
            (static_cast<double>(config_.fullVolts) - config_.emptyVolts)));
        result.socValid = true;
        result.method = BatterySocMethod::VoltageEstimate;
    }
    return result;
}
