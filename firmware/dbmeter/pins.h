#pragma once

#include <stdint.h>

// ESP32-S3-DevKitC-1 GPIO map. Change pins here if a later DevKit
// revision forces a remap; keep USB 19/20 and strapping pins unused.
//
// Left header (USB-C at bottom of the Espressif drawing) holds GPIO
// 4–8, 3, 46, 9–18. This firmware uses 8, 9, and 10 on that header.

static constexpr int PIN_I2C_SDA = 8;
static constexpr int PIN_I2C_SCL = 9;
static constexpr uint32_t I2C_FREQ_HZ = 100000;

// AITRIP 2.42" SSD1309 128×64 (silkscreen 2.42OLED-IIC VER:1.1) shares the
// dB-meter I2C bus. 7-bit address 0x3C (SA0 low; silkscreen 0x78 is the
// 8-bit write form). 0x3D is probed if 0x3C NACKs. Does not collide with
// the meter at 0x48, so no second bus / extra left-header pins (7, 11–14,
// 15–18). Existing 4.7 kΩ pull-ups stay; some OLED boards add another
// pair to VCC — power the panel from 3.3 V so those pull-ups are not 5 V
// (ESP32-S3 is not 5 V tolerant).
static constexpr uint8_t OLED_I2C_ADDR = 0x3C;
static constexpr uint8_t OLED_I2C_ADDR_ALT = 0x3D;
static constexpr int OLED_WIDTH = 128;
static constexpr int OLED_HEIGHT = 64;

// WS2812 DIN through SN74AHCT125 (3.3 V → 5 V). Same DevKitC-1 header as
// SDA=8 / SCL=9 (GPIO 10 is next to SCL). Not USB 19/20, not onboard RGB 48,
// not GPIO 21 (opposite header — too far for a narrow breadboard).
static constexpr int PIN_WS2812_DIN = 10;

// Default 12 LEDs. Override from platformio.ini with -DWS2812_LED_COUNT=28
// for a longer bar (Arduino IDE: change this value).
#ifndef WS2812_LED_COUNT
#define WS2812_LED_COUNT 12
#endif

#if WS2812_LED_COUNT < 1 || WS2812_LED_COUNT > 255
#error "WS2812_LED_COUNT must be 1..255"
#endif

// Module INT left open (unused in v1). Do not wire INT to GPIO 10 — that pin is DIN.
