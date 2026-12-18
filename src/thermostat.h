#pragma once

#include <stdint.h>

// Hardware-independent logic shared by the encoder and HTTP interface.
class Thermostat {
public:
    void begin(uint32_t revision = 0);
    uint32_t revision() const { return revision_; }
    bool setTarget(float temperature); // reject out-of-range and off-grid values
    bool adjustTarget(int32_t steps); // true if the clamped target changed
    float targetTemperature() const { return targetC_; }
    float currentTemperature() const;
    bool isHeating() const;
    const char* heatingState() const;

private:
    uint32_t revision_ = 0;
    float targetC_ = 20.5f;
    float quantize(float temperature) const;
};
