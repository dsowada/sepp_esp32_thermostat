#include "diagnostics.h"

#include <Arduino.h>
#include <esp_arduino_version.h>
#include <esp_random.h>
#include <esp_system.h>
#include <inttypes.h>
#include <stdarg.h>
#include <stdio.h>

Diagnostics::WebStats Diagnostics::web;

uint32_t Diagnostics::WebStats::activeMs() const {
    if (!active.load()) return 0;
    const uint32_t start = startedMs.load();
    return uint32_t(millis() - start);
}

namespace {
char boot[17] = {};
esp_reset_reason_t reason = ESP_RST_UNKNOWN;
int64_t netSteps = 0;
uint32_t changedTargets = 0;

const char* reasonName(esp_reset_reason_t value) {
    switch (value) {
        case ESP_RST_POWERON: return "POWERON";
        case ESP_RST_EXT: return "EXT";
        case ESP_RST_SW: return "SW";
        case ESP_RST_PANIC: return "PANIC";
        case ESP_RST_INT_WDT: return "INT_WDT";
        case ESP_RST_TASK_WDT: return "TASK_WDT";
        case ESP_RST_WDT: return "WDT";
        case ESP_RST_DEEPSLEEP: return "DEEPSLEEP";
        case ESP_RST_BROWNOUT: return "BROWNOUT";
        case ESP_RST_SDIO: return "SDIO";
        default: return "UNKNOWN_OR_OTHER";
    }
}
} // namespace

void Diagnostics::begin() {
    reason = esp_reset_reason();
    snprintf(boot, sizeof(boot), "%08" PRIx32 "%08" PRIx32, esp_random(), esp_random());
    netSteps = 0;
    changedTargets = 0;
    // Startup output is deliberate; runtime output below never waits for space.
    Serial.printf("boot: id=%s reset_reason=%s(%d)\n", boot, reasonName(reason), int(reason));
    Serial.printf("build: Arduino-ESP32=%s ESP-IDF=%s\n",
                  ESP_ARDUINO_VERSION_STR, ESP.getSdkVersion());
#ifdef PLATFORMIO
    Serial.printf("build: PlatformIO Core macro=%d\n", PLATFORMIO);
#endif
}

const char* Diagnostics::bootId() { return boot; }
const char* Diagnostics::resetReason() { return reasonName(reason); }
int Diagnostics::resetReasonCode() { return int(reason); }

Diagnostics::Memory Diagnostics::memory() {
    return {ESP.getFreeHeap(), ESP.getMinFreeHeap(), ESP.getMaxAllocHeap(),
            uint32_t(uxTaskGetStackHighWaterMark(nullptr))};
}

void Diagnostics::recordInput(int32_t steps, bool targetChanged) {
    netSteps += steps;
    if (targetChanged) ++changedTargets;
}
int64_t Diagnostics::encoderSteps() { return netSteps; }
uint32_t Diagnostics::targetChanges() { return changedTargets; }

void Diagnostics::log(const char* format, ...) {
    char line[384];
    va_list args;
    va_start(args, format);
    const int length = vsnprintf(line, sizeof(line), format, args);
    va_end(args);
    if (length <= 0 || size_t(length) >= sizeof(line)) return;
    if (Serial.availableForWrite() >= length)
        Serial.write(reinterpret_cast<const uint8_t*>(line), size_t(length));
}
