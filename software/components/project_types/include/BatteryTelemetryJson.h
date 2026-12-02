#pragma once

#include <cmath>
#include <cstddef>
#include <cstdio>

#include "ProjectTypes.h"

// Returns snprintf's required character count (excluding NUL), even when the
// caller's buffer is too small. A null/empty output buffer returns -1.
inline int formatBatteryTelemetry(char *out, std::size_t size,
                                  const BatteryTelemetry &battery, bool powerValid)
{
    if (out == nullptr || size == 0) return -1;

    const auto validPercent = [](float value) {
        return std::isfinite(value) && value >= 0.0F && value <= 100.0F;
    };
    const bool socValid = powerValid && validPercent(battery.socPercent);
    const bool sohValid = validPercent(battery.sohPercent);
    const bool countingValid = socValid && battery.wholePackCurrent &&
        battery.countingValid && std::isfinite(battery.dischargedMah) &&
        battery.dischargedMah >= 0.0F;

    char soc[16] = "null";
    char soh[16] = "null";
    char discharged[32] = "null";
    if (socValid) std::snprintf(soc, sizeof(soc), "%.1f", static_cast<double>(battery.socPercent));
    if (sohValid) std::snprintf(soh, sizeof(soh), "%.1f", static_cast<double>(battery.sohPercent));
    // General format bounds output even for the largest finite float.
    if (countingValid) std::snprintf(discharged, sizeof(discharged), "%.6g",
                                   static_cast<double>(battery.dischargedMah));

    const char *method = !socValid ? "unavailable" :
        battery.coulombCounting && countingValid ? "coulomb_count" : "voltage_estimate";
    return std::snprintf(out, size,
        "{\"soc_pct\":%s,\"soh_pct\":%s,\"soc_method\":\"%s\","
        "\"discharged_mah\":%s,\"counting_valid\":%s,\"current_scope\":\"%s\"}",
        soc, soh, method, discharged, countingValid ? "true" : "false",
        battery.wholePackCurrent ? "pack" : "motor");
}
