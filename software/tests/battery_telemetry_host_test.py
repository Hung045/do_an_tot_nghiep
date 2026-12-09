"""Compile the real battery JSON formatter, then validate its output with Python."""
import json
import math
import os
from pathlib import Path
import shutil
import subprocess
import sys

from host_test_temp import test_directory

ROOT = Path(__file__).resolve().parents[1]
HARNESS = r'''
#include "BatteryTelemetryJson.h"
#include <cassert>
#include <cstring>
#include <limits>

void emit(const char *name, const BatteryTelemetry &battery, bool powerValid = true) {
    char payload[256];
    const int length = formatBatteryTelemetry(payload, sizeof(payload), battery, powerValid);
    assert(length > 0 && length < static_cast<int>(sizeof(payload)));
    assert(static_cast<std::size_t>(length) == std::strlen(payload));
    std::printf("%s\t%s\n", name, payload);
}

int main() {
    BatteryTelemetry battery;
    emit("default", battery);
    battery.socPercent = 52.5F;
    emit("motor", battery);
    // Conflicting flags must not claim to measure total pack discharge.
    battery.coulombCounting = true;
    battery.countingValid = true;
    battery.dischargedMah = 123.25F;
    emit("motor_invalid_count", battery);
    battery.wholePackCurrent = true;
    battery.sohPercent = 87.0F;
    emit("pack", battery);
    emit("stale", battery, false);
    battery.countingValid = false;
    emit("gap", battery);
    battery.countingValid = true;
    battery.coulombCounting = false;
    emit("pack_voltage", battery);
    battery.coulombCounting = true;
    battery.dischargedMah = 0.0F;
    battery.socPercent = 0.0F;
    battery.sohPercent = 0.0F;
    emit("zero", battery);
    battery.socPercent = 100.0F;
    battery.sohPercent = 100.0F;
    battery.dischargedMah = std::numeric_limits<float>::max();
    emit("maximum", battery);

    const float bad[] = {-1.0F, 100.1F, std::numeric_limits<float>::quiet_NaN(),
                         std::numeric_limits<float>::infinity(),
                         -std::numeric_limits<float>::infinity()};
    for (std::size_t index = 0; index < sizeof(bad) / sizeof(bad[0]); ++index) {
        char name[32];
        battery.socPercent = bad[index];
        battery.sohPercent = bad[index];
        std::snprintf(name, sizeof(name), "bad_percent_%zu", index);
        emit(name, battery);
    }
    battery.socPercent = 50.0F;
    battery.sohPercent = 90.0F;
    const float badDischarge[] = {-1.0F, std::numeric_limits<float>::quiet_NaN(),
                                  std::numeric_limits<float>::infinity(),
                                  -std::numeric_limits<float>::infinity()};
    for (std::size_t index = 0; index < sizeof(badDischarge) / sizeof(badDischarge[0]); ++index) {
        char name[32];
        battery.dischargedMah = badDischarge[index];
        std::snprintf(name, sizeof(name), "bad_discharge_%zu", index);
        emit(name, battery);
    }

    char full[256];
    const int length = formatBatteryTelemetry(full, sizeof(full), battery, true);
    assert(length > 0 && length < 256);
    char small[8];
    std::memset(small, '?', sizeof(small));
    assert(formatBatteryTelemetry(small, sizeof(small), battery, true) == length);
    assert(length >= static_cast<int>(sizeof(small)) && small[sizeof(small) - 1] == '\0');
    assert(std::strncmp(full, small, sizeof(small) - 1) == 0);
    assert(formatBatteryTelemetry(full, static_cast<std::size_t>(length) + 1, battery, true) == length);
    assert(full[length] == '\0');
    char one = '?';
    assert(formatBatteryTelemetry(&one, 1, battery, true) == length && one == '\0');
    one = '?';
    assert(formatBatteryTelemetry(&one, 0, battery, true) == -1 && one == '?');
    assert(formatBatteryTelemetry(nullptr, 1, battery, true) == -1);
    assert(formatBatteryTelemetry(nullptr, 0, battery, true) == -1);
}
'''


def invalid_constant(value):
    raise AssertionError(f"JSON contains non-finite constant: {value}")


def check_messages(output):
    messages = {}
    for line in output.splitlines():
        name, encoded = line.split("\t", 1)
        value = json.loads(encoded, parse_constant=invalid_constant)
        assert set(value) == {"soc_pct", "soh_pct", "soc_method", "discharged_mah",
                              "counting_valid", "current_scope"}
        for key in ("soc_pct", "soh_pct"):
            assert value[key] is None or (math.isfinite(value[key]) and 0 <= value[key] <= 100)
        assert value["discharged_mah"] is None or (
            math.isfinite(value["discharged_mah"]) and value["discharged_mah"] >= 0)
        messages[name] = value

    assert len(messages) == 18
    default = messages["default"]
    assert default["soc_pct"] is None and default["soh_pct"] is None
    assert default["soc_method"] == "unavailable" and not default["counting_valid"]
    for name in ("motor", "motor_invalid_count"):
        value = messages[name]
        assert value["soc_pct"] == 52.5 and value["soh_pct"] is None
        assert value["soc_method"] == "voltage_estimate" and value["current_scope"] == "motor"
        assert not value["counting_valid"] and value["discharged_mah"] is None
    pack = messages["pack"]
    assert pack == dict(soc_pct=52.5, soh_pct=87, soc_method="coulomb_count",
                        discharged_mah=123.25, counting_valid=True, current_scope="pack")
    stale = messages["stale"]
    assert stale["soc_pct"] is None and stale["soh_pct"] == 87
    assert stale["soc_method"] == "unavailable" and stale["discharged_mah"] is None
    assert not stale["counting_valid"]
    assert messages["gap"]["soc_method"] == "voltage_estimate"
    assert messages["gap"]["discharged_mah"] is None and not messages["gap"]["counting_valid"]
    assert messages["pack_voltage"]["soc_method"] == "voltage_estimate"
    assert messages["pack_voltage"]["counting_valid"]
    assert messages["zero"]["soc_pct"] == messages["zero"]["soh_pct"] == 0
    assert messages["zero"]["discharged_mah"] == 0 and messages["zero"]["counting_valid"]
    assert messages["maximum"]["soc_pct"] == messages["maximum"]["soh_pct"] == 100
    assert messages["maximum"]["discharged_mah"] > 1e38
    for index in range(5):
        value = messages[f"bad_percent_{index}"]
        assert value["soc_pct"] is None and value["soh_pct"] is None
        assert value["soc_method"] == "unavailable" and not value["counting_valid"]
        assert value["discharged_mah"] is None
    for index in range(4):
        value = messages[f"bad_discharge_{index}"]
        assert value["soc_pct"] == 50 and value["soh_pct"] == 90
        assert value["soc_method"] == "voltage_estimate" and not value["counting_valid"]
        assert value["discharged_mah"] is None


compiler = sys.argv[1] if len(sys.argv) > 1 else shutil.which("g++")
if not compiler:
    raise SystemExit("Native g++ required; pass its path as the first argument.")
environment = dict(os.environ)
environment["PATH"] = str(Path(compiler).resolve().parent) + os.pathsep + environment.get("PATH", "")
with test_directory("battery-json-test-") as temporary:
    temporary = Path(temporary)
    source = temporary / "test.cpp"
    source.write_text(HARNESS, encoding="utf-8")
    executable = temporary / ("test.exe" if os.name == "nt" else "test")
    subprocess.run([compiler, "-std=c++17", "-Wall", "-Wextra", "-Werror",
                    "-I" + str(ROOT / "components/project_types/include"),
                    str(source), "-o", str(executable)], check=True, env=environment, timeout=60)
    result = subprocess.run([str(executable)], check=True, capture_output=True, text=True,
                            env=environment, timeout=10)
    check_messages(result.stdout)
print("PASS: battery JSON validity, stale power, scope, SOC/SOH boundaries, malformed values and buffers")
