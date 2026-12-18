#include "fault_simulation.h"
#include "config.h"
#include "diagnostics.h"

#include <Arduino.h>
#include <atomic>
#include <string.h>

namespace {
std::atomic<bool> enabled{false};
uint32_t startedMs;
char line[sizeof("FAULT_OFF")];
size_t used;
bool discard;

void setFault(bool state, uint32_t nowMs) {
    startedMs = nowMs;
    enabled.store(state);
    Diagnostics::log("Simulation: HTTP 503 %s\n", state ? "ON" : "OFF");
}
}

bool FaultSimulation::active() { return enabled.load(); }

void FaultSimulation::poll(uint32_t nowMs) {
    if (active() && uint32_t(nowMs - startedMs) >= Config::FAULT_DURATION_MS)
        setFault(false, nowMs);

    // Bound UART work per loop and ignore entire malformed lines, including suffixes.
    for (int i = 0; i < 32 && Serial.available(); ++i) {
        const int c = Serial.read();
        if (c < 0) break;
        if (c == '\r' || c == '\n') {
            line[used] = '\0';
            if (!discard && strcmp(line, "FAULT_ON") == 0) setFault(true, nowMs);
            if (!discard && strcmp(line, "FAULT_OFF") == 0) setFault(false, nowMs);
            used = 0;
            discard = false;
        } else if (c == 0 || used == sizeof(line) - 1) {
            discard = true;
        } else {
            line[used++] = char(c);
        }
    }
}
