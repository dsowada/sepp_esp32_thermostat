#pragma once

#include <stdint.h>

// Hardware-independent quadrature decoder. Reversed contact transitions cancel
// bounce; simultaneous changes of both bits discard an ambiguous partial step.
class RotaryDecoder {
public:
    explicit RotaryDecoder(uint8_t transitionsPerStep = 4)
        : transitionsPerStep_(transitionsPerStep) {}

    void begin(bool clk, bool dt) {
        previous_ = (uint8_t(clk) << 1) | uint8_t(dt);
        partial_ = 0;
    }

    // Called from the ESP32 ISR: inline so all decoding stays in that IRAM code.
    __attribute__((always_inline)) inline int8_t update(bool clk, bool dt) {
        const uint8_t current = (uint8_t(clk) << 1) | uint8_t(dt);
        const uint8_t changed = previous_ ^ current;
        const uint8_t previous = previous_;
        previous_ = current;
        if (changed == 0) return 0;
        if (changed == 3) {
            partial_ = 0;
            return 0;
        }
        // CLK falling while DT is high is the positive direction.
        partial_ += ((previous >> 1) ^ current) & 1 ? -1 : 1;
        if (partial_ >= transitionsPerStep_) {
            partial_ = 0;
            return 1;
        }
        if (partial_ <= -int8_t(transitionsPerStep_)) {
            partial_ = 0;
            return -1;
        }
        return 0;
    }

private:
    const uint8_t transitionsPerStep_;
    uint8_t previous_ = 0;
    int8_t partial_ = 0;
};
