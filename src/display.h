#pragma once

#include <stdint.h>

class Thermostat;

namespace Display {
void begin();
void update(const Thermostat& thermostat, bool wifiConnected, uint32_t nowMs);
} // namespace Display
