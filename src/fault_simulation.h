#pragma once

#include <stdint.h>

// Serial-only simulation of HTTP application downtime. No radio or socket faults.
namespace FaultSimulation {
void poll(uint32_t nowMs);
bool active();
}
