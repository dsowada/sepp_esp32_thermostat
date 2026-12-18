#include <Arduino.h>
#include <esp_random.h>
#include "config.h"
#include "display.h"
#include "diagnostics.h"
#include "encoder.h"
#include "network.h"
#include "fault_simulation.h"
#include "heating_control.h"
#include "web_control.h"

namespace {
HeatingControl control;
float lastTarget;
Network network;
uint32_t lastTargetLogMs = 0;
bool targetLogPending = false;
}

void setup() {
    Serial.setTxBufferSize(Config::SERIAL_TX_BYTES);
    Serial.begin(Config::SERIAL_BAUD);
    Serial.printf("\n%s / firmware %s\n", Config::DEVICE_NAME, Config::FIRMWARE_VERSION);
    Diagnostics::begin();
    control.begin(esp_random()); // Distinguish stale browser state after a reboot.
    lastTarget = control.snapshot().targetTemperature();
    Encoder::begin();
    Display::begin();
    network.begin();
    WebControl::begin(control);
}

void loop() {
    const uint32_t startedUs = micros();
    const uint32_t nowMs = millis();
    FaultSimulation::poll(nowMs);
    const int32_t steps = Encoder::takeSteps();
    const Thermostat thermostat = control.applySteps(steps);
    const bool changed = thermostat.targetTemperature() != lastTarget;
    lastTarget = thermostat.targetTemperature();
    Diagnostics::recordInput(steps, changed);
    targetLogPending |= changed;
    // Local control/display run first, independent of WLAN connection state.
    Display::update(thermostat, network.connected(), nowMs);
    const uint32_t networkStartedUs = micros();
    network.update(thermostat, nowMs);
    WebControl::updateLink(network.linkId());
    network.recordNetworkTime(uint32_t(micros() - networkStartedUs));
    if (targetLogPending && uint32_t(nowMs - lastTargetLogMs) >= Config::TARGET_LOG_INTERVAL_MS) {
        Diagnostics::log("Target: %.1f C\n", thermostat.targetTemperature());
        lastTargetLogMs = nowMs;
        targetLogPending = false;
    }
    network.recordLoopTime(uint32_t(micros() - startedUs));
    delay(1); // Sleep a tick; yield() alone need not schedule lower-priority idle tasks.
}
