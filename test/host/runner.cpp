#include "Arduino.h"
#include "WiFi.h"
#include "network.h"
#include "web_client.h"
#include "poll_connections.h"
#include "fault_simulation.h"
#include "heating_control.h"
#include "temperature_request.h"
#include "diagnostics.h"
#include "rotary_decoder.h"
#include "thermostat.h"
#include <assert.h>
#include <cmath>
#include <fcntl.h>
#include <iostream>
#include <string>
#include <thread>
#include <unistd.h>

static void checkLogic() {
    Thermostat t;
    t.begin();
    assert(t.targetTemperature() == 20.5f);
    assert(!t.isHeating());
    assert(!t.adjustTarget(0));
    assert(t.adjustTarget(1));
    assert(t.targetTemperature() == 21.0f);
    assert(t.isHeating());
    assert(t.adjustTarget(-1));
    assert(!t.isHeating());
    t.adjustTarget(INT32_MIN);
    assert(t.targetTemperature() == 5.0f);
    assert(!t.adjustTarget(-1));
    for (int step = 0; step < 50; ++step) {
        assert(t.adjustTarget(1));
        const float target = t.targetTemperature();
        assert(target >= 5.0f && target <= 30.0f);
        assert(std::fabs(target * 2 - std::round(target * 2)) < 0.0001f);
        assert(t.isHeating() == (target > 20.5f));
    }
    assert(t.targetTemperature() == 30.0f);
    assert(!t.adjustTarget(1));
    t.adjustTarget(-1);
    assert(t.targetTemperature() == 29.5f); // No overshoot retained at the limit.
    t.adjustTarget(INT32_MAX);
    assert(t.targetTemperature() == 30.0f);
    t.adjustTarget(INT32_MIN);
    assert(t.targetTemperature() == 5.0f);
    t.adjustTarget(1);
    assert(t.targetTemperature() == 5.5f);
}

static int feed(RotaryDecoder& decoder, uint8_t state) {
    return decoder.update((state & 2) != 0, (state & 1) != 0);
}

static void checkEncoder() {
    const uint8_t cycle[] = {3, 1, 0, 2};
    // Both directions from any initial electrical phase, with and without
    // contact bounce on every transition; one detent must remain one step.
    for (int start = 0; start < 4; ++start) {
        for (int direction : {-1, 1}) {
            for (bool bounce : {false, true}) {
                RotaryDecoder decoder;
                decoder.begin((cycle[start] & 2) != 0, (cycle[start] & 1) != 0);
                int phase = start;
                int steps = 0;
                for (int edge = 0; edge < 400; ++edge) {
                    const int next = (phase + direction + 4) % 4;
                    if (bounce) {
                        steps += feed(decoder, cycle[next]);
                        steps += feed(decoder, cycle[phase]);
                    }
                    steps += feed(decoder, cycle[next]);
                    assert(feed(decoder, cycle[next]) == 0); // Stable input.
                    phase = next;
                }
                assert(steps == direction * 100);
            }
        }
    }
    RotaryDecoder decoder;
    decoder.begin(true, true);
    for (int i = 0; i < 1000; ++i) {
        assert(feed(decoder, 1) == 0);
        assert(feed(decoder, 3) == 0); // Single contact chatter cannot turn.
    }
    // Reversing a partial turn must cancel it without changing temperature.
    for (uint8_t state : {1, 0, 1, 3}) assert(feed(decoder, state) == 0);
    // Simultaneous changes are ambiguous: drop the partial movement, recover.
    assert(feed(decoder, 1) == 0);
    assert(feed(decoder, 2) == 0);
    for (uint8_t state : {3, 1, 0}) assert(feed(decoder, state) == 0);
    assert(feed(decoder, 2) == 1);

    RotaryDecoder halfStep(2);
    halfStep.begin(true, true);
    assert(feed(halfStep, 1) == 0);
    assert(feed(halfStep, 0) == 1);
    assert(feed(halfStep, 2) == 0);
    assert(feed(halfStep, 3) == 1);
    assert(feed(halfStep, 2) == 0);
    assert(feed(halfStep, 0) == -1);

    // The production decoder's output must actually change the thermostat.
    Thermostat thermostat;
    thermostat.begin();
    decoder.begin(true, true);
    for (uint8_t state : {1, 0, 2, 3}) thermostat.adjustTarget(feed(decoder, state));
    assert(thermostat.targetTemperature() == 21.0f);
    for (uint8_t state : {2, 0, 1, 3}) thermostat.adjustTarget(feed(decoder, state));
    assert(thermostat.targetTemperature() == 20.5f);
}

static void checkControl() {
    HeatingControl control;
    control.begin();
    Thermostat confirmed;
    auto submit = [&](const std::string& body) {
        float value;
        return TemperatureRequest::parse(body.data(), body.size(), value) &&
               control.setTarget(value, confirmed) == HeatingControl::Result::Applied;
    };
    assert(submit(" { \"targetTemperature\" : 24.50 }\n"));
    assert(confirmed.isHeating() && confirmed.targetTemperature() == 24.5f);
    assert(control.applySteps(-1).targetTemperature() == 24.0f);
    for (const char* value : {"", "4.5", "30.5", "21.4", "20.500000001", "-1", "05",
                              "20.", "22x", "2e1", "null", "true", "\"22\"", "NaN", "Infinity",
                              "20,\"other\":2", "20,\"targetTemperature\":21"}) {
        assert(!submit(std::string("{\"targetTemperature\":") + value + "}"));
    }
    const std::string valid = R"({"targetTemperature":5})";
    assert(!submit(valid + std::string(1, '\0')));
    assert(!submit(valid + "x"));
    assert(!submit(valid + std::string(64, ' ')));
    assert(!submit("{}"));
    assert(control.setTarget(NAN, confirmed) == HeatingControl::Result::Invalid);
    assert(control.setTarget(INFINITY, confirmed) == HeatingControl::Result::Invalid);
    assert(control.snapshot().targetTemperature() == 24.0f);
    assert(submit(valid) && !confirmed.isHeating());
    assert(submit(R"({"targetTemperature":30.0})"));
    assert(control.snapshot().targetTemperature() == 30.0f);
}

static void checkStaleRequests() {
    using Result = HeatingControl::Result;
    uint32_t rev;
    assert(TemperatureRequest::parseRevision("4294967295", rev) && rev == UINT32_MAX);
    for (auto invalid : {"", "4294967296", "-1", "1.5", "23a", " 3", "10000000000"})
        assert(!TemperatureRequest::parseRevision(invalid, rev));
    HeatingControl control;
    control.begin(UINT32_MAX);
    Thermostat confirmed;
    assert(control.setTarget(21, confirmed, &rev) == Result::Applied);
    assert(confirmed.revision() == 0);
    // Loss of the reply can cause a transport retry even for a single UI tap.
    assert(control.setTarget(21, confirmed, &rev) == Result::Conflict);
    assert(confirmed.revision() == 0);
    control.applySteps(1);
    assert(control.setTarget(21, confirmed, &rev) == Result::Conflict);
    assert(confirmed.targetTemperature() == 21.5f && confirmed.revision() == 1);
    rev = 1;
    assert(control.setTarget(21.5, confirmed, &rev) == Result::Applied);
    assert(confirmed.revision() == 1);
    assert(control.setTarget(22, confirmed, &rev) == Result::Applied);
    assert(confirmed.revision() == 2);
}

static void checkSimulation() {
    assert(!FaultSimulation::active());
    Serial.input = "prefixFAULT_ON\nFAULT_ONX\nFAULT_";
    const uint32_t start = UINT32_MAX - 1000;
    FaultSimulation::poll(start);
    assert(!FaultSimulation::active());
    Serial.input = "ON\r\n";
    FaultSimulation::poll(start);
    assert(FaultSimulation::active());
    FaultSimulation::poll(start + 14999);
    assert(FaultSimulation::active());
    FaultSimulation::poll(start + 15000);
    assert(!FaultSimulation::active());
    Serial.input = "FAULT_ON\nFAULT_OFF\n";
    FaultSimulation::poll(0);
    assert(!FaultSimulation::active());
}

static void checkReconnect() {
    Thermostat state;
    state.begin();
    Network network;
    network.begin();
    assert(!WiFi.sleep);
    assert(!Config::WIFI_USE_20_MHZ || WiFi.width == WIFI_BW20);
    // Stay offline for this test so the parent test server keeps its ports.
    WiFi.disconnect();
    const uint32_t start = millis();
    for (uint32_t t = 0; t <= 96000; t += 250) {
        network.update(state, start + t);
        int expected = (t >= 5000) + (t >= 15000) + (t >= 35000) + (t >= 65000) + (t >= 95000);
        assert(WiFi.attempts == expected);
    }
}

static void checkPollConnections() {
    PollConnections pool;
    const uint32_t start = UINT32_MAX - 100;
    int pairs[3][2];
    for (auto& pair : pairs) assert(socketpair(AF_UNIX, SOCK_STREAM, 0, pair) == 0);
    NetworkClient a(pairs[0][0]), b(pairs[1][0]), c(pairs[2][0]);
    assert(pool.park(a, start) && a.fd() == -1);
    assert(pool.park(b, start) && b.fd() == -1);
    assert(!pool.hasSpace() && !pool.park(c, start) && c.fd() == pairs[2][0]);
    assert(pool.takeReady(start + 300).fd() == -1);

    // One idle browser must not prevent a second one from polling.
    const std::string json = R"({"currentTemperature":20.5,"targetTemperature":30.0,"heating":false,"uptime":18446744073709,"min":5.0,"max":30.0,"step":0.5,"rev":4294967295})";
    const std::string expected = "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: " +
        std::to_string(json.size()) + "\r\nCache-Control: no-store\r\n\r\n" + json;
    char buffer[Config::WEB_WRITE_BYTES];
    assert(!formatPollResponse(buffer, 64, json.c_str(), json.size()));
    const auto length = formatPollResponse(buffer, sizeof(buffer), json.c_str(), json.size());
    assert(length == expected.size() && expected == buffer);
    for (unsigned i = 0; i < 500; ++i) {
        const auto now = start + i * 2;
        assert(write(pairs[1][1], "G", 1) == 1);
        auto ready = pool.takeReady(now);
        assert(ready.fd() == pairs[1][0]);
        WebClient active;
        active.attach(ready);
        uint8_t input;
        assert(active.read(&input, 1) == 1 && input == 'G');
        assert(active.write(reinterpret_cast<uint8_t*>(buffer), length) == length);
        assert(pool.park(active, now) && active.fd() == -1);
        std::string reply(length, '\0');
        assert(recv(pairs[1][1], reply.data(), length, MSG_WAITALL) == ssize_t(length));
        assert(reply == expected);
    }
    assert(pool.takeReady(start + Config::WEB_POLL_IDLE_MS).fd() < 0);
    assert(read(pairs[0][1], buffer, 1) == 0);
    assert(pool.park(c, start + Config::WEB_POLL_IDLE_MS));
    close(pairs[1][1]);
    assert(pool.takeReady(start + Config::WEB_POLL_IDLE_MS + 1).fd() < 0);
    assert(pool.hasSpace());
    pool.clear();
    assert(read(pairs[2][1], buffer, 1) == 0);
    close(pairs[0][1]);
    close(pairs[2][1]);
}

static void checkWebClient() {
    int pair[2];
    assert(socketpair(AF_UNIX, SOCK_STREAM, 0, pair) == 0);
    WebClient client;
    client.attach(NetworkClient(pair[0]));
    char buffer[16]{};
    assert(write(pair[1], "test", 4) == 4);
    assert(client.readBytes(buffer, 4) == 4 && !strcmp(buffer, "test"));
    const uint8_t data[] = {42, 0, 3};
    assert(client.write(data, sizeof(data)) == sizeof(data));
    assert(read(pair[1], buffer, sizeof(buffer)) == 3 && !memcmp(buffer, data, 3));

    // Verify a complete multi-write transfer, including embedded zeros
    // and a final partial write, for both sizes of the embedded page.
    for (size_t length : {3510, 8670}) {
        std::string source(length, '\0'), received(length, '\0');
        for (size_t i = 0; i < length; ++i) source[i] = char(i);
        assert(client.write(reinterpret_cast<const uint8_t*>(source.data()), length) == length);
        assert(recv(pair[1], received.data(), length, MSG_WAITALL) == ssize_t(length));
        assert(source == received);
    }

    // Start near the deadline, including an unsigned millis() wrap.
    client.started = millis() - (Config::WEB_CLIENT_MS - 25);
    assert(client.readBytes(buffer, 1) == 0 && client.timedOut);
    assert(client.age() < Config::WEB_CLIENT_MS + 250);
    client.attach(NetworkClient(pair[0]));
    assert(!client.timedOut && !client.failed);
    const int small = 1024;
    assert(setsockopt(pair[0], SOL_SOCKET, SO_SNDBUF, &small, sizeof(small)) == 0);
    const uint8_t block[16384]{};
    client.started = millis() - (Config::WEB_CLIENT_MS - 25);
    assert(client.write(block, sizeof(block)) < sizeof(block));
    assert(client.timedOut && client.age() < Config::WEB_CLIENT_MS + 250);
    close(pair[0]);
    close(pair[1]);
}

int main(int argc, char** argv) {
    if (argc > 1 && std::string(argv[1]) == "--poll-only") {
        checkPollConnections();
        return 0;
    }
    checkLogic();
    checkStaleRequests();
    checkControl();
    checkSimulation();
    checkEncoder();
    if (argc > 1) {
        checkReconnect();
        checkWebClient();
        return 0;
    }
    Diagnostics::begin();
    Thermostat thermostat;
    thermostat.begin();
    thermostat.adjustTarget(1);
    Network network;
    network.begin();
    network.update(thermostat, millis());
    std::cout << "READY" << std::endl;
    fcntl(STDIN_FILENO, F_SETFL, O_NONBLOCK);
    while (true) {
        char command;
        const bool received = read(STDIN_FILENO, &command, 1) == 1;
        if (received) {
            if (command == 'q') return 0;
            if (command == 'f') Serial.input = "FAULT_ON\n";
            if (command == 'r') Serial.input = "FAULT_OFF\n";
            if (command == '+') thermostat.adjustTarget(1);
            if (command == '-') thermostat.adjustTarget(-1);
            if (command == '0') WiFi.disconnect();
            if (command == 'b') { WiFi.disconnect(); WiFi.online = true; }
            if (command == '1') WiFi.online = true;
        }
        FaultSimulation::poll(millis());
        const uint32_t started = hostTimeUs();
        network.update(thermostat, millis());
        network.recordNetworkTime(static_cast<uint32_t>(hostTimeUs()) - started);
        network.recordLoopTime(static_cast<uint32_t>(hostTimeUs()) - started);
        if (received) std::cout << "ACK" << std::endl;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}
