#pragma once
#include <cstdint>
namespace VehicleClock {
void startNtp();
void poll(); // Non-blocking status logging, called by telemetryTask.
void offerGps(uint32_t utcSeconds);
uint32_t now();
}
