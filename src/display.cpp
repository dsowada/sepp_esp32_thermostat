#include "display.h"
#include "config.h"
#include "thermostat.h"

#if SEPP_DISPLAY_ENABLED
#include <Adafruit_GC9A01A.h>
#include <Fonts/FreeSansBold24pt7b.h>
#include <SPI.h>
#include <math.h>

namespace {
Adafruit_GC9A01A tft(&SPI, Config::TFT_DC, Config::TFT_CS, Config::TFT_RST);
// Widget buffers avoid erase/redraw flicker without a full-frame allocation.
GFXcanvas16 center(172, 96);
GFXcanvas16 wifi(112, 16);
constexpr uint16_t BG = 0x0841;
constexpr uint16_t FG = 0xEF7D;
constexpr uint16_t MUTED = 0x8C71;
constexpr uint16_t TRACK = 0x2104;
constexpr uint16_t ORANGE = 0xFC40;
constexpr uint16_t BLUE = 0x4D7F;
constexpr int RING_SEGMENTS = 51;
bool ready = false;
bool first = true;
float previousTarget = -1.0f;
bool previousHeating = false;
bool previousWifi = false;
uint32_t lastDrawMs = 0;

void centered(Adafruit_GFX& canvas, const char* text, int y, uint16_t color) {
    int16_t x1, y1;
    uint16_t w, h;
    canvas.getTextBounds(text, 0, y, &x1, &y1, &w, &h);
    canvas.setTextColor(color);
    canvas.setCursor((canvas.width() - w) / 2 - x1, y);
    canvas.print(text);
}

void ringSegment(int index, uint16_t color) {
    const float angle = (135.0f + index * 270.0f / (RING_SEGMENTS - 1)) *
                        3.14159265f / 180.0f;
    const int x = 120 + lroundf(cosf(angle) * 109);
    const int y = 120 + lroundf(sinf(angle) * 109);
    tft.fillCircle(x, y, 3, color);
}
} // namespace

void Display::begin() {
    static_assert(Config::TFT_WIDTH == 240 && Config::TFT_HEIGHT == 240,
                  "Adapt the GC9A01A UI layout for other dimensions");
    if (Config::TFT_BL >= 0) {
        pinMode(Config::TFT_BL, OUTPUT);
        digitalWrite(Config::TFT_BL, !Config::TFT_BL_ACTIVE_HIGH);
    }
    if (!center.getBuffer() || !wifi.getBuffer()) {
        Serial.println("Display buffers unavailable; continuing headless.");
        return;
    }
    SPI.begin(Config::TFT_SCLK, -1, Config::TFT_MOSI, Config::TFT_CS);
    tft.begin(Config::TFT_SPI_HZ);
    tft.setRotation(Config::TFT_ROTATION);
    tft.setTextWrap(false);
    center.setTextWrap(false);
    wifi.setTextWrap(false);
    tft.fillScreen(BG); // Only once, at startup.
    tft.setTextSize(1);
    centered(tft, "SEPP / THERMOSTAT", 36, MUTED);
    char room[32];
    snprintf(room, sizeof(room), "ROOM %.1f C  /  SIM", Config::ROOM_TEMPERATURE_C);
    centered(tft, room, 182, MUTED);
    centered(tft, "5 C             30 C", 204, MUTED);
    if (Config::TFT_BL >= 0) digitalWrite(Config::TFT_BL, Config::TFT_BL_ACTIVE_HIGH);
    ready = true;
}

void Display::update(const Thermostat& thermostat, bool wifiConnected, uint32_t nowMs) {
    if (!ready || (!first && uint32_t(nowMs - lastDrawMs) < Config::DISPLAY_INTERVAL_MS)) return;
    const float target = thermostat.targetTemperature();
    const bool heating = thermostat.isHeating();
    const uint16_t accent = heating ? ORANGE : BLUE;
    if (first || target != previousTarget || heating != previousHeating) {
        const int active = lroundf((target - Config::MIN_TARGET_C) /
            (Config::MAX_TARGET_C - Config::MIN_TARGET_C) * (RING_SEGMENTS - 1));
        const int oldActive = lroundf((previousTarget - Config::MIN_TARGET_C) /
            (Config::MAX_TARGET_C - Config::MIN_TARGET_C) * (RING_SEGMENTS - 1));
        for (int i = 0; i < RING_SEGMENTS; ++i) {
            if (first || heating != previousHeating || (i <= active) != (i <= oldActive))
                ringSegment(i, i <= active ? accent : TRACK);
        }
        center.fillScreen(BG);
        center.setFont(&FreeSansBold24pt7b);
        char value[12];
        snprintf(value, sizeof(value), "%.1f", target);
        centered(center, value, 48, FG);
        center.setFont(nullptr);
        center.drawCircle(78, 60, 2, MUTED);
        center.setCursor(84, 58);
        center.setTextColor(MUTED);
        center.print("C");
        centered(center, thermostat.heatingState(), 80, accent);
        tft.drawRGBBitmap(34, 75, center.getBuffer(), center.width(), center.height());
    }
    if (first || wifiConnected != previousWifi) {
        wifi.fillScreen(BG);
        centered(wifi, wifiConnected ? "WIFI CONNECTED" : "WIFI OFFLINE", 4,
                 wifiConnected ? BLUE : MUTED);
        tft.drawRGBBitmap(64, 54, wifi.getBuffer(), wifi.width(), wifi.height());
    }
    previousTarget = target;
    previousHeating = heating;
    previousWifi = wifiConnected;
    lastDrawMs = nowMs;
    first = false;
}
#else
void Display::begin() {}
void Display::update(const Thermostat&, bool, uint32_t) {}
#endif
