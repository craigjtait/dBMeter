#include "history.h"

#include "dbm.h"

#include <Arduino.h>
#include <string.h>

static portMUX_TYPE g_mux = portMUX_INITIALIZER_UNLOCKED;
static uint8_t g_buf[HISTORY_LEN];
static size_t g_head = 0;   // next write
static size_t g_count = 0;  // valid samples, 0..HISTORY_LEN
static uint32_t g_seq = 0;
static uint32_t g_last_ms = 0;
static bool g_have_last = false;

void history_init() {
  portENTER_CRITICAL(&g_mux);
  memset(g_buf, 0, sizeof(g_buf));
  g_head = 0;
  g_count = 0;
  g_seq = 0;
  g_last_ms = 0;
  g_have_last = false;
  portEXIT_CRITICAL(&g_mux);
}

void history_maybe_push(uint8_t db) {
  if (db == DBM_INVALID_DB) {
    return;
  }

  const uint32_t now = millis();
  portENTER_CRITICAL(&g_mux);
  if (g_have_last) {
    const uint32_t elapsed = now - g_last_ms;  // unsigned wrap-safe
    if (elapsed < HISTORY_PERIOD_MS) {
      portEXIT_CRITICAL(&g_mux);
      return;
    }
  }
  g_buf[g_head] = db;
  g_head++;
  if (g_head >= HISTORY_LEN) {
    g_head = 0;
  }
  if (g_count < HISTORY_LEN) {
    g_count++;
  }
  g_seq++;
  g_last_ms = now;
  g_have_last = true;
  portEXIT_CRITICAL(&g_mux);
}

uint32_t history_period_ms() {
  return HISTORY_PERIOD_MS;
}

size_t history_capacity() {
  return HISTORY_LEN;
}

uint32_t history_seq() {
  uint32_t seq;
  portENTER_CRITICAL(&g_mux);
  seq = g_seq;
  portEXIT_CRITICAL(&g_mux);
  return seq;
}

size_t history_copy(uint8_t* dst, size_t dst_len) {
  if (dst == nullptr || dst_len == 0) {
    return 0;
  }

  portENTER_CRITICAL(&g_mux);
  size_t n = g_count;
  if (n > dst_len) {
    n = dst_len;
  }
  if (n > HISTORY_LEN) {
    n = HISTORY_LEN;
  }
  const size_t oldest = (g_count < HISTORY_LEN) ? 0 : g_head;
  if (n > 0) {
    const size_t first = HISTORY_LEN - oldest;
    if (first >= n) {
      memcpy(dst, g_buf + oldest, n);
    } else {
      memcpy(dst, g_buf + oldest, first);
      memcpy(dst + first, g_buf, n - first);
    }
  }
  portEXIT_CRITICAL(&g_mux);
  return n;
}
