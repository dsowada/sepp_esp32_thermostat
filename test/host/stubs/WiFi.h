#pragma once
#include <arpa/inet.h>
#include <stdint.h>
#include <string>

class IPAddress {
public:
    explicit IPAddress(uint32_t value = 0) : value_(value) {}
    operator uint32_t() const { return value_; }
    uint8_t operator[](int index) const {
        return reinterpret_cast<const uint8_t*>(&value_)[index];
    }
    std::string toString() const {
        char buffer[INET_ADDRSTRLEN];
        in_addr address{value_};
        inet_ntop(AF_INET, &address, buffer, sizeof(buffer));
        return buffer;
    }
private:
    uint32_t value_;
};
constexpr int WIFI_OFF = 0;
constexpr int WIFI_STA = 1;
constexpr int WIFI_BW20 = 1;
constexpr int WL_CONNECTED = 3;
using wifi_err_reason_t = uint8_t;
constexpr int ARDUINO_EVENT_WIFI_STA_DISCONNECTED = 5;
struct arduino_event_t {
    struct {
        struct { uint8_t reason; } wifi_sta_disconnected;
    } event_info;
};
struct WiFiStub {
    void (*callback)(arduino_event_t*) = nullptr;
    int attempts = 0;
    bool sleep = true;
    int width = 0;
    bool bandwidth(int value) { width = value; return true; }
    bool setSleep(bool value) { sleep = value; return true; }
    void onEvent(void (*handler)(arduino_event_t*), int) { callback = handler; }
    void disconnect() {
        online = false;
        arduino_event_t event{{{200}}};
        callback(&event);
    }
    const char* disconnectReasonName(wifi_err_reason_t) { return "BEACON_TIMEOUT"; }
    int RSSI() { return -57; }
    bool online = false;
    void persistent(bool) {}
    void mode(int mode) { if (mode == WIFI_OFF) online = false; }
    void setHostname(const char*) {}
    void setAutoReconnect(bool) {}
    void begin(const char*, const char*) { online = true; }
    bool reconnect() { ++attempts; return true; } // Tests control the simulated link explicitly.
    int status() const { return online ? WL_CONNECTED : 0; }
    IPAddress localIP() const { return IPAddress(online ? inet_addr("127.0.0.1") : 0); }
    std::string macAddress() const { return "02:00:00:00:00:01"; }
};
inline WiFiStub WiFi;
