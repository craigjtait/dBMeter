#pragma once

#include <stddef.h>
#include <stdint.h>

// Ephemeral dB ring in RAM. Reboot (or power loss) clears it — nothing is
// written to NVS or flash. Independent of I2C, LEDs, OLED, and the live
// HTTP/WebSocket path: a failed history URI or JSON send must not stop
// those. Core 1 writes; core 0 reads.

static constexpr uint32_t HISTORY_PERIOD_MS = 125;  // one sample per Tavg window
static constexpr uint32_t HISTORY_SPAN_MS = 300000;  // 5 minutes
static constexpr size_t HISTORY_LEN = HISTORY_SPAN_MS / HISTORY_PERIOD_MS;  // 2400
static_assert(HISTORY_LEN == 2400, "5 min at 125 ms is 2400 samples");

void history_init();

// Rate-limited to HISTORY_PERIOD_MS. Skips 255 (invalid Regular reading).
// Never blocks the caller for I/O.
void history_maybe_push(uint8_t db);

uint32_t history_period_ms();
size_t history_capacity();
uint32_t history_seq();  // total accepted pushes (wraps); for WS sync

// Oldest-first copy into dst. Returns count written (≤ min(dst_len, HISTORY_LEN)).
size_t history_copy(uint8_t* dst, size_t dst_len);
