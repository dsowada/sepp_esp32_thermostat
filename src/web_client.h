#pragma once

#include <Arduino.h>
#include <NetworkClient.h>
#include <lwip/sockets.h>
#include <errno.h>
#include "config.h"

// WebServer uses a rolling stream timeout and NetworkClient retries writes.
// Share one elapsed-time budget across the body and all response chunks.
// All methods run in the HTTP task only.
class WebClient : public NetworkClient {
public:
    bool timedOut = false;
    bool failed = false;
    uint32_t started = 0;

    void attach(const NetworkClient& socket) {
        NetworkClient::operator=(socket);
        started = millis();
        failed = timedOut = false;
        timeval timeout{};
        timeout.tv_usec = Config::TCP_CLOSE_TIMEOUT_MS * 1000;
        setsockopt(fd(), SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));
    }

    uint32_t age() const { return uint32_t(millis() - started); }

    using NetworkClient::readBytes;
    size_t readBytes(char* buffer, size_t length) override {
        size_t used = 0;
        while (used < length && ready()) {
            const int count = NetworkClient::read(reinterpret_cast<uint8_t*>(buffer + used), length - used);
            if (count > 0) used += count;
            else if (!connected()) { failed = true; break; }
            else vTaskDelay(1);
        }
        return used;
    }

    using NetworkClient::write;
    size_t write(const uint8_t* data, size_t length) override {
        size_t written = 0;
        while (written < length && ready()) {
            // Space out large transfers on the HTTP worker. TCP may still
            // combine writes, so this is not a guarantee of segment size.
            const size_t left = length - written;
            const size_t chunk = left < Config::WEB_WRITE_BYTES ? left : Config::WEB_WRITE_BYTES;
            const int count = ::send(fd(), data + written, chunk, MSG_DONTWAIT | MSG_NOSIGNAL);
            if (count > 0) {
                written += count;
                if (written < length) vTaskDelay(1);
            } else if (count < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR))
                vTaskDelay(1);
            else { failed = true; break; }
        }
        return written;
    }

private:
    bool ready() {
        if (age() >= Config::WEB_CLIENT_MS) timedOut = true;
        return !timedOut && !failed && fd() >= 0;
    }
};
