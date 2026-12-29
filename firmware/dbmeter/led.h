#pragma once

// WS2812B bar on PIN_WS2812_DIN (RMT). Maps the same latest sample the
// serial/web path uses. Runs on core 1 at a lower priority than I2C so
// show() cannot stall the sensor task or the Wi-Fi/httpd core.
//
// A missing strip or a failed RMT init must not stop HTTP/WebSocket.
// There is no presence detect on WS2812 — GPIO still wiggles if init
// succeeded and the cable is off; the rest of the firmware is unchanged.
bool led_start();
