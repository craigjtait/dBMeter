#pragma once

#include <stdint.h>

// ESP32-S3-DevKitC-1 GPIO map. Change pins here if a later DevKit
// revision forces a remap; keep USB 19/20 and strapping pins unused.

static constexpr int PIN_I2C_SDA = 8;
static constexpr int PIN_I2C_SCL = 9;
static constexpr uint32_t I2C_FREQ_HZ = 100000;

// Reserved for a later PR (not implemented here — no WS2812 in this firmware):
// static constexpr int PIN_WS2812_DIN = 21;  // RMT; not USB 19/20, not onboard RGB 48
// static constexpr int PIN_DBM_INT = 10;     // optional open-drain INT, unused in v1
