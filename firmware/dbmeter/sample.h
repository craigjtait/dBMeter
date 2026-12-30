#pragma once

#include <stddef.h>
#include <stdint.h>

// Latest Regular-module reading. Written by the I2C task (core 1),
// read by HTTP/WebSocket on core 0. Keep this struct tiny.

struct LevelSample {
  uint8_t db;
  uint8_t min_db;
  uint8_t max_db;
  uint16_t tavg_ms;
  char weight;  // 'A', 'C', …
  uint8_t leds;  // 0–WS2812_LED_COUNT, same mapping as the WS2812 bar
  bool ok;
};

void sample_init();
void sample_store(uint8_t db, uint8_t min_db, uint8_t max_db);
LevelSample sample_load();

// JSON object: { db, min, max, tavg_ms, weight, leds, led_n, hs }.
// hs is the RAM history sequence (wraps); used by the graph to stay in
// lockstep without stuffing 2400 samples into the 10 Hz WebSocket.
// Returns bytes written (excluding NUL), or -1 if buf is too small.
int sample_format_json(char* buf, size_t buf_len);
