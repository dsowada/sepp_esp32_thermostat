#include "network.h"
#include "fault_simulation.h"
#include "thermostat.h"
#include "diagnostics.h"

#include <Arduino.h>
#include <WiFi.h>
#include <esp_timer.h>
#include <lwip/sockets.h>
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

// Device builds use the single local credentials file. Host tests provide
// dummy values through compiler definitions and never read real credentials.
#if !defined(SEPP_WIFI_SSID) || !defined(SEPP_WIFI_PASSWORD)
#include "secrets.h"
#endif

namespace {
// The Wi-Fi event task only publishes counters. Socket ownership stays with
// the respective service tasks, including across very short disconnections.
std::atomic<uint32_t> disconnectCount{0};
std::atomic<uint8_t> disconnectReason{0};

void onDisconnect(arduino_event_t* event) {
    disconnectReason.store(event->event_info.wifi_sta_disconnected.reason);
    ++disconnectCount;
}

bool wouldBlock() { return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR; }
bool invalidSocket(int error) { return error == EBADF || error == ENOTSOCK || error == EINVAL; }
bool budgetUsed(uint32_t startedUs) {
    return uint32_t(micros() - startedUs) >= Config::NETWORK_BUDGET_US;
}

bool nonBlocking(int fd) {
    const int flags = fcntl(fd, F_GETFL, 0);
    return flags >= 0 && fcntl(fd, F_SETFL, flags | O_NONBLOCK) == 0;
}

bool configureTcp(int fd) {
    // lwIP uses send_timeout when close cannot allocate a FIN segment, even
    // for O_NONBLOCK sockets. Default is 20 s; retry polling may add ~500 ms.
    timeval timeout{};
    timeout.tv_sec = Config::TCP_CLOSE_TIMEOUT_MS / 1000;
    timeout.tv_usec = (Config::TCP_CLOSE_TIMEOUT_MS % 1000) * 1000;
    return setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout)) == 0 &&
           nonBlocking(fd);
}

int boundSocket(int type, uint16_t port) {
    const int fd = socket(AF_INET, type, 0);
    if (fd < 0) return -1;
    const int reuse = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));
    if (type == SOCK_DGRAM) {
        const int bytes = Config::UDP_SOCKET_RX_BYTES;
        if (setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &bytes, sizeof(bytes)) < 0) {
            close(fd);
            return -1;
        }
    }
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_ANY);
    address.sin_port = htons(port);
    if (!(type == SOCK_STREAM ? configureTcp(fd) : nonBlocking(fd)) ||
        bind(fd, reinterpret_cast<sockaddr*>(&address), sizeof(address)) < 0 ||
        (type == SOCK_STREAM && listen(fd, Config::HTTP_CLIENTS) < 0)) {
        close(fd);
        return -1;
    }
    return fd;
}

uint32_t elapsedUs(uint64_t started) {
    const uint64_t elapsed = static_cast<uint64_t>(esp_timer_get_time()) - started;
    return elapsed > UINT32_MAX ? UINT32_MAX : static_cast<uint32_t>(elapsed);
}

void updateMaximum(uint32_t value, uint32_t& maximum) {
    if (value > maximum) maximum = value;
}
} // namespace

void Network::begin() {
    WiFi.persistent(false); // Do not store credentials in NVS on every boot.
    configured_ = strlen(SEPP_WIFI_SSID) != 0;
    if (!configured_) {
        WiFi.mode(WIFI_OFF);
        Serial.println("Wi-Fi not configured (include/secrets.h): offline operation.");
        return;
    }
    WiFi.setHostname(Config::WIFI_HOSTNAME);
    WiFi.onEvent(onDisconnect, ARDUINO_EVENT_WIFI_STA_DISCONNECTED);
    WiFi.mode(WIFI_STA);
    // Restrict only this station, leaving the access point unchanged.
    if (Config::WIFI_USE_20_MHZ && !WiFi.bandwidth(WIFI_BW20))
        Serial.println("Could not select 20 MHz Wi-Fi bandwidth");
    if (!WiFi.setSleep(false)) Serial.println("Could not disable Wi-Fi sleep");
    WiFi.setAutoReconnect(true);
    WiFi.begin(SEPP_WIFI_SSID, SEPP_WIFI_PASSWORD);
    lastWifiRetryMs_ = millis();
    Serial.printf("Wi-Fi station started; MAC %s\n", WiFi.macAddress().c_str());
}

void Network::closeClient(HttpClient& client) {
    if (client.fd >= 0) close(client.fd);
    client.fd = -1;
    client.received = client.responseLength = client.sent = 0;
    client.requestReadyUs = 0;
    client.request[0] = '\0';
}

void Network::stopServices() {
    for (auto& client : clients_) closeClient(client);
    if (httpSocket_ >= 0) close(httpSocket_);
    if (udpSocket_ >= 0) close(udpSocket_);
    httpSocket_ = udpSocket_ = -1;
}

void Network::startServices() {
    if (httpSocket_ < 0) {
        httpSocket_ = boundSocket(SOCK_STREAM, Config::HTTP_PORT);
        if (httpSocket_ < 0) ++networkErrors_;
        else {
            ++serviceStarts_;
            acceptBackoff_ = false;
            Diagnostics::log("HTTP listening on TCP %u\n", Config::HTTP_PORT);
        }
    }
    if (udpSocket_ < 0) {
        udpSocket_ = boundSocket(SOCK_DGRAM, Config::UDP_PORT);
        if (udpSocket_ < 0) ++networkErrors_;
        else {
            ++serviceStarts_;
            Diagnostics::log("UDP listening on %u\n", Config::UDP_PORT);
        }
    }
}

void Network::pollWifi(uint32_t nowMs) {
    if (!configured_) return;
    const uint32_t events = disconnectCount.load();
    const bool lost = events != disconnects_;
    if (!lost && !wifiPollPending_ && uint32_t(nowMs - lastWifiPollMs_) < Config::WIFI_POLL_MS)
        return;
    wifiPollPending_ = false;
    lastWifiPollMs_ = nowMs;
    if (lost) {
        disconnects_ = events;
        lastReason_ = disconnectReason.load();
        Diagnostics::log("Wi-Fi disconnect #%u: %s (%u), last RSSI=%d dBm\n",
                         unsigned(events), WiFi.disconnectReasonName(wifi_err_reason_t(lastReason_)),
                         unsigned(lastReason_), int(rssi_));
    }

    const bool linked = WiFi.status() == WL_CONNECTED;
    const uint32_t ip = linked ? static_cast<uint32_t>(WiFi.localIP()) : 0;
    if (ip != localIp_ || (lost && connected_)) {
        stopServices();
        connected_ = ip != 0;
        localIp_ = ip;
        // Give the SDK's auto-reconnect time before the first fallback.
        lastWifiRetryMs_ = nowMs;
        retryDelayMs_ = Config::WIFI_RETRY_MS;
        if (connected_) {
            if (++linkId_ == 0) ++linkId_; // Zero means offline.
            rssi_ = WiFi.RSSI();
            const IPAddress address(ip);
            Diagnostics::log("Wi-Fi connected: IP %u.%u.%u.%u RSSI=%d dBm\n",
                             address[0], address[1], address[2], address[3], int(rssi_));
            startServices();
            lastServiceRetryMs_ = nowMs;
        } else Diagnostics::log("Wi-Fi lost; local thermostat remains active.\n");
    }
    if (!connected_ && uint32_t(nowMs - lastWifiRetryMs_) >= retryDelayMs_) {
        lastWifiRetryMs_ = nowMs;
        ++retries_;
        const bool requested = WiFi.reconnect();
        retryDelayMs_ *= 2;
        if (retryDelayMs_ > Config::WIFI_RETRY_MAX_MS) retryDelayMs_ = Config::WIFI_RETRY_MAX_MS;
        Diagnostics::log("Wi-Fi fallback #%u: %s; next in %u ms if offline\n", unsigned(retries_),
                         requested ? "requested" : "not started", unsigned(retryDelayMs_));
    }
}

void Network::update(const Thermostat& thermostat, uint32_t nowMs) {
    const uint32_t startedUs = micros();
    pollWifi(nowMs);
    if (connected_) {
        if ((httpSocket_ < 0 || udpSocket_ < 0) &&
            uint32_t(nowMs - lastServiceRetryMs_) >= Config::SERVICE_RETRY_MS) {
            lastServiceRetryMs_ = nowMs;
            startServices();
        }
        // Fair order and a cooperative budget; SDK calls are not preempted.
        if (udpFirst_) pollUdp(thermostat, startedUs);
        pollHttp(thermostat, nowMs, startedUs);
        if (!udpFirst_) pollUdp(thermostat, startedUs);
        udpFirst_ = !udpFirst_;
    }
    if (pendingUdpLogs_ && uint32_t(nowMs - lastUdpLogMs_) >= Config::UDP_LOG_INTERVAL_MS) {
        const IPAddress address(lastUdpPeer_);
        Diagnostics::log("UDP: +%" PRIu32 " packets; total=%" PRIu32 "; last=%u.%u.%u.%u:%u bytes=%u\n",
                        pendingUdpLogs_, udpPackets_, address[0], address[1], address[2], address[3],
                        lastUdpPort_, static_cast<unsigned>(lastUdpBytes_));
        pendingUdpLogs_ = 0;
        lastUdpLogMs_ = nowMs;
    }
    if (uint32_t(nowMs - lastDiagnosticsMs_) >= Config::DIAGNOSTICS_INTERVAL_MS) {
        lastDiagnosticsMs_ = nowMs;
        if (connected_) rssi_ = WiFi.RSSI();
        const auto& web = Diagnostics::web;
        Diagnostics::log("wifi: last_rssi=%d dBm disconnects=%u reason=%u retries=%u"
                         " web80: starts=%u requests=%u reused=%u active_ms=%u slow=%u max_ms=%u"
                         " timeouts=%u errors=%u\n",
                         int(rssi_), unsigned(disconnects_), unsigned(lastReason_), unsigned(retries_),
                         unsigned(web.starts.load()), unsigned(web.requests.load()), unsigned(web.reused.load()), unsigned(web.activeMs()),
                         unsigned(web.slow.load()), unsigned(web.maxMs.load()), unsigned(web.timeouts.load()),
                         unsigned(web.errors.load()));
        const auto memory = Diagnostics::memory();
        Diagnostics::log("diag: boot=%s uptime=%" PRIu64 "s reset=%s wifi=%s target=%.1f"
                        " steps=%" PRId64 " heap=%" PRIu32 " min_heap=%" PRIu32
                        " largest=%" PRIu32 " stack_min=%" PRIu32 "\n",
                        Diagnostics::bootId(),
                        static_cast<uint64_t>(esp_timer_get_time()) / 1000000,
                        Diagnostics::resetReason(), connected_ ? "up" : "down",
                        thermostat.targetTemperature(), Diagnostics::encoderSteps(),
                        memory.freeHeap, memory.minFreeHeap, memory.largestBlock, memory.stackMin);
        Diagnostics::log("net: active=%u tcp=%" PRIu32 " rejected=%" PRIu32 " timeouts=%" PRIu32
                        " accept_errors=%" PRIu32 " accept_errno=%d starts=%" PRIu32
                        " udp=%" PRIu32 " max_loop=%" PRIu32 "us max_net=%" PRIu32 "us\n",
                        unsigned(activeClients()), tcpRequests_, tcpRejected_, tcpTimeouts_,
                        acceptErrors_, lastAcceptErrno_, serviceStarts_, udpPackets_, maxLoopUs_, maxNetworkUs_);
    }
}

void Network::recordLoopTime(uint32_t microseconds) { updateMaximum(microseconds, maxLoopUs_); }
void Network::recordNetworkTime(uint32_t microseconds) {
    lastNetworkUs_ = microseconds;
    updateMaximum(microseconds, maxNetworkUs_);
}
size_t Network::activeClients() const {
    size_t active = 0;
    for (const auto& client : clients_) if (client.fd >= 0) ++active;
    return active;
}

size_t Network::statusJson(const Thermostat& thermostat, char* buffer, size_t capacity) const {
    const auto memory = Diagnostics::memory();
    const auto& web = Diagnostics::web;
    const int n = snprintf(buffer, capacity,
        "{\"device_name\":\"%s\",\"firmware_version\":\"%s\","
        "\"current_temperature\":%.1f,\"target_temperature\":%.1f,"
        "\"heating_state\":\"%s\",\"uptime_s\":%" PRIu64 ",\"wifi_connected\":%s,"
        "\"free_heap_bytes\":%" PRIu32 ",\"tcp_connections\":%" PRIu32 ","
        "\"tcp_requests\":%" PRIu32 ",\"tcp_responses\":%" PRIu32 ",\"tcp_rejected\":%" PRIu32 ","
        "\"udp_packets\":%" PRIu32 ",\"udp_responses\":%" PRIu32 ",\"udp_truncated\":%" PRIu32 ","
        "\"network_errors\":%" PRIu32 ",\"last_http_response_us\":%" PRIu32 ","
        "\"max_http_response_us\":%" PRIu32 ",\"last_udp_processing_us\":%" PRIu32 ","
        "\"max_udp_processing_us\":%" PRIu32 ",\"max_loop_us\":%" PRIu32 ","
        "\"boot_id\":\"%s\",\"reset_reason\":\"%s\",\"reset_reason_code\":%d,"
        "\"min_free_heap_bytes\":%" PRIu32 ",\"largest_free_block_bytes\":%" PRIu32 ","
        "\"loop_stack_min_bytes\":%" PRIu32 ",\"encoder_steps\":%" PRId64 ","
        "\"target_changes\":%" PRIu32 ",\"tcp_active\":%u,\"tcp_timeouts\":%" PRIu32 ","
        "\"tcp_accept_errors\":%" PRIu32 ",\"last_accept_errno\":%d,\"service_starts\":%" PRIu32 ","
        "\"last_network_us\":%" PRIu32 ",\"max_network_us\":%" PRIu32 ","
        "\"wifi_rssi_dbm\":%d,\"wifi_disconnects\":%u,\"wifi_last_reason\":%u,\"wifi_retries\":%u,"
        "\"web_starts\":%u,\"web_requests\":%u,\"web_reused\":%u,\"web_active_ms\":%u,\"web_slow\":%u,"
        "\"web_max_ms\":%u,\"web_timeouts\":%u,\"web_errors\":%u}",
        Config::DEVICE_NAME, Config::FIRMWARE_VERSION,
        thermostat.currentTemperature(), thermostat.targetTemperature(), thermostat.heatingState(),
        static_cast<uint64_t>(esp_timer_get_time()) / 1000000, connected_ ? "true" : "false",
        memory.freeHeap, tcpConnections_, tcpRequests_, tcpResponses_, tcpRejected_,
        udpPackets_, udpResponses_, udpTruncated_, networkErrors_, lastHttpResponseUs_,
        maxHttpResponseUs_, lastUdpProcessingUs_, maxUdpProcessingUs_, maxLoopUs_,
        Diagnostics::bootId(), Diagnostics::resetReason(), Diagnostics::resetReasonCode(),
        memory.minFreeHeap, memory.largestBlock, memory.stackMin,
        Diagnostics::encoderSteps(), Diagnostics::targetChanges(), unsigned(activeClients()),
        tcpTimeouts_, acceptErrors_, lastAcceptErrno_, serviceStarts_, lastNetworkUs_, maxNetworkUs_,
        int(rssi_), unsigned(disconnects_), unsigned(lastReason_), unsigned(retries_),
        unsigned(web.starts.load()), unsigned(web.requests.load()), unsigned(web.reused.load()), unsigned(web.activeMs()),
        unsigned(web.slow.load()), unsigned(web.maxMs.load()), unsigned(web.timeouts.load()),
        unsigned(web.errors.load()));
    if (n < 0 || static_cast<size_t>(n) >= capacity) return 0;
    return static_cast<size_t>(n);
}

void Network::respond(HttpClient& client, int code, const char* reason,
                      const char* contentType, const char* body) {
    if (!client.requestReadyUs) client.requestReadyUs = esp_timer_get_time();
    const int n = snprintf(client.response, sizeof(client.response),
        "HTTP/1.1 %d %s\r\nContent-Type: %s\r\nContent-Length: %u\r\n"
        "Connection: close\r\nCache-Control: no-store\r\n%s\r\n%s",
        code, reason, contentType, static_cast<unsigned>(strlen(body)),
        code == 405 ? "Allow: GET\r\n" : "", body);
    if (n < 0 || static_cast<size_t>(n) >= sizeof(client.response)) {
        ++networkErrors_;
        closeClient(client);
        return;
    }
    client.responseLength = static_cast<size_t>(n);
    client.sent = 0;
}

void Network::handleRequest(HttpClient& client, const Thermostat& thermostat) {
    ++tcpRequests_;
    client.requestReadyUs = esp_timer_get_time();
    if (FaultSimulation::active()) {
        respond(client, 503, "Service Unavailable", "text/plain", "Service unavailable\n");
        return;
    }
    char method[8], path[96], version[16], extra;
    char* lineEnd = strstr(client.request, "\r\n");
    if (!lineEnd) {
        respond(client, 400, "Bad Request", "text/plain", "Bad request\n");
        return;
    }
    *lineEnd = '\0';
    if (sscanf(client.request, "%7s %95s %15s %c", method, path, version, &extra) != 3 ||
        (strcmp(version, "HTTP/1.1") != 0 && strcmp(version, "HTTP/1.0") != 0)) {
        respond(client, 400, "Bad Request", "text/plain", "Bad request\n");
        return;
    }
    if (strcmp(method, "GET") != 0) {
        respond(client, 405, "Method Not Allowed", "text/plain", "Use GET\n");
        return;
    }
    char* query = strchr(path, '?');
    if (query) *query = '\0';
    if (strcmp(path, "/health") == 0) {
        respond(client, 200, "OK", "text/plain; charset=utf-8", "OK\n");
    } else if (strcmp(path, "/status") == 0) {
        char json[Config::STATUS_JSON_BYTES];
        if (statusJson(thermostat, json, sizeof(json)))
            respond(client, 200, "OK", "application/json", json);
        else respond(client, 500, "Internal Server Error", "text/plain", "Status buffer too small\n");
    } else if (strcmp(path, "/") == 0) {
        char html[1024];
        const int n = snprintf(html, sizeof(html),
            "<!doctype html><html lang=\"en\"><meta charset=\"utf-8\">"
            "<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">"
            "<title>%s</title><style>body{background:#101418;color:#eef2f5;"
            "font:18px system-ui;max-width:38em;margin:8vh auto;padding:24px}"
            "strong{color:#ff9933}a{color:#74c9f0}</style><h1>%s</h1>"
            "<p>Firmware %s</p><p>Target <strong>%.1f &deg;C</strong> / "
            "room %.1f &deg;C (simulated)</p><p>%s</p><p>Uptime: %" PRIu64
            " s / Wi-Fi connected</p><p><a href=\"/status\">JSON status</a> | "
            "<a href=\"/health\">Health</a></p><p>Local lab reference device; no heater attached.</p></html>",
            Config::DEVICE_NAME, Config::DEVICE_NAME, Config::FIRMWARE_VERSION,
            thermostat.targetTemperature(), thermostat.currentTemperature(), thermostat.heatingState(),
            static_cast<uint64_t>(esp_timer_get_time()) / 1000000);
        if (n < 0 || static_cast<size_t>(n) >= sizeof(html))
            respond(client, 500, "Internal Server Error", "text/plain", "Page buffer too small\n");
        else respond(client, 200, "OK", "text/html; charset=utf-8", html);
    } else respond(client, 404, "Not Found", "text/plain", "Not found\n");
}

void Network::pollHttp(const Thermostat& thermostat, uint32_t nowMs, uint32_t startedUs) {
    if (httpSocket_ < 0) return;
    // Reclaim expired slots BEFORE accepting a new client.
    for (auto& client : clients_) {
        if (client.fd < 0) continue;
        const uint32_t idleLimit = client.received == 0 ? Config::HTTP_FIRST_BYTE_TIMEOUT_MS :
                                                        Config::HTTP_IDLE_TIMEOUT_MS;
        if (uint32_t(nowMs - client.lastActivityMs) >= idleLimit ||
            uint32_t(nowMs - client.acceptedMs) >= Config::HTTP_TOTAL_TIMEOUT_MS) {
            ++tcpTimeouts_;
            closeClient(client);
        }
    }
    if (budgetUsed(startedUs)) return;
    // At most one accept and one bounded read/write per client in each loop.
    if (acceptBackoff_ && uint32_t(nowMs - lastAcceptErrorMs_) >= Config::HTTP_ACCEPT_BACKOFF_MS)
        acceptBackoff_ = false;
    const int fd = acceptBackoff_ ? -1 : accept(httpSocket_, nullptr, nullptr);
    if (fd >= 0) {
        ++tcpConnections_;
        HttpClient* slot = nullptr;
        for (auto& client : clients_) if (client.fd < 0) { slot = &client; break; }
        // Configure even rejected sockets before closing them under load.
        // Preserve the pacing of the 256-byte diagnostic writes, even when
        // the previous segment has not yet been acknowledged.
        const int noDelay = 1;
        if (!configureTcp(fd) || !slot ||
            setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &noDelay, sizeof(noDelay)) != 0) {
            ++tcpRejected_;
            close(fd);
        } else {
            slot->fd = fd;
            slot->acceptedMs = slot->lastActivityMs = nowMs;
        }
    } else if (!acceptBackoff_ && !wouldBlock()) {
        lastAcceptErrno_ = errno;
        ++acceptErrors_;
        ++networkErrors_;
        lastAcceptErrorMs_ = nowMs;
        acceptBackoff_ = true;
        // A per-connection abort or temporary resource shortage does not
        // invalidate the listener. Only rebuild a genuinely invalid socket.
        if (invalidSocket(lastAcceptErrno_)) {
            close(httpSocket_);
            httpSocket_ = -1;
        }
    }
    const size_t firstClient = nextClient_;
    nextClient_ = (nextClient_ + 1) % Config::HTTP_CLIENTS;
    for (size_t offset = 0; offset < Config::HTTP_CLIENTS && !budgetUsed(startedUs); ++offset) {
        auto& client = clients_[(firstClient + offset) % Config::HTTP_CLIENTS];
        if (client.fd < 0) continue;
        if (client.responseLength) {
            size_t bytes = client.responseLength - client.sent;
            if (bytes > Config::HTTP_IO_BYTES_PER_TICK) bytes = Config::HTTP_IO_BYTES_PER_TICK;
            const int n = send(client.fd, client.response + client.sent, bytes, MSG_NOSIGNAL);
            if (n > 0) {
                client.sent += n;
                client.lastActivityMs = nowMs;
                if (client.sent == client.responseLength) {
                    ++tcpResponses_;
                    lastHttpResponseUs_ = elapsedUs(client.requestReadyUs);
                    updateMaximum(lastHttpResponseUs_, maxHttpResponseUs_);
                    closeClient(client);
                }
            } else if (n == 0 || !wouldBlock()) closeClient(client);
            continue;
        }
        size_t bytes = sizeof(client.request) - 1 - client.received;
        if (bytes > Config::HTTP_IO_BYTES_PER_TICK) bytes = Config::HTTP_IO_BYTES_PER_TICK;
        const int n = recv(client.fd, client.request + client.received, bytes, 0);
        if (n == 0) { closeClient(client); continue; }
        if (n < 0) {
            if (!wouldBlock()) closeClient(client);
            continue;
        }
        const bool binary = memchr(client.request + client.received, '\0', n) != nullptr;
        client.received += n;
        client.request[client.received] = '\0';
        client.lastActivityMs = nowMs;
        if (binary) {
            ++tcpRequests_;
            respond(client, 400, "Bad Request", "text/plain", "Bad request\n");
        } else if (strstr(client.request, "\r\n\r\n")) handleRequest(client, thermostat);
        else if (client.received == sizeof(client.request) - 1) {
            ++tcpRequests_;
            respond(client, 431, "Request Header Fields Too Large", "text/plain", "Header too large\n");
        }
    }
}

void Network::pollUdp(const Thermostat& thermostat, uint32_t startedUs) {
    if (udpSocket_ < 0) return;
    for (size_t packet = 0; packet < Config::UDP_PACKETS_PER_TICK && !budgetUsed(startedUs); ++packet) {
        // One extra byte detects inputs exceeding the configured receive limit.
        uint8_t input[Config::UDP_RX_BYTES + 1];
        sockaddr_in peer{};
        socklen_t peerLength = sizeof(peer);
        const int n = recvfrom(udpSocket_, input, sizeof(input), 0,
                               reinterpret_cast<sockaddr*>(&peer), &peerLength);
        if (n < 0) {
            if (!wouldBlock()) {
                ++networkErrors_;
                if (invalidSocket(errno)) {
                    close(udpSocket_);
                    udpSocket_ = -1;
                }
            }
            return;
        }
        const uint64_t started = esp_timer_get_time();
        ++udpPackets_;
        ++pendingUdpLogs_;
        lastUdpPeer_ = peer.sin_addr.s_addr;
        lastUdpPort_ = ntohs(peer.sin_port);
        lastUdpBytes_ = n; // Capped receive length, not original length for huge packets.
        const uint32_t hostIp = ntohl(peer.sin_addr.s_addr);
        if (hostIp == 0 || hostIp >= 0xE0000000u || peer.sin_port == 0) continue;

        char output[Config::STATUS_JSON_BYTES];
        size_t length = 0;
        size_t commandLength = static_cast<size_t>(n);
        // Only CR/LF suffixes are ignored; binary echoes use their original bytes.
        while (commandLength && (input[commandLength - 1] == '\r' || input[commandLength - 1] == '\n'))
            --commandLength;
        if (static_cast<size_t>(n) > Config::UDP_RX_BYTES) {
            ++udpTruncated_;
            memcpy(output, "TOO_LARGE\n", 10);
            length = 10;
        } else if (n == 0) {
            memcpy(output, "SEPP UDP OK\n", 12);
            length = 12;
        } else if (commandLength == 4 && memcmp(input, "PING", 4) == 0) {
            memcpy(output, "PONG\n", 5);
            length = 5;
        } else if (commandLength == 6 && memcmp(input, "STATUS", 6) == 0) {
            length = statusJson(thermostat, output, sizeof(output));
            if (!length) {
                memcpy(output, "STATUS_ERROR\n", 13);
                length = 13;
            }
        } else {
            memcpy(output, "ECHO ", 5);
            const size_t echoBytes = static_cast<size_t>(n) < Config::UDP_ECHO_BYTES ? n : Config::UDP_ECHO_BYTES;
            memcpy(output + 5, input, echoBytes);
            length = 5 + echoBytes;
        }
        // Replies go only to this sender, never to broadcast/multicast addresses.
        const int sent = sendto(udpSocket_, output, length, 0,
                                reinterpret_cast<sockaddr*>(&peer), peerLength);
        if (sent == static_cast<int>(length)) ++udpResponses_;
        else ++networkErrors_;
        lastUdpProcessingUs_ = elapsedUs(started);
        updateMaximum(lastUdpProcessingUs_, maxUdpProcessingUs_);
    }
}
