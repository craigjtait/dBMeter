#include "led.h"

#include "pins.h"
#include "sample.h"

#include <Arduino.h>
#include <driver/gpio.h>
#include <esp_err.h>
#include <esp_idf_version.h>
#include <string.h>

#ifndef WS2812_BRIGHTNESS
#define WS2812_BRIGHTNESS 48
#endif

#if WS2812_BRIGHTNESS < 1 || WS2812_BRIGHTNESS > 255
#error "WS2812_BRIGHTNESS must be 1..255"
#endif

static constexpr uint8_t kBrightness = static_cast<uint8_t>(WS2812_BRIGHTNESS);
static constexpr uint8_t kCount = static_cast<uint8_t>(WS2812_LED_COUNT);
static constexpr uint32_t kLedPeriodMs = 40;
static constexpr UBaseType_t kLedPriority = 4;  // below sensor (6); above idle
static constexpr uint32_t kLedStack = 4096;
static constexpr BaseType_t kLedCore = 1;  // with I2C; never core 0 (Wi-Fi)

// Same stops as web_page.h: 30–60 green, 60–90 yellow, 90–120 red.
static constexpr uint8_t kDbFloor = 30;
static constexpr uint8_t kDbMidLow = 60;
static constexpr uint8_t kDbMidHigh = 90;
static constexpr uint8_t kDbSpan = 90;  // 120 - 30

// web_page.h --g / --y / --r
static constexpr uint8_t kWebGreen[3] = {0x3e, 0xe0, 0x7a};
static constexpr uint8_t kWebYellow[3] = {0xf0, 0xc4, 0x3a};
static constexpr uint8_t kWebRed[3] = {0xff, 0x5a, 0x4e};

static uint8_t g_pix[static_cast<unsigned>(kCount) * 3u];
static bool g_ok = false;
static bool g_tx_pending = false;

#if ESP_IDF_VERSION_MAJOR >= 5
#include "driver/rmt_tx.h"
#include "driver/rmt_encoder.h"

static rmt_channel_handle_t g_rmt = nullptr;
static rmt_encoder_handle_t g_encoder = nullptr;
#else
#include "driver/rmt.h"

static constexpr rmt_channel_t kRmtChannel = RMT_CHANNEL_1;
static constexpr uint8_t kClkDiv = 2;          // 80 MHz / 2 = 40 MHz, 25 ns/tick
static constexpr uint16_t kT0H = 16;           // 400 ns
static constexpr uint16_t kT0L = 34;           // 850 ns
static constexpr uint16_t kT1H = 32;           // 800 ns
static constexpr uint16_t kT1L = 18;           // 450 ns
static constexpr uint16_t kResetTicks = 3200;  // 80 µs latch
static rmt_item32_t g_items[static_cast<unsigned>(kCount) * 24u + 1u];
#endif

static uint8_t scale_web(uint8_t c) {
  return static_cast<uint8_t>((static_cast<uint16_t>(c) * kBrightness) / 255u);
}

// Same formula as web_page.h rebuildBar(): dbAt = 30 + floor((i+1)*90/N).
static void pixel_color(uint8_t i, uint8_t& r, uint8_t& g, uint8_t& b) {
  const unsigned db_at =
      kDbFloor + (static_cast<unsigned>(i) + 1u) * kDbSpan / static_cast<unsigned>(kCount);
  const uint8_t* rgb = kWebRed;
  if (db_at <= kDbMidLow) {
    rgb = kWebGreen;
  } else if (db_at <= kDbMidHigh) {
    rgb = kWebYellow;
  }
  r = scale_web(rgb[0]);
  g = scale_web(rgb[1]);
  b = scale_web(rgb[2]);
}

// Bench strip: GRB packing lit blue with a green/yellow high end (G/B swap).
// Send BGR so the web UI green / yellow / red land on the matching diodes.
static void pack_pixel(uint8_t i, uint8_t r, uint8_t g, uint8_t b) {
  const unsigned o = static_cast<unsigned>(i) * 3u;
  g_pix[o + 0u] = b;
  g_pix[o + 1u] = g;
  g_pix[o + 2u] = r;
}

static void fill_pixels(uint8_t n_on) {
  if (n_on > kCount) {
    n_on = kCount;
  }
  memset(g_pix, 0, sizeof(g_pix));
  for (uint8_t i = 0; i < kCount; i++) {
    if (i < n_on) {
      uint8_t r = 0;
      uint8_t g = 0;
      uint8_t b = 0;
      pixel_color(i, r, g, b);
      pack_pixel(i, r, g, b);
    }
  }
}

#if ESP_IDF_VERSION_MAJOR >= 5

static bool rmt_backend_init() {
  rmt_tx_channel_config_t tx = {};
  tx.gpio_num = static_cast<gpio_num_t>(PIN_WS2812_DIN);
  tx.clk_src = RMT_CLK_SRC_DEFAULT;
  tx.resolution_hz = 10000000;  // 100 ns/tick
  tx.mem_block_symbols = 64;
  tx.trans_queue_depth = 4;
  tx.flags.invert_out = 0;
  tx.flags.with_dma = 0;

  if (rmt_new_tx_channel(&tx, &g_rmt) != ESP_OK || g_rmt == nullptr) {
    g_rmt = nullptr;
    return false;
  }

  rmt_bytes_encoder_config_t bytes = {};
  bytes.bit0.duration0 = 4;  // 400 ns
  bytes.bit0.level0 = 1;
  bytes.bit0.duration1 = 9;  // 900 ns
  bytes.bit0.level1 = 0;
  bytes.bit1.duration0 = 8;  // 800 ns
  bytes.bit1.level0 = 1;
  bytes.bit1.duration1 = 5;  // 500 ns
  bytes.bit1.level1 = 0;
  bytes.flags.msb_first = 1;

  if (rmt_new_bytes_encoder(&bytes, &g_encoder) != ESP_OK || g_encoder == nullptr) {
    (void)rmt_del_channel(g_rmt);
    g_rmt = nullptr;
    g_encoder = nullptr;
    return false;
  }

  if (rmt_enable(g_rmt) != ESP_OK) {
    (void)rmt_del_encoder(g_encoder);
    (void)rmt_del_channel(g_rmt);
    g_rmt = nullptr;
    g_encoder = nullptr;
    return false;
  }
  return true;
}

static void rmt_backend_teardown() {
  if (g_rmt != nullptr) {
    (void)rmt_disable(g_rmt);
    (void)rmt_del_channel(g_rmt);
    g_rmt = nullptr;
  }
  if (g_encoder != nullptr) {
    (void)rmt_del_encoder(g_encoder);
    g_encoder = nullptr;
  }
}

static void rmt_backend_show() {
  if (g_rmt == nullptr || g_encoder == nullptr) {
    return;
  }
  // Timeout 0: if the previous frame is still in RMT, skip — never block Wi-Fi
  // (other core) or the I2C task (higher priority on this core).
  if (g_tx_pending) {
    if (rmt_tx_wait_all_done(g_rmt, 0) != ESP_OK) {
      return;
    }
    g_tx_pending = false;
  }
  rmt_transmit_config_t cfg = {};
  cfg.loop_count = 0;
  if (rmt_transmit(g_rmt, g_encoder, g_pix, sizeof(g_pix), &cfg) == ESP_OK) {
    g_tx_pending = true;
  }
}

#else  // ESP-IDF 4.x (PlatformIO espressif32@6.10.0 / Arduino-ESP32 2.0.17)

static bool rmt_backend_init() {
  rmt_config_t config = {};
  config.rmt_mode = RMT_MODE_TX;
  config.channel = kRmtChannel;
  config.gpio_num = static_cast<gpio_num_t>(PIN_WS2812_DIN);
  config.clk_div = kClkDiv;
  config.mem_block_num = 1;
  config.tx_config.loop_en = false;
  config.tx_config.carrier_en = false;
  config.tx_config.idle_output_en = true;
  config.tx_config.idle_level = RMT_IDLE_LEVEL_LOW;

  if (rmt_config(&config) != ESP_OK) {
    return false;
  }
  if (rmt_driver_install(kRmtChannel, 0, 0) != ESP_OK) {
    return false;
  }
  return true;
}

static void rmt_backend_teardown() {
  (void)rmt_driver_uninstall(kRmtChannel);
}

static void encode_items() {
  unsigned n = 0;
  const unsigned bits = static_cast<unsigned>(kCount) * 24u;
  for (unsigned bit = 0; bit < bits; bit++) {
    const unsigned byte_i = bit / 8u;
    const unsigned shift = 7u - (bit % 8u);
    const bool one = ((g_pix[byte_i] >> shift) & 1u) != 0;
    rmt_item32_t item = {};
    item.level0 = 1;
    item.duration0 = one ? kT1H : kT0H;
    item.level1 = 0;
    item.duration1 = one ? kT1L : kT0L;
    g_items[n++] = item;
  }
  rmt_item32_t rst = {};
  rst.level0 = 0;
  rst.duration0 = kResetTicks;
  rst.level1 = 0;
  rst.duration1 = 1;  // RMT ignores a 0-duration half-slot on some chips
  g_items[n++] = rst;
}

static void rmt_backend_show() {
  if (g_tx_pending) {
    if (rmt_wait_tx_done(kRmtChannel, 0) != ESP_OK) {
      return;
    }
    g_tx_pending = false;
  }
  encode_items();
  const int n_items = static_cast<int>(static_cast<unsigned>(kCount) * 24u + 1u);
  if (rmt_write_items(kRmtChannel, g_items, n_items, false) == ESP_OK) {
    g_tx_pending = true;
  }
}

#endif

static void led_task(void* /*arg*/) {
  const TickType_t period = pdMS_TO_TICKS(kLedPeriodMs);
  TickType_t last = xTaskGetTickCount();

  for (;;) {
    const LevelSample s = sample_load();
    if (!s.ok) {
      memset(g_pix, 0, sizeof(g_pix));
    } else {
      fill_pixels(s.leds);
    }
    rmt_backend_show();
    vTaskDelayUntil(&last, period);
  }
}

bool led_start() {
  if (g_ok) {
    return true;
  }

  if (!rmt_backend_init()) {
    Serial.println("WS2812: init failed — continuing without LEDs");
    return false;
  }

  const BaseType_t created =
      xTaskCreatePinnedToCore(led_task, "led", kLedStack, nullptr, kLedPriority, nullptr, kLedCore);
  if (created != pdPASS) {
    rmt_backend_teardown();
    Serial.println("WS2812: task failed — continuing without LEDs");
    return false;
  }

  g_ok = true;
  Serial.printf("WS2812: GPIO%d N=%u brightness=%u/255 (core 1; missing strip is OK)\n",
                PIN_WS2812_DIN, static_cast<unsigned>(kCount), static_cast<unsigned>(kBrightness));
  return true;
}
