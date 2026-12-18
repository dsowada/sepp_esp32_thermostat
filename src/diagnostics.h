#pragma once

#include <stdint.h>
#include <atomic>

namespace Diagnostics {
// Single writer (HTTP task), sampled independently by the local loop.
struct WebStats {
    std::atomic<uint32_t> starts{0}, requests{0}, reused{0}, errors{0}, timeouts{0}, slow{0}, maxMs{0};
    std::atomic<uint32_t> startedMs{0};
    std::atomic<bool> active{false};
    uint32_t activeMs() const;
};
extern WebStats web;

struct Memory {
    uint32_t freeHeap;
    uint32_t minFreeHeap;
    uint32_t largestBlock;
    uint32_t stackMin;
};
void begin();
const char* bootId();
const char* resetReason();
int resetReasonCode();
Memory memory();
void recordInput(int32_t steps, bool targetChanged);
int64_t encoderSteps();
uint32_t targetChanges();
// Bounded formatting; skip runtime messages if the UART queue is full.
void log(const char* format, ...);
} // namespace Diagnostics
