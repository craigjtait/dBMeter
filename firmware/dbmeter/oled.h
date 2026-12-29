#pragma once

// DIY0141 0.96" SSD1306 128x64 I2C OLED on the shared meter bus (SDA=8, SCL=9).
// Probe 0x3C then 0x3D. A missing panel must not stop Wi-Fi, HTTP, or LEDs.
bool oled_start();
