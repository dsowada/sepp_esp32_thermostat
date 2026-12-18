#pragma once

#include <stdint.h>
class HeatingControl;

namespace WebControl {
void begin(HeatingControl& control);
void updateLink(uint32_t linkId);
}
