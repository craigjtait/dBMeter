#include "sample.h"

#include "dbm.h"
#include "history.h"
#include "pins.h"

#include <Arduino.h>
#include <stdio.h>

static portMUX_TYPE g_mux = portMUX_INITIALIZER_UNLOCKED;
static LevelSample g_sample = {};

static constexpr uint8_t kLedN = static_cast<uint8_t>(WS2812_LED_COUNT);
static constexpr uint8_t kDbFloor = 30;
static constexpr uint8_t kDbCeil = 120;
static constexpr unsigned kDbSpan = 90;  // 120 - 30

// n_on = clamp(round((dB - 30) * N / 90), 0, N). For N=12 this is 7.5 dB/LED.
static uint8_t leds_from_db(uint8_t db) {
  if (db <= kDbFloor) {
    return 0;
  }
  if (db >= kDbCeil) {
    return kLedN;
  }
  const unsigned n = (static_cast<unsigned>(db - kDbFloor) * kLedN + kDbSpan / 2u) / kDbSpan;
  if (n > kLedN) {
    return kLedN;
  }
  return static_cast<uint8_t>(n);
}

void sample_init() {
  portENTER_CRITICAL(&g_mux);
  g_sample = {};
  g_sample.tavg_ms = DBM_TAVG_FAST_MS;
  g_sample.weight = 'A';
  portEXIT_CRITICAL(&g_mux);
  history_init();
}

void sample_store(uint8_t db, uint8_t min_db, uint8_t max_db) {
  portENTER_CRITICAL(&g_mux);
  g_sample.db = db;
  g_sample.min_db = min_db;
  g_sample.max_db = max_db;
  g_sample.tavg_ms = DBM_TAVG_FAST_MS;
  g_sample.weight = 'A';
  g_sample.leds = leds_from_db(db);
  g_sample.ok = true;
  portEXIT_CRITICAL(&g_mux);
  // RAM-only; I2C / LED / OLED paths are unchanged if this is a no-op.
  history_maybe_push(db);
}

LevelSample sample_load() {
  LevelSample out;
  portENTER_CRITICAL(&g_mux);
  out = g_sample;
  portEXIT_CRITICAL(&g_mux);
  return out;
}

int sample_format_json(char* buf, size_t buf_len) {
  if (buf == nullptr || buf_len < 2) {
    return -1;
  }
  const LevelSample s = sample_load();
  const int n = snprintf(
      buf, buf_len,
      "{\"db\":%u,\"min\":%u,\"max\":%u,\"tavg_ms\":%u,\"weight\":\"%c\",\"leds\":%u,\"led_n\":%u,\"hs\":%u}",
      static_cast<unsigned>(s.db), static_cast<unsigned>(s.min_db), static_cast<unsigned>(s.max_db),
      static_cast<unsigned>(s.tavg_ms), s.weight, static_cast<unsigned>(s.leds),
      static_cast<unsigned>(kLedN), static_cast<unsigned>(history_seq()));
  if (n < 0 || static_cast<size_t>(n) >= buf_len) {
    return -1;
  }
  return n;
}
