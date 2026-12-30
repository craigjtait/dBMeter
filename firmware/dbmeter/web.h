#pragma once

// HTTP :80  GET /             — static SPL page (PROGMEM)
//        GET /api/level       — JSON fallback (latest sample)
//        GET /api/history     — RAM ring, ~5 min @ 125 ms (ephemeral)
//        GET /ws              — WebSocket, server push ~10 Hz
// httpd + WS run on core 0 (with the Wi-Fi stack). I2C + LED stay on core 1.
// History URI failure must not stop / , /api/level, or /ws.
bool web_start();
