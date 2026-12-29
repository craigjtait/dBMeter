#pragma once

#include <stdint.h>

// ESP32-S3-DevKitC-1 GPIO map. Change pins here if a later DevKit
// revision forces a remap; keep USB 19/20 and strapping pins unused.

static constexpr int PIN_I2C_SDA = 8;
static constexpr int PIN_I2C_SCL = 9;
static constexpr uint32_t I2C_FREQ_HZ = 100000;

// WS2812 DIN through SN74AHCT125 (3.3 V → 5 V). Same DevKitC-1 header as
// SDA=8 / SCL=9 (GPIO 10 is next to SCL). Not USB 19/20, not onboard RGB 48,
// not GPIO 21 (opposite header — too far for a narrow breadboard).
static constexpr int PIN_WS2812_DIN = 10;

// Bench strip is 28 LEDs; set to 12 for a shorter bar. Override from
// platformio.ini with -DWS2812_LED_COUNT=12 (Arduino IDE: change this value).
#ifndef WS2812_LED_COUNT
#define WS2812_LED_COUNT 28
#endif

#if WS2812_LED_COUNT < 1 || WS2812_LED_COUNT > 255
#error "WS2812_LED_COUNT must be 1..255"
#endif

// Module INT left open (unused in v1). Do not wire INT to GPIO 10 — that pin is DIN.
