#include "thermostat.h"
#include "config.h"

#include <math.h>

float Thermostat::quantize(float temperature) const {
    float result = Config::MIN_TARGET_C + roundf(
        (temperature - Config::MIN_TARGET_C) / Config::TARGET_STEP_C) *
        Config::TARGET_STEP_C;
    if (result < Config::MIN_TARGET_C) result = Config::MIN_TARGET_C;
    if (result > Config::MAX_TARGET_C) result = Config::MAX_TARGET_C;
    return result;
}

void Thermostat::begin(uint32_t revision) {
    revision_ = revision;
    targetC_ = quantize(Config::INITIAL_TARGET_C);
}

bool Thermostat::setTarget(float temperature) {
    if (!isfinite(temperature) || temperature != quantize(temperature)) return false;
    if (temperature != targetC_) ++revision_;
    targetC_ = temperature;
    return true;
}

bool Thermostat::adjustTarget(int32_t steps) {
    if (steps == 0) return false;
    const float next = quantize(targetC_ + float(steps) * Config::TARGET_STEP_C);
    if (next == targetC_) return false;
    ++revision_;
    targetC_ = next;
    return true;
}

float Thermostat::currentTemperature() const { return Config::ROOM_TEMPERATURE_C; }
bool Thermostat::isHeating() const { return targetC_ > currentTemperature(); }
const char* Thermostat::heatingState() const { return isHeating() ? "HEATING" : "STANDBY"; }
