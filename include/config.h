#pragma once

#include <stddef.h>
#include <stdint.h>

// Display laut Modulaufdruck: 1,28-Zoll TFT Ver1.0, Controller GC9A01.
// Verwendeter Treiber: Adafruit_GC9A01A; Layout fuer 240 x 240 Pixel.
// Anschluss ueber SPI; die Modulbeschriftung SDA/SCL bezeichnet hier MOSI/SCLK.
// Set to 0 via build_flags = -DSEPP_DISPLAY_ENABLED=0 for headless operation.
#ifndef SEPP_DISPLAY_ENABLED
#define SEPP_DISPLAY_ENABLED 1
#endif

namespace Config {
constexpr char DEVICE_NAME[] = "SEPP-SmartThermostat";
constexpr char FIRMWARE_VERSION[] = "0.3.2";
constexpr char WIFI_HOSTNAME[] = "sepp-smartthermostat";
constexpr uint32_t SERIAL_BAUD = 115200;

// Provisional wiring: GPIO numbers, not connector positions. 3.3 V logic only.

// Drehgeber mit Taster (Anschluesse CLK, DT, SW):
// Dein als "Potentiometer" bezeichneter Drehknopf liefert digitale Signale.
// Trage unten die GPIO-Nummern deiner tatsaechlichen Verkabelung ein.
// -1 bedeutet hier: noch kein GPIO zugeordnet.
// CLK: Drehimpuls / Kanal A.
// DT:  Zweiter, zeitlich versetzter Kanal B; zusammen mit CLK ergibt sich
//      die Drehrichtung. CLK und DT sind keine analogen Potentiometerwerte.
// SW:  Drucktaster im Drehknopf; bei ueblichen Modulen beim Druecken mit GND
//      verbunden (LOW = gedrueckt, Auswertung mit Pull-up).
// + / VCC: bei einem fuer 3,3 V geeigneten Modul an 3V3 anschliessen.
// GND / -: an ESP32-GND; gemeinsame Masse mit dem Display.
// Keine 5-V-Signale an ESP32-GPIOs anlegen.
// Fuer die Auswertung mit INPUT_PULLUP GPIOs mit internen Pull-ups
// waehlen; GPIO34-39 haben beim klassischen ESP32 keine internen Pull-ups.
// Pins nicht doppelt belegen, insbesondere nicht mit den TFT-Pins unten.
// CLK und DT werden per Interrupt ausgewertet. SW wird als Eingang mit
// Pull-up initialisiert, hat aktuell aber keine Bedienfunktion (-1 = unbenutzt).
constexpr int ENCODER_CLK_PIN = 17; // Hier GPIO fuer CLK / Kanal A eintragen.
constexpr int ENCODER_DT_PIN = 19;  // Hier GPIO fuer DT / Kanal B eintragen.
constexpr int ENCODER_SW_PIN = 21;  // Hier GPIO fuer SW / Drucktaster eintragen.
constexpr bool ENCODER_REVERSED = false; // true: Drehrichtung umkehren.
// Ueblich: 4 Signalwechsel pro Rastung. Falls erst jede zweite Rastung reagiert,
// auf 2 setzen. Keine zeitliche Sperre: Kontaktprellen wird per Zustandsfolge gefiltert.
constexpr uint8_t ENCODER_TRANSITIONS_PER_STEP = 4;

// GC9A01-Display: GPIOs passend zu deiner Verkabelung eintragen.
// VCC: Versorgung gemaess Modul-Datenblatt; GND: gemeinsame ESP32-Masse.
// SDA/SCL sind SPI-Signale, daher hier keine I2C-Pinbelegung verwenden.
constexpr int TFT_MOSI = 23; // Display SDA: serielle Daten vom ESP32 zum Display.
constexpr int TFT_SCLK = 18; // Display SCL: SPI-Takt vom ESP32.
constexpr int TFT_CS = 5;   // Display CS: Chipauswahl, aktiv bei LOW.
constexpr int TFT_DC = 2;   // Display DC: LOW = Befehl, HIGH = Bilddaten/Parameter.
constexpr int TFT_RST = 4;  // Display RST: Reset, aktiv bei LOW.
                            // -1 nur bei separat sichergestelltem Hardware-Reset.
constexpr int TFT_BL = -1;   // Nur fuer einen vorhandenen BL/BLK-Enable-Eingang.
                            // Ohne BL-Anschluss bzw. bei externer Steuerung: -1.
constexpr bool TFT_BL_ACTIVE_HIGH = true;
constexpr uint8_t TFT_ROTATION = 2; // 180 Grad gegenueber der Ausgangsorientierung.
constexpr uint32_t TFT_SPI_HZ = 20000000;
constexpr int TFT_WIDTH = 240;
constexpr int TFT_HEIGHT = 240;
constexpr uint32_t DISPLAY_INTERVAL_MS = 25;

constexpr float MIN_TARGET_C = 5.0f;
constexpr float MAX_TARGET_C = 30.0f;
constexpr float TARGET_STEP_C = 0.5f;
constexpr float INITIAL_TARGET_C = 20.5f; // Solltemperatur nach dem Einschalten.
constexpr float ROOM_TEMPERATURE_C = 20.5f; // Simulation, no sensor/actuator.

constexpr uint16_t WEB_PORT = 80;
constexpr uint32_t WEB_STACK_BYTES = 8192;
constexpr uint32_t FAULT_DURATION_MS = 15000;
constexpr uint16_t HTTP_PORT = 8080; // TCP-Listener fuer HTTP, nach WLAN-Verbindung.
constexpr uint16_t UDP_PORT = 42223; // Antworten auch auf leere/unbekannte Scan-Pakete.
constexpr uint32_t WIFI_RETRY_MS = 5000;
constexpr uint32_t WIFI_RETRY_MAX_MS = 30000;
constexpr bool WIFI_USE_20_MHZ = true;
constexpr size_t WEB_POLL_SLOTS = 2;
constexpr uint32_t WEB_POLL_IDLE_MS = 5000;
constexpr uint32_t WEB_POLL_CHECK_MS = 20;
constexpr size_t WEB_WRITE_BYTES = 256;
constexpr uint32_t WEB_CLIENT_MS = 2500;
constexpr uint32_t WEB_SLOW_MS = 1000;
constexpr uint32_t WIFI_POLL_MS = 250; // Netif-Abfragen nicht in jedem Loop.
constexpr uint32_t SERVICE_RETRY_MS = 2000;
constexpr uint32_t HTTP_ACCEPT_BACKOFF_MS = 100;
constexpr uint32_t TCP_CLOSE_TIMEOUT_MS = 50; // SO_SNDTIMEO begrenzt auch lwIP-FIN-Retry.
constexpr uint32_t NETWORK_BUDGET_US = 2000; // Kooperatives Budget zwischen Socket-Aufrufen.
constexpr uint32_t UDP_LOG_INTERVAL_MS = 1000;
constexpr uint32_t DIAGNOSTICS_INTERVAL_MS = 5000;
constexpr uint32_t TARGET_LOG_INTERVAL_MS = 250;
constexpr size_t SERIAL_TX_BYTES = 768;
constexpr size_t HTTP_CLIENTS = 3;
constexpr size_t HTTP_HEADER_BYTES = 768;
constexpr size_t HTTP_RESPONSE_BYTES = 1792;
constexpr size_t HTTP_IO_BYTES_PER_TICK = 256;
constexpr uint32_t HTTP_IDLE_TIMEOUT_MS = 1500;
constexpr uint32_t HTTP_FIRST_BYTE_TIMEOUT_MS = 500;
constexpr uint32_t HTTP_TOTAL_TIMEOUT_MS = 4000;
constexpr size_t STATUS_JSON_BYTES = 1536; // Inklusive Reset-/Heap-Diagnostik.
constexpr int UDP_SOCKET_RX_BYTES = 4096; // lwIP-UDP-Queue, nicht TCP-Fenstergroesse.
constexpr size_t UDP_RX_BYTES = 128;
constexpr size_t UDP_ECHO_BYTES = 64;
constexpr size_t UDP_PACKETS_PER_TICK = 4;

// Exposed classic ESP32 GPIOs with internal pull-ups; exclude flash GPIO6-11.
constexpr bool encoderGpioValid(int pin) {
    return (pin >= 0 && pin <= 5) || (pin >= 12 && pin <= 19) ||
           (pin >= 21 && pin <= 23) || (pin >= 25 && pin <= 27) ||
           pin == 32 || pin == 33;
}
constexpr bool encoderGpioFree(int pin) {
    return !SEPP_DISPLAY_ENABLED || (pin != TFT_MOSI && pin != TFT_SCLK &&
        pin != TFT_CS && pin != TFT_DC && pin != TFT_RST && pin != TFT_BL);
}
static_assert(encoderGpioValid(ENCODER_CLK_PIN) && encoderGpioValid(ENCODER_DT_PIN),
              "CLK and DT require ESP32 GPIOs with internal pull-ups");
static_assert(ENCODER_SW_PIN == -1 || encoderGpioValid(ENCODER_SW_PIN),
              "SW requires a GPIO with an internal pull-up, or -1");
static_assert(ENCODER_CLK_PIN != ENCODER_DT_PIN && ENCODER_CLK_PIN != ENCODER_SW_PIN &&
              ENCODER_DT_PIN != ENCODER_SW_PIN, "Encoder pins must be distinct");
static_assert(encoderGpioFree(ENCODER_CLK_PIN) && encoderGpioFree(ENCODER_DT_PIN) &&
              (ENCODER_SW_PIN == -1 || encoderGpioFree(ENCODER_SW_PIN)),
              "Encoder pins must not overlap display pins");
static_assert(ENCODER_TRANSITIONS_PER_STEP == 2 || ENCODER_TRANSITIONS_PER_STEP == 4,
              "Use 2 or 4 encoder transitions per detent");
static_assert(MIN_TARGET_C < MAX_TARGET_C && TARGET_STEP_C > 0.0f,
              "Invalid temperature range");
static_assert(INITIAL_TARGET_C >= MIN_TARGET_C && INITIAL_TARGET_C <= MAX_TARGET_C,
              "Initial target must be within the temperature range");
static_assert(UDP_ECHO_BYTES <= UDP_RX_BYTES, "Echo must fit the receive buffer");
static_assert(WEB_PORT != 0 && WEB_PORT != HTTP_PORT, "Use distinct HTTP listeners");
static_assert(HTTP_PORT != 0 && UDP_PORT != 0, "Use fixed nonzero service ports");
static_assert(STATUS_JSON_BYTES + 192 <= HTTP_RESPONSE_BYTES,
              "HTTP response must fit diagnostic JSON and headers");
} // namespace Config
