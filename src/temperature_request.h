#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string.h>

namespace TemperatureRequest {
constexpr size_t MAX_BYTES = 64;

inline bool parseRevision(const char* text, uint32_t& result) {
    const size_t length = strlen(text);
    if (!length || length > 10) return false;
    uint64_t value = 0;
    for (size_t i = 0; i < length; ++i) {
        if (text[i] < '0' || text[i] > '9') return false;
        value = value * 10 + (text[i] - '0');
    }
    if (value > UINT32_MAX) return false;
    result = uint32_t(value);
    return true;
}

// The API accepts exactly one JSON field with a plain decimal value. Parse
// tenths explicitly so extra precision cannot round onto a valid setpoint.
inline bool parse(const char* body, size_t length, float& value) {
    if (!length || length > MAX_BYTES || memchr(body, '\0', length)) return false;
    char text[MAX_BYTES + 1];
    memcpy(text, body, length);
    text[length] = '\0';
    const char* p = text;
    auto whitespace = [&]() { p += strspn(p, " \t\r\n"); };
    auto digit = [&]() { return *p >= '0' && *p <= '9'; };

    whitespace();
    if (*p++ != '{') return false;
    whitespace();
    constexpr char key[] = "\"targetTemperature\"";
    if (strncmp(p, key, sizeof(key) - 1) != 0) return false;
    p += sizeof(key) - 1;
    whitespace();
    if (*p++ != ':') return false;
    whitespace();
    if (!digit()) return false;
    int whole = *p++ - '0';
    if (whole && digit()) whole = whole * 10 + (*p++ - '0');
    int tenth = 0;
    if (*p == '.') {
        ++p;
        if (!digit()) return false;
        tenth = *p++ - '0';
        while (*p == '0') ++p;
    }
    whitespace();
    if (*p++ != '}') return false;
    whitespace();
    if (*p) return false;
    value = whole + tenth / 10.0f;
    return true;
}
}
