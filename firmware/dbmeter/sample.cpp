#include "sample.h"

#include "dbm.h"

#include <Arduino.h>
#include <stdio.h>

static portMUX_TYPE g_mux = portMUX_INITIALIZER_UNLOCKED;
static LevelSample g_sample = {};

// Plan §7: n_on = clamp(round((dB - 30) / 7.5), 0, 12). Integer round of 2x/15.
static uint8_t leds_from_db(uint8_t db) {
  if (db <= 30) {
    return 0;
  }
  if (db >= 120) {
    return 12;
  }
  const unsigned x = static_cast<unsigned>(db - 30) * 2u;
  unsigned n = (x + 7u) / 15u;
  if (n > 12) {
    n = 12;
  }
  return static_cast<uint8_t>(n);
}

void sample_init() {
  portENTER_CRITICAL(&g_mux);
  g_sample = {};
  g_sample.tavg_ms = DBM_TAVG_FAST_MS;
  g_sample.weight = 'A';
  portEXIT_CRITICAL(&g_mux);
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
  const int n = snprintf(buf, buf_len,
                         "{\"db\":%u,\"min\":%u,\"max\":%u,\"tavg_ms\":%u,\"weight\":\"%c\"}",
                         static_cast<unsigned>(s.db), static_cast<unsigned>(s.min_db),
                         static_cast<unsigned>(s.max_db), static_cast<unsigned>(s.tavg_ms),
                         s.weight);
  if (n < 0 || static_cast<size_t>(n) >= buf_len) {
    return -1;
  }
  return n;
}
