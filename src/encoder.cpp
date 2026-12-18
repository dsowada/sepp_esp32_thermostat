#include "encoder.h"
#include "config.h"
#include "rotary_decoder.h"

#include <Arduino.h>

namespace {
RotaryDecoder decoder(Config::ENCODER_TRANSITIONS_PER_STEP);
portMUX_TYPE encoderMux = portMUX_INITIALIZER_UNLOCKED;
volatile int32_t pendingSteps = 0;

void IRAM_ATTR onEncoderChange() {
    portENTER_CRITICAL_ISR(&encoderMux);
    const int8_t step = decoder.update(digitalRead(Config::ENCODER_CLK_PIN),
                                       digitalRead(Config::ENCODER_DT_PIN));
    if ((step > 0 && pendingSteps < INT32_MAX) ||
        (step < 0 && pendingSteps > -INT32_MAX)) {
        pendingSteps += step;
    }
    portEXIT_CRITICAL_ISR(&encoderMux);
}
} // namespace

void Encoder::begin() {
    pinMode(Config::ENCODER_CLK_PIN, INPUT_PULLUP);
    pinMode(Config::ENCODER_DT_PIN, INPUT_PULLUP);
    if (Config::ENCODER_SW_PIN >= 0) pinMode(Config::ENCODER_SW_PIN, INPUT_PULLUP);
    decoder.begin(digitalRead(Config::ENCODER_CLK_PIN), digitalRead(Config::ENCODER_DT_PIN));
    attachInterrupt(digitalPinToInterrupt(Config::ENCODER_CLK_PIN), onEncoderChange, CHANGE);
    attachInterrupt(digitalPinToInterrupt(Config::ENCODER_DT_PIN), onEncoderChange, CHANGE);
    Serial.printf("Encoder ready: CLK=%d DT=%d SW=%d; %u transitions/step; reversed=%s\n",
                  Config::ENCODER_CLK_PIN, Config::ENCODER_DT_PIN, Config::ENCODER_SW_PIN,
                  Config::ENCODER_TRANSITIONS_PER_STEP,
                  Config::ENCODER_REVERSED ? "yes" : "no");
}

int32_t Encoder::takeSteps() {
    portENTER_CRITICAL(&encoderMux);
    const int32_t steps = pendingSteps;
    pendingSteps = 0;
    portEXIT_CRITICAL(&encoderMux);
    return Config::ENCODER_REVERSED ? -steps : steps;
}
