#pragma once

// HTTP :80  GET /           — static SPL page (PROGMEM)
//        GET /api/level     — JSON fallback
//        GET /ws            — WebSocket, server push ~10 Hz
// httpd + WS run on core 0 (with the Wi-Fi stack). I2C + LED stay on core 1.
bool web_start();
