#pragma once

#include "thermostat.h"
#include <mutex>

// Keep the lock only while changing or copying the thermostat. Both tasks
// perform display, logging, formatting and socket I/O on independent snapshots.
class HeatingControl {
public:
    void begin(uint32_t seed = 0) { thermostat_.begin(seed); } // Before the HTTP task starts.

    Thermostat snapshot() {
        std::lock_guard<std::mutex> guard(lock_);
        return thermostat_;
    }

    Thermostat applySteps(int32_t steps) {
        std::lock_guard<std::mutex> guard(lock_);
        thermostat_.adjustTarget(steps);
        return thermostat_;
    }

    enum class Result { Applied, Invalid, Conflict };

    Result setTarget(float value, Thermostat& confirmed, const uint32_t* expected = nullptr) {
        std::lock_guard<std::mutex> guard(lock_);
        // The check and the write must be atomic with respect to the encoder.
        if (expected && *expected != thermostat_.revision()) {
            confirmed = thermostat_;
            return Result::Conflict;
        }
        if (!thermostat_.setTarget(value)) return Result::Invalid;
        confirmed = thermostat_;
        return Result::Applied;
    }

private:
    Thermostat thermostat_;
    std::mutex lock_;
};
