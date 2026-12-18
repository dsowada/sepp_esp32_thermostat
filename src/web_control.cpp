#include "web_control.h"
#include "config.h"
#include "diagnostics.h"
#include "fault_simulation.h"
#include "heating_control.h"
#include "temperature_request.h"
#include "web_page.h"
#include "web_client.h"
#include "poll_connections.h"

#include <Arduino.h>
#include <WebServer.h>
#include <uri/UriGlob.h>
#include <atomic>
#include <esp_timer.h>
#include <inttypes.h>

namespace {
class ControlServer : public WebServer {
public:
    using WebServer::WebServer;
    bool listening() { return _server; }
    bool hasQuery() const { return _currentRequestTarget != _currentUri; }
    NetworkClient& client() override { return socket_; }

    void close() override {
        parkAfterReply_ = false;
        idle_.clear();
        WebServer::close();
    }

    void replyStatus(const char* body, size_t length) {
        // Only the UI's sequential, bodyless HTTP/1.1 GETs opt in. POSTs,
        // errors, downloads and legacy clients use normal WebServer framing.
        const String connection = header("Connection");
        char response[Config::WEB_WRITE_BYTES];
        if (method() == HTTP_GET && _currentVersion == 1 && header("X-SEPP-Poll") == "1" &&
            (!connection.length() || connection.equalsIgnoreCase("keep-alive")) &&
            !hasHeader("Content-Length") && !hasHeader("Transfer-Encoding") && idle_.hasSpace()) {
            const size_t bytes = formatPollResponse(response, sizeof(response), body, length);
            if (bytes) {
                _responseCode = 200;
                parkAfterReply_ = socket_.write(reinterpret_cast<const uint8_t*>(response), bytes) == bytes;
                return;
            }
        }
        send(200, "application/json", body);
    }

    void poll() {
        // Browsers may preconnect without sending any data. Reclaim these
        // sockets before the library's five-second first-byte timeout.
        if (_currentStatus == HC_WAIT_READ && socket_.age() >= Config::HTTP_FIRST_BYTE_TIMEOUT_MS &&
            !socket_.available()) {
            socket_.timedOut = true;
            closeClient();
            _currentStatus = HC_NONE;
        }
        handleClient();
        // The core returns early when a new peer has already closed.
        if (_currentStatus == HC_NONE && Diagnostics::web.active.load()) closeClient();
        if (invalidListener_) {
            invalidListener_ = false;
            stop(); // The worker retries binding with backoff.
        }
    }

protected:
    NetworkClient& acceptClient() override {
        NetworkClient next;
        const uint32_t now = millis();
        if (uint32_t(now - lastCheck_) >= Config::WEB_POLL_CHECK_MS) {
            lastCheck_ = now;
            next = idle_.takeReady(now);
            if (next.fd() >= 0) ++Diagnostics::web.reused;
        }
        int error = 0;
        if (next.fd() < 0) {
            errno = 0;
            next = _server.accept();
            error = errno;
        }
        if (next.fd() >= 0) {
            socket_.attach(next);
            _responseCode = 0;
            Diagnostics::web.startedMs.store(socket_.started);
            Diagnostics::web.active.store(true);
        } else if (error && error != EAGAIN && error != EWOULDBLOCK && error != EINTR) {
            ++Diagnostics::web.errors;
            invalidListener_ = error == EBADF || error == ENOTSOCK || error == EINVAL;
        }
        return socket_;
    }

    // On the ESP32 flash is memory mapped. Route flash and RAM writes
    // through the same bounded socket implementation.
    size_t _currentClientWrite_P(PGM_P data, size_t length) override {
        return socket_.write(reinterpret_cast<const uint8_t*>(data), length);
    }

    void closeClient() override {
        auto& stats = Diagnostics::web;
        if (stats.active.load()) {
            if (!parkAfterReply_ || !idle_.park(socket_, millis())) socket_.stop();
            parkAfterReply_ = false;
            const uint32_t duration = socket_.age();
            if (duration > stats.maxMs.load()) stats.maxMs.store(duration);
            if (duration >= Config::WEB_SLOW_MS) ++stats.slow;
            if (socket_.timedOut || _responseCode == 408) ++stats.timeouts;
            else if (socket_.failed || _responseCode == 0) ++stats.errors;
            stats.active.store(false);
        }
        WebServer::closeClient();
    }

private:
    WebClient socket_;
    PollConnections idle_;
    uint32_t lastCheck_ = 0;
    bool parkAfterReply_ = false;
    bool invalidListener_ = false;
};

ControlServer server(Config::WEB_PORT);
std::atomic<uint32_t> activeLink{0};
constexpr char JSON_TYPE[] = "application/json";

void sendStatus(const Thermostat& state, bool conflict = false) {
    char body[224];
    const int size = snprintf(body, sizeof(body),
        "{\"currentTemperature\":%.1f,\"targetTemperature\":%.1f,"
        "\"heating\":%s,\"uptime\":%" PRIu64 ",\"min\":%.1f,\"max\":%.1f,\"step\":%.1f,\"rev\":%" PRIu32 "}",
        state.currentTemperature(), state.targetTemperature(), state.isHeating() ? "true" : "false",
        uint64_t(esp_timer_get_time()) / 1000000, Config::MIN_TARGET_C,
        Config::MAX_TARGET_C, Config::TARGET_STEP_C, state.revision());
    if (size < 0 || size_t(size) >= sizeof(body)) {
        server.send(500, JSON_TYPE, R"({"error":"Status unavailable"})");
        return;
    }
    if (conflict) server.send(409, JSON_TYPE, body);
    else server.replyStatus(body, size_t(size));
}

void changeTemperature(HeatingControl& control) {
    String type = server.header("Content-Type");
    const int separator = type.indexOf(';');
    if (separator >= 0) type.remove(separator);
    type.trim();
    if (!type.equalsIgnoreCase(JSON_TYPE)) {
        server.send(415, JSON_TYPE, R"({"error":"Expected application/json"})");
        return;
    }
    if (server.clientContentLength() > int(TemperatureRequest::MAX_BYTES)) {
        server.send(413, JSON_TYPE, R"({"error":"Body too large"})");
        return;
    }

    // WebServer's raw handler streams through a fixed-size buffer. Valid
    // requests fit in one chunk. Never parse a partial body or a query value.
    static_assert(TemperatureRequest::MAX_BYTES <= HTTP_RAW_BUFLEN);
    uint32_t expected = 0;
    const String revision = server.header("X-SEPP-Revision");
    if (revision.length() && !TemperatureRequest::parseRevision(revision.c_str(), expected)) {
        server.send(400, JSON_TYPE, R"({"error":"Invalid revision"})");
        return;
    }
    float value;
    Thermostat confirmed;
    if (server.hasQuery() || !server.hasRaw() || server.raw().status != RAW_END ||
        server.raw().totalSize != server.raw().currentSize ||
        server.clientContentLength() != int(server.raw().totalSize) ||
        !TemperatureRequest::parse(reinterpret_cast<const char*>(server.raw().buf),
                                   server.raw().totalSize, value)) {
        server.send(400, JSON_TYPE, R"({"error":"Invalid targetTemperature"})");
        return;
    }
    const auto result = control.setTarget(value, confirmed, revision.length() ? &expected : nullptr);
    if (result == HeatingControl::Result::Invalid)
        server.send(400, JSON_TYPE, R"({"error":"Invalid targetTemperature"})");
    else sendStatus(confirmed, result == HeatingControl::Result::Conflict);
}

// Use plain HTML for unspecified or weighted encodings.
bool acceptsGzip(const char* encoding) {
    while (*encoding) {
        encoding += strspn(encoding, " ,\t");
        const size_t token = strcspn(encoding, ",");
        size_t len = token;
        while (len && (encoding[len-1] == ' ' || encoding[len-1] == '\t')) --len;
        if (len == 4 && strncasecmp(encoding, "gzip", 4) == 0) return true;
        encoding += token;
    }
    return false;
}

void routes(HeatingControl& control) {
    const char* headers[] = {"Content-Type", "Accept-Encoding", "Connection",
                             "X-SEPP-Poll", "X-SEPP-Revision", "Content-Length", "Transfer-Encoding"};
    server.collectHeaders(headers, sizeof(headers) / sizeof(headers[0]));
    server.enableDelay(false);
    auto dispatch = [&control]() {
        ++Diagnostics::web.requests;
        const bool unavailable = FaultSimulation::active();
        const String path = server.uri();
        const bool page = !unavailable && server.method() == HTTP_GET && path == "/";
        server.sendHeader("Cache-Control", page ? "private, max-age=300, must-revalidate" : "no-store");
        if (unavailable) {
            server.send(503, JSON_TYPE, R"({"error":"Service unavailable"})");
            return;
        }
        const bool write = path == "/api/temperature";
        if (!write && path != "/" && path != "/api/status") {
            server.send(404, JSON_TYPE, R"({"error":"Not found"})");
            return;
        }
        if (server.method() != (write ? HTTP_POST : HTTP_GET)) {
            server.sendHeader("Allow", write ? "POST" : "GET");
            server.send(405, JSON_TYPE, R"({"error":"Method not allowed"})");
        } else if (write) {
            changeTemperature(control);
        } else if (path == "/api/status") {
            sendStatus(control.snapshot());
        } else {
            server.sendHeader("Vary", "Accept-Encoding");
            server.sendHeader("ETag", PAGE_ETAG);
            const bool gzip = acceptsGzip(server.header("Accept-Encoding").c_str());
            if (server.header("If-None-Match") == PAGE_ETAG) {
                // A 304 has no body. Report the size of the selected 200 representation.
                server.setContentLength(gzip ? sizeof(WEB_GZIP) : sizeof(WEB_PAGE) - 1);
                server.send(304, "text/html; charset=utf-8", "");
                return;
            }
            if (gzip) {
                server.sendHeader("Content-Encoding", "gzip");
                server.send_P(200, "text/html; charset=utf-8",
                              reinterpret_cast<PGM_P>(WEB_GZIP), sizeof(WEB_GZIP));
            } else server.send_P(200, "text/html; charset=utf-8", WEB_PAGE, sizeof(WEB_PAGE) - 1);
        }
    };
    // Supplying a raw callback avoids growing a String with the POST body.
    server.on(UriGlob("*"), HTTP_ANY, dispatch, []() {});
}

// WebServer parses synchronously. Only this worker touches its clients, even
// during link changes, so slow clients never hold up the encoder/display loop.
void serve(void* context) {
    routes(*static_cast<HeatingControl*>(context));
    uint32_t previous = 0;
    uint32_t lastAttempt = 0;
    for (;;) {
        const uint32_t current = activeLink.load();
        const uint32_t now = millis();
        if (current != previous) {
            server.stop();
            previous = current;
            lastAttempt = now - Config::SERVICE_RETRY_MS;
        }
        if (current && !server.listening() && uint32_t(now - lastAttempt) >= Config::SERVICE_RETRY_MS) {
            lastAttempt = now;
            server.begin();
            if (server.listening()) {
                ++Diagnostics::web.starts;
                Diagnostics::log("Smart Heating Control on TCP %u\n", Config::WEB_PORT);
            } else {
                ++Diagnostics::web.errors;
                server.stop();
                Diagnostics::log("Web listener unavailable; retrying.\n");
            }
        }
        if (server.listening()) {
            server.poll();
            if (!server.listening()) lastAttempt = millis();
        }
        vTaskDelay(current ? 1 : pdMS_TO_TICKS(100));
    }
}
}

void WebControl::begin(HeatingControl& control) {
    if (xTaskCreate(serve, "heating-http", Config::WEB_STACK_BYTES, &control, 1, nullptr) != pdPASS)
        Diagnostics::log("Cannot start HTTP task; local control remains active.\n");
}

void WebControl::updateLink(uint32_t linkId) {
    if (activeLink.load() != linkId) activeLink.store(linkId);
}
