#pragma once

#include <NetworkClient.h>
#include <stdint.h>
#include <stdio.h>
#include "config.h"

// Only the WebServer task accesses these slots. A parked client is not
// passed back to the synchronous parser until a new request has arrived.
class PollConnections {
public:
    bool hasSpace() const {
        for (const auto& slot : slots_) if (slot.client.fd() < 0) return true;
        return false;
    }

    bool park(NetworkClient& active, uint32_t now) {
        for (auto& slot : slots_) {
            if (slot.client.fd() >= 0) continue;
            // NetworkClient shares a socket handle. stop() on either copy
            // would close it for both, so release the old reference instead.
            slot.client = active;
            active = NetworkClient();
            slot.since = now;
            return true;
        }
        return false;
    }

    NetworkClient takeReady(uint32_t now) {
        for (size_t i = 0; i < Config::WEB_POLL_SLOTS; ++i) {
            const size_t index = (first_ + i) % Config::WEB_POLL_SLOTS;
            auto& slot = slots_[index];
            if (slot.client.fd() < 0) continue;
            if (uint32_t(now - slot.since) >= Config::WEB_POLL_IDLE_MS || !slot.client.connected()) {
                slot.client.stop();
            } else if (slot.client.available() > 0) {
                NetworkClient ready = slot.client;
                slot.client = NetworkClient();
                first_ = (index + 1) % Config::WEB_POLL_SLOTS;
                return ready;
            }
        }
        return NetworkClient();
    }

    void clear() {
        for (auto& slot : slots_) slot.client.stop();
    }

private:
    struct Slot {
        NetworkClient client;
        uint32_t since = 0;
    };
    Slot slots_[Config::WEB_POLL_SLOTS];
    size_t first_ = 0;
};

// WebServer normally writes a close-only header and body separately.
// HTTP/1.1 persists by default. A complete status fits in a single bounded write, including its framing.
inline size_t formatPollResponse(char* output, size_t capacity, const char* json, size_t length) {
    const int n = snprintf(output, capacity,
        "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: %u\r\n"
        "Cache-Control: no-store\r\n\r\n%s", unsigned(length), json);
    return n > 0 && size_t(n) < capacity ? size_t(n) : 0;
}
