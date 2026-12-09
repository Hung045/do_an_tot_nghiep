#pragma once
#include <cstdint>
namespace VehicleClock {
void startNtp();
void offerGps(uint32_t utcSeconds);
uint32_t now();
}
