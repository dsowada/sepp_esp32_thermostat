#pragma once
// Host-test adapter only; never included in the ESP32 build.
#include <chrono>
#include <thread>
inline void vTaskDelay(int ticks) { std::this_thread::sleep_for(std::chrono::milliseconds(ticks)); }
#include <stdint.h>
#include <stdio.h>

inline int64_t hostTimeUs() {
    static const auto start = std::chrono::steady_clock::now();
    return std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now() - start).count();
}
inline uint32_t millis() { return static_cast<uint32_t>(hostTimeUs() / 1000); }
inline uint32_t micros() { return static_cast<uint32_t>(hostTimeUs()); }
inline uint32_t uxTaskGetStackHighWaterMark(void*) { return 4096; }
struct SerialStub {
    const char* input = "";
    int available() const { return *input != 0; }
    int read() { return available() ? *input++ : -1; }
    int availableForWrite() const { return 512; }
    size_t write(const uint8_t*, size_t length) { return length; }
    void println(const char*) {}
    template <typename... Args> void printf(const char*, Args...) {}
};
struct EspStub {
    uint32_t getFreeHeap() const { return 200000; }
    uint32_t getMinFreeHeap() const { return 190000; }
    uint32_t getMaxAllocHeap() const { return 180000; }
    const char* getSdkVersion() const { return "host-test"; }
};
inline SerialStub Serial;
inline EspStub ESP;
