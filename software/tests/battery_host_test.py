"""Run real battery estimation logic: python tests/battery_host_test.py [g++]."""
import os
from pathlib import Path
import shutil
import subprocess
import sys

from host_test_temp import test_directory

ROOT = Path(__file__).resolve().parents[1]
HARNESS = r'''
#include "BatteryEstimator.h"
#include <cassert>
#include <cmath>
#include <cstdio>
#include <initializer_list>
#include <limits>

void near(float actual, float expected, float tolerance = 0.002F) {
    assert(std::isfinite(actual));
    assert(std::abs(actual - expected) < tolerance);
}

BatteryConfig countedConfig() {
    BatteryConfig config;
    config.designCapacityMah = 2000;
    config.measuredCapacityMah = 1000;
    config.measuresWholePack = true;
    config.initialSocPercent = 80;
    return config;
}

void unavailable(const BatteryEstimate &reading) {
    assert(!reading.socValid);
    assert(reading.socPercent == -1);
    assert(reading.method == BatterySocMethod::Unavailable);
    assert(!reading.countingValid);
}

void voltageOnly() {
    BatteryEstimator defaultMeter(BatteryConfig{});
    auto reading = defaultMeter.update(11.1F, 80, true, 0);
    assert(reading.method == BatterySocMethod::VoltageEstimate);
    assert(reading.socValid && !reading.sohValid && !reading.countingValid);
    near(reading.socPercent, 50);
    near(reading.dischargedMah, 0);
    assert(reading.sohPercent == -1);
    near(defaultMeter.update(9, 500, true, 1000).socPercent, 0);
    near(defaultMeter.update(13, 500, true, 2000).socPercent, 100);

    // Motor-only current must never be used to count the whole battery, even
    // when a nominal capacity and explicit initial SOC were supplied.
    auto config = countedConfig();
    config.measuresWholePack = false;
    BatteryEstimator motorOnly(config);
    motorOnly.update(11.1F, 1000, true, 0);
    reading = motorOnly.update(11.1F, 1000, true, 2000);
    assert(reading.method == BatterySocMethod::VoltageEstimate);
    assert(!reading.countingValid);
    near(reading.socPercent, 50);
    near(reading.dischargedMah, 0);

    // An unspecified initial SOC must not silently start a full battery.
    config = countedConfig();
    config.initialSocPercent = -1;
    BatteryEstimator unknownInitial(config);
    reading = unknownInitial.update(11.1F, 1000, true, 0);
    assert(reading.method == BatterySocMethod::VoltageEstimate);
    near(reading.socPercent, 50);
    reading = unknownInitial.update(11.1F, 1000, true, 1000);
    assert(reading.countingValid); // Observed discharge can be counted separately.
    near(reading.dischargedMah, 1000.0F / 3600);
}

void analyticalIntegration() {
    BatteryEstimator meter(countedConfig());
    auto reading = meter.update(12.6F, 1000, true, 0);
    near(reading.socPercent, 80); // Initial time zero is a legitimate timestamp.
    near(reading.sohPercent, 50);
    assert(reading.countingValid && reading.sohValid);
    // One measured 1000 mAh pack, 1 A for 30 minutes: SOC 80 -> 30%.
    for (uint32_t second = 1; second <= 1800; ++second) {
        reading = meter.update(12.6F, 1000, true, second * 1000);
    }
    assert(reading.method == BatterySocMethod::CoulombCount);
    near(reading.socPercent, 30);
    near(reading.dischargedMah, 500);

    // Fall back to the supplied design capacity if no measured capacity exists.
    auto config = countedConfig();
    config.measuredCapacityMah = 0;
    BatteryEstimator nominal(config);
    nominal.update(11.1F, 3600, true, 0);
    reading = nominal.update(11.1F, 3600, true, 1000);
    near(reading.socPercent, 79.95F);
    near(reading.dischargedMah, 1);
    assert(!reading.sohValid);

    // Trapezoid, not latest-sample rectangle: (0 + 3600)/2 for 2 s = 1 mAh.
    BatteryEstimator ramp(countedConfig());
    ramp.update(11.1F, 0, true, 0);
    reading = ramp.update(11.1F, 3600, true, 2000);
    near(reading.socPercent, 79.9F);
    near(reading.dischargedMah, 1);

    // A zero crossing has zero net charge, but a positive triangular discharge.
    BatteryEstimator crossing(countedConfig());
    crossing.update(11.1F, 3600, true, 0);
    reading = crossing.update(11.1F, -3600, true, 2000);
    near(reading.socPercent, 80);
    near(reading.dischargedMah, 0.5F);
    BatteryEstimator otherCrossing(countedConfig());
    otherCrossing.update(11.1F, -3600, true, 0);
    reading = otherCrossing.update(11.1F, 3600, true, 2000);
    near(reading.dischargedMah, 0.5F);

    // Offset is removed before applying the configured wiring direction.
    config = countedConfig();
    config.currentOffsetMa = 25;
    config.dischargeSign = -1;
    BatteryEstimator reversed(config);
    reversed.update(11.1F, -3575, true, 0);
    reading = reversed.update(11.1F, -3575, true, 1000);
    near(reading.dischargedMah, 1);
    near(reading.socPercent, 79.9F);
    BatteryEstimator charging(config);
    charging.update(11.1F, 3625, true, 0);
    reading = charging.update(11.1F, 3625, true, 1000);
    near(reading.socPercent, 80.1F);
    near(reading.dischargedMah, 0);

    config = countedConfig();
    config.maxGapMs = 3600000;
    BatteryEstimator empty(config);
    empty.update(11.1F, 2000, true, 0);
    near(empty.update(11.1F, 2000, true, 3600000).socPercent, 0);
    BatteryEstimator full(config);
    full.update(11.1F, -2000, true, 0);
    near(full.update(11.1F, -2000, true, 3600000).socPercent, 100);
}

void continuity() {
    BatteryEstimator meter(countedConfig());
    meter.update(11.1F, 3600, true, 0);
    auto reading = meter.update(11.1F, 3600, true, 1000);
    near(reading.dischargedMah, 1);
    unavailable(meter.update(11.1F, 3600, false, 2000));
    reading = meter.update(11.1F, 3600, true, 3000);
    assert(reading.method == BatterySocMethod::VoltageEstimate);
    near(reading.socPercent, 50);
    near(reading.dischargedMah, 1);
    assert(!reading.countingValid);
    reading = meter.update(11.1F, 3600, true, 4000);
    near(reading.socPercent, 50); // Never restore initial 80% after lost charge.
    near(reading.dischargedMah, 1); // Counter freezes as incomplete.

    BatteryEstimator missedFirst(countedConfig());
    unavailable(missedFirst.update(11.1F, 3600, false, 0));
    reading = missedFirst.update(11.1F, 3600, true, 1000);
    assert(reading.method == BatterySocMethod::VoltageEstimate);
    assert(!reading.countingValid);

    BatteryEstimator gap(countedConfig());
    gap.update(11.1F, 3600, true, 0);
    reading = gap.update(11.1F, 3600, true, 2500);
    near(reading.dischargedMah, 2.5F); // Boundary itself is allowed.
    reading = gap.update(11.1F, 3600, true, 5001);
    assert(reading.method == BatterySocMethod::VoltageEstimate);
    assert(!reading.countingValid);
    near(reading.dischargedMah, 2.5F);

    BatteryEstimator wrap(countedConfig());
    wrap.update(11.1F, 3600, true, 0xFFFFFF00U);
    reading = wrap.update(11.1F, 3600, true, 0x000002E8U); // +1000 ms.
    assert(reading.method == BatterySocMethod::CoulombCount);
    near(reading.dischargedMah, 1);
    reading = wrap.update(11.1F, 3600, true, 0x000002E8U);
    near(reading.dischargedMah, 1); // A repeated timestamp adds no charge.
}

void invalidInputs() {
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float inf = std::numeric_limits<float>::infinity();
    for (float voltage : {0.0F, -1.0F, nan, inf}) {
        BatteryEstimator meter(countedConfig());
        unavailable(meter.update(voltage, 0, true, 0));
        auto reading = meter.update(11.1F, 0, true, 1000);
        assert(reading.method == BatterySocMethod::VoltageEstimate);
        assert(!reading.countingValid);
    }
    for (float current : {nan, inf, -inf}) {
        BatteryEstimator meter(countedConfig());
        unavailable(meter.update(11.1F, current, true, 0));
    }
    for (float initial : {-1.0F, 101.0F, nan, inf}) {
        auto config = countedConfig();
        config.initialSocPercent = initial;
        BatteryEstimator meter(config);
        assert(meter.update(11.1F, 0, true, 0).method == BatterySocMethod::VoltageEstimate);
    }
    for (float design : {0.0F, -1.0F, nan, inf}) {
        auto config = countedConfig();
        config.designCapacityMah = design;
        BatteryEstimator meter(config);
        auto reading = meter.update(11.1F, 0, true, 0);
        assert(!reading.sohValid);
        assert(reading.sohPercent == -1);
        assert(reading.method == BatterySocMethod::VoltageEstimate);
    }
    for (float measured : {0.0F, -1.0F, nan, inf}) {
        auto config = countedConfig();
        config.measuredCapacityMah = measured;
        BatteryEstimator meter(config);
        auto reading = meter.update(11.1F, 0, true, 0);
        assert(!reading.sohValid && reading.sohPercent == -1);
    }
    auto config = countedConfig();
    config.measuredCapacityMah = 3000;
    BatteryEstimator aboveNominal(config);
    near(aboveNominal.update(11.1F, 0, true, 0).sohPercent, 100);

    for (int sign : {0, 2, -2}) {
        config = countedConfig();
        config.dischargeSign = sign;
        BatteryEstimator meter(config);
        auto reading = meter.update(11.1F, 0, true, 0);
        assert(!reading.countingValid);
        assert(reading.method == BatterySocMethod::VoltageEstimate);
    }
    for (float offset : {nan, inf}) {
        config = countedConfig();
        config.currentOffsetMa = offset;
        BatteryEstimator meter(config);
        auto reading = meter.update(11.1F, 0, true, 0);
        assert(!reading.countingValid);
        assert(reading.method == BatterySocMethod::VoltageEstimate);
    }
    config = countedConfig();
    config.maxGapMs = 0;
    BatteryEstimator zeroGap(config);
    assert(!zeroGap.update(11.1F, 0, true, 0).countingValid);
    for (float empty : {0.0F, -1.0F, 12.6F, 14.0F, nan, inf}) {
        config = BatteryConfig{};
        config.emptyVolts = empty;
        BatteryEstimator meter(config);
        unavailable(meter.update(11.1F, 0, true, 0));
    }
    for (float full : {0.0F, 9.0F, nan, inf}) {
        config = BatteryConfig{};
        config.fullVolts = full;
        BatteryEstimator meter(config);
        unavailable(meter.update(11.1F, 0, true, 0));
    }
}

void calibration() {
    BatteryEstimator motor(BatteryConfig{});
    assert(!motor.beginCapacityTest() && !motor.setSoc(100));
    auto config=countedConfig();
    BatteryEstimator meter(config);
    assert(meter.beginCapacityTest());
    meter.update(12,1000,true,0);
    assert(!meter.finishCapacityTest());
    for(uint32_t t=1000;t<=3600000;t+=1000) meter.update(11,1000,true,t);
    assert(meter.finishCapacityTest());
    near(meter.measuredCapacityMah(),1000);
    auto r=meter.update(10,0,true,3601000);
    near(r.sohPercent,50);near(r.socPercent,0);
    assert(meter.beginCapacityTest());
    meter.update(12,1000,true,4000000);
    meter.update(12,1000,false,4001000);
    assert(meter.capacityTestFailed() && !meter.finishCapacityTest());
    near(meter.measuredCapacityMah(),1000);
    assert(meter.setSoc(60));
    r=meter.update(12,1000,true,5000000);near(r.socPercent,60);
    assert(meter.beginCapacityTest());
    meter.update(12,-100,true,5001000);
    assert(meter.capacityTestFailed());
    meter.cancelCapacityTest();assert(!meter.capacityTestFailed());
    assert(meter.beginCapacityTest());
    meter.update(12,1000,true,6000000);meter.update(12,1000,true,6010000);
    assert(meter.capacityTestFailed());
    assert(!meter.setMeasuredCapacity(-1));
    assert(meter.setMeasuredCapacity(1500));
    near(meter.update(11,0,true,6011000).sohPercent,75);
    config=BatteryConfig{};config.voltageFilterMs=5000;
    BatteryEstimator filtered(config);
    auto a=filtered.update(12,0,true,0);
    auto b=filtered.update(10,0,true,1000);
    assert(b.socPercent<a.socPercent && b.socPercent>50);
    unavailable(filtered.update(0.13F,0,true,2000));
}

int main() {
    calibration();
    voltageOnly();
    analyticalIntegration();
    continuity();
    invalidInputs();
    puts("PASS: battery voltage estimate, whole-pack gating, signed charge integration, SOH, gaps, wrap and invalid inputs");
}
'''

compiler = sys.argv[1] if len(sys.argv) > 1 else shutil.which("g++")
if not compiler:
    raise SystemExit("Native g++ required; pass its path as the first argument.")
with test_directory("battery-test-") as temporary:
    temp = Path(temporary)
    harness = temp / "test.cpp"
    harness.write_text(HARNESS, encoding="utf-8")
    executable = temp / ("battery-test.exe" if os.name == "nt" else "battery-test")
    environment = dict(os.environ)
    environment["PATH"] = str(Path(compiler).resolve().parent) + os.pathsep + environment.get("PATH", "")
    subprocess.run([compiler, "-std=c++17", "-Wall", "-Wextra", "-Werror",
                    "-I" + str(ROOT / "components/power_monitor/include"),
                    str(ROOT / "components/power_monitor/BatteryEstimator.cpp"), str(harness),
                    "-o", str(executable)], check=True, env=environment, timeout=60)
    subprocess.run([str(executable)], check=True, env=environment, timeout=10)
