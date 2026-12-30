#pragma once

// AITRIP 2.42" SSD1309 128x64 I2C OLED (2.42OLED-IIC VER:1.1) on the shared
// meter bus (SDA=8, SCL=9). Probe 0x3C then 0x3D. A missing panel must not
// stop Wi-Fi, HTTP, or LEDs.
bool oled_start();
