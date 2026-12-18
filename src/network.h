#pragma once

#include "config.h"
#include <stdint.h>

class Thermostat;

class Network {
public:
    void begin();
    void update(const Thermostat& thermostat, uint32_t nowMs);
    uint32_t linkId() const { return connected_ ? linkId_ : 0; }
    bool connected() const { return connected_; }
    void recordLoopTime(uint32_t microseconds);
    void recordNetworkTime(uint32_t microseconds);

private:
    struct HttpClient {
        int fd = -1;
        char request[Config::HTTP_HEADER_BYTES] = {};
        char response[Config::HTTP_RESPONSE_BYTES] = {};
        size_t received = 0;
        size_t responseLength = 0;
        size_t sent = 0;
        uint32_t acceptedMs = 0;
        uint32_t lastActivityMs = 0;
        uint64_t requestReadyUs = 0;
    };
    HttpClient clients_[Config::HTTP_CLIENTS];
    int httpSocket_ = -1;
    int udpSocket_ = -1;
    bool configured_ = false;
    bool connected_ = false;
    uint32_t localIp_ = 0;
    uint32_t linkId_ = 0;
    uint32_t disconnects_ = 0;
    uint32_t retries_ = 0;
    uint32_t lastWifiRetryMs_ = 0;
    uint32_t retryDelayMs_ = Config::WIFI_RETRY_MS;
    int32_t rssi_ = 0;
    uint8_t lastReason_ = 0;
    uint32_t lastWifiPollMs_ = 0;
    bool wifiPollPending_ = true;
    uint32_t lastAcceptErrorMs_ = 0;
    bool acceptBackoff_ = false;
    size_t nextClient_ = 0;
    bool udpFirst_ = false;
    uint32_t lastServiceRetryMs_ = 0;
    uint32_t lastUdpLogMs_ = 0;
    uint32_t lastDiagnosticsMs_ = 0;
    uint32_t pendingUdpLogs_ = 0;
    uint32_t lastUdpPeer_ = 0;
    uint16_t lastUdpPort_ = 0;
    size_t lastUdpBytes_ = 0;
    uint32_t tcpConnections_ = 0;
    uint32_t tcpRequests_ = 0;
    uint32_t tcpResponses_ = 0;
    uint32_t tcpRejected_ = 0;
    uint32_t tcpTimeouts_ = 0;
    uint32_t acceptErrors_ = 0;
    int lastAcceptErrno_ = 0;
    uint32_t serviceStarts_ = 0;
    uint32_t udpPackets_ = 0;
    uint32_t udpResponses_ = 0;
    uint32_t udpTruncated_ = 0;
    uint32_t networkErrors_ = 0;
    uint32_t lastHttpResponseUs_ = 0;
    uint32_t maxHttpResponseUs_ = 0;
    uint32_t lastUdpProcessingUs_ = 0;
    uint32_t maxUdpProcessingUs_ = 0;
    uint32_t maxLoopUs_ = 0;
    uint32_t lastNetworkUs_ = 0;
    uint32_t maxNetworkUs_ = 0;

    void pollWifi(uint32_t nowMs);
    void stopServices();
    void startServices();
    void closeClient(HttpClient& client);
    void pollHttp(const Thermostat& thermostat, uint32_t nowMs, uint32_t startedUs);
    void pollUdp(const Thermostat& thermostat, uint32_t startedUs);
    size_t activeClients() const;
    void handleRequest(HttpClient& client, const Thermostat& thermostat);
    void respond(HttpClient& client, int code, const char* reason,
                 const char* contentType, const char* body);
    size_t statusJson(const Thermostat& thermostat, char* buffer, size_t capacity) const;
};
