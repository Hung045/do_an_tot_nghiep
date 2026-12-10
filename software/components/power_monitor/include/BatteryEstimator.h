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
    explicit BatteryEstimator(BatteryConfig config);

    // Call on every scheduled observation, including failed reads. Positive
    // corrected current means discharge. A lost observation ends continuous
    // counting until setSoc confirms a new reference; later samples use voltage.
    BatteryEstimate update(float voltage, float rawCurrentMa, bool sampleValid,
                           uint32_t nowMs);
    bool setSoc(float percent);
    bool setMeasuredCapacity(float mah);
    bool beginCapacityTest(); // Operator confirms a fully charged pack.
    bool finishCapacityTest(); // Operator confirms the usable empty endpoint.
    void cancelCapacityTest();
    bool capacityTestActive() const { return testing_; }
    bool capacityTestFailed() const { return testFailed_; }
    float testDischargedMah() const { return static_cast<float>(dischargedMah_); }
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
