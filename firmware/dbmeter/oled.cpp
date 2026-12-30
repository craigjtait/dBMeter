#include "oled.h"

#include "i2c_bus.h"
#include "oled_font.h"
#include "pins.h"
#include "sample.h"
#include "wifi_net.h"

#include <Arduino.h>
#include <Wire.h>
#include <stdio.h>
#include <string.h>

static constexpr uint32_t kOledPeriodMs = 200;
static constexpr UBaseType_t kOledPriority = 3;  // below LED (4) and sensor (6)
static constexpr uint32_t kOledStack = 4096;
static constexpr BaseType_t kOledCore = 1;
static constexpr size_t kFbSize =
    static_cast<size_t>(OLED_WIDTH) * static_cast<size_t>(OLED_HEIGHT) / 8u;
static constexpr size_t kDataChunk = 16;
static constexpr int kFailLimit = 3;
static constexpr const char* kApIp = "192.168.10.1";
static constexpr int kSsidY = 0;
static constexpr int kIpY = 15;
static constexpr int kDbY = 22;
static constexpr int kUnitY = 52;

// SSD1309 / CH1116-class 2.42" 128×64 (AITRIP 2.42OLED-IIC VER:1.1).
// Probe can ACK while the glass stays black if VCC/boost is off: SSD1309
// GPIO defaults to output LOW (0xDC), CH1116/SH1106 DC-DC is off until
// 0xAD 0x8B, and some boards still want SSD1306 charge pump 0x8D 0x14.
// No 0x20/0x21/0x22 window commands. Page addressing is the reset default.
static const uint8_t kInitCmds[] = {
    0xFD, 0x12,  // unlock MCU interface (SSD1309: 0x12 unlock, 0x16 lock)
    0xAE,        // display off
    0xD5, 0xA0,  // clock (SSD1309 typical)
    0xA8, 0x3F,  // multiplex 64 → 128×64
    0xD3, 0x00,  // offset
    0x40,        // start line
    0xA1,        // segment remap
    0xC8,        // COM scan dec
    0xDA, 0x12,  // COM pins, 128×64
    0x81, 0xFF,  // contrast max (black panel; global, but must be visible)
    0xD9, 0xF1,  // precharge (3.3 V switch-cap)
    0xDB, 0x34,  // VCOMH (SSD1309)
    0xD9, 0x22,  // 5V/EXTERNALVCC precharge (software only; VCC stays 3.3 V)
    0xDB, 0x40,  // 5V-style VCOMH
    0x8D, 0x14,  // SSD1306-style charge pump (keep enabled at 3.3 V)
    0xAD, 0x8B,  // CH1116/SH1106 DC-DC / IREF enable
    0x32,        // CH1116 pump voltage (8 V class)
    0xDC, 0x03,  // SSD1309 GPIO output HIGH (external VCC/boost enable)
    0xA4,        // resume RAM
    0xA6,        // normal (not invert) for the SSID/IP/dB UI
    0x2E,        // no scroll
    0xAF,        // display on
};

static uint8_t g_fb[kFbSize];
static uint8_t g_addr = OLED_I2C_ADDR;
static bool g_ok = false;

// Never a password. Printable ASCII only; CR/LF become spaces (log/display injection).
static void sanitize_text(char* dst, size_t dst_len, const char* src) {
  if (dst == nullptr || dst_len == 0) {
    return;
  }
  dst[0] = '\0';
  if (src == nullptr) {
    return;
  }
  size_t o = 0;
  for (size_t i = 0; src[i] != '\0' && o + 1 < dst_len; ++i) {
    const unsigned char c = static_cast<unsigned char>(src[i]);
    if (c == '\r' || c == '\n') {
      dst[o++] = ' ';
    } else if (c < 0x20 || c > 0x7E) {
      dst[o++] = '?';
    } else {
      dst[o++] = static_cast<char>(c);
    }
  }
  dst[o] = '\0';
}

static bool probe_addr(uint8_t addr) {
  Wire.beginTransmission(addr);
  return Wire.endTransmission() == 0;
}

// Always endTransmission after beginTransmission so Wire's HAL lock is released.
static uint8_t oled_txn(const uint8_t* bytes, size_t n) {
  Wire.beginTransmission(g_addr);
  size_t wrote = 0;
  if (bytes != nullptr && n > 0) {
    wrote = Wire.write(bytes, n);
  }
  const uint8_t err = Wire.endTransmission();
  if (err != 0) {
    return err;
  }
  return (wrote == n) ? 0 : 4;
}

static bool oled_cmd(uint8_t c) {
  const uint8_t buf[2] = {0x00, c};
  return oled_txn(buf, sizeof(buf)) == 0;
}

static bool oled_cmd2(uint8_t c, uint8_t a) {
  // Separate transactions so a clone cannot treat the argument as a new opcode
  // in the same packet (0x14 after a ignored 0x8D is "set high column 4").
  return oled_cmd(c) && oled_cmd(a);
}

static bool send_data(const uint8_t* data, size_t n) {
  if (n == 0) {
    return true;
  }
  if (data == nullptr) {
    return false;
  }
  size_t off = 0;
  while (off < n) {
    size_t chunk = n - off;
    if (chunk > kDataChunk) {
      chunk = kDataChunk;
    }
    uint8_t buf[1 + kDataChunk];
    buf[0] = 0x40;
    memcpy(buf + 1, data + off, chunk);
    if (oled_txn(buf, chunk + 1) != 0) {
      for (size_t i = 0; i < chunk; ++i) {
        const uint8_t one[2] = {0x40, data[off + i]};
        if (oled_txn(one, 2) != 0) {
          return false;
        }
      }
    }
    off += chunk;
  }
  return true;
}

// Page addressing: set page + column, then 128 bytes. No 0x21/0x22 window.
static bool flush_fb() {
  for (uint8_t page = 0; page < 8; ++page) {
    if (!oled_cmd(static_cast<uint8_t>(0xB0 | page))) {
      return false;
    }
    if (!oled_cmd(0x00) || !oled_cmd(0x10)) {
      return false;
    }
    if (!send_data(g_fb + static_cast<size_t>(page) * static_cast<size_t>(OLED_WIDTH),
                   static_cast<size_t>(OLED_WIDTH))) {
      return false;
    }
  }
  return true;
}

static void fb_clear() {
  memset(g_fb, 0, sizeof(g_fb));
}

static void fb_pixel(int x, int y) {
  if (x < 0 || y < 0 || x >= OLED_WIDTH || y >= OLED_HEIGHT) {
    return;
  }
  const unsigned idx =
      static_cast<unsigned>(x) + (static_cast<unsigned>(y) / 8u) * static_cast<unsigned>(OLED_WIDTH);
  if (idx >= kFbSize) {
    return;
  }
  g_fb[idx] = static_cast<uint8_t>(g_fb[idx] | (1u << (static_cast<unsigned>(y) & 7u)));
}

static const OledGlyph* glyph_of(const OledFont& font, unsigned char ch) {
  if (ch < font.first || ch > font.last) {
    if ('?' >= font.first && '?' <= font.last) {
      ch = '?';
    } else {
      return nullptr;
    }
  }
  return &font.glyphs[static_cast<unsigned>(ch - font.first)];
}

static int glyph_advance(const OledFont& font, unsigned char ch) {
  const OledGlyph* g = glyph_of(font, ch);
  if (g == nullptr) {
    return 0;
  }
  return static_cast<int>(g->adv);
}

static void draw_glyph(const OledFont& font, int x, int y, unsigned char ch) {
  const OledGlyph* g = glyph_of(font, ch);
  if (g == nullptr || g->w == 0 || g->h == 0) {
    return;
  }
  const uint8_t* bits = font.bits + g->off;
  unsigned bit_i = 0;
  for (int row = 0; row < static_cast<int>(g->h); ++row) {
    for (int col = 0; col < static_cast<int>(g->w); ++col) {
      const uint8_t byte = bits[bit_i / 8u];
      const uint8_t mask = static_cast<uint8_t>(0x80u >> (bit_i % 8u));
      if ((byte & mask) != 0) {
        fb_pixel(x + static_cast<int>(g->xoff) + col, y + static_cast<int>(g->yoff) + row);
      }
      bit_i += 1;
    }
  }
}

static void draw_text_font(const OledFont& font, int x, int y, const char* s) {
  if (s == nullptr) {
    return;
  }
  int cx = x;
  for (size_t i = 0; s[i] != '\0'; ++i) {
    if (cx >= OLED_WIDTH) {
      break;
    }
    const unsigned char ch = static_cast<unsigned char>(s[i]);
    draw_glyph(font, cx, y, ch);
    cx += glyph_advance(font, ch);
  }
}

static int text_width_font(const OledFont& font, const char* s) {
  if (s == nullptr) {
    return 0;
  }
  int w = 0;
  for (size_t i = 0; s[i] != '\0'; ++i) {
    w += glyph_advance(font, static_cast<unsigned char>(s[i]));
  }
  return w;
}

static void compose_frame(const char* ssid, const char* ip, bool db_ok, unsigned db) {
  fb_clear();
  draw_text_font(kFontSmall, 0, kSsidY, ssid);
  draw_text_font(kFontSmall, 0, kIpY, ip);

  char db_buf[8];
  if (db_ok) {
    (void)snprintf(db_buf, sizeof(db_buf), "%u", db);
  } else {
    (void)snprintf(db_buf, sizeof(db_buf), "--");
  }
  const int w = text_width_font(kFontDb, db_buf);
  const int x = (OLED_WIDTH - w) / 2;
  draw_text_font(kFontDb, x < 0 ? 0 : x, kDbY, db_buf);
  const char* unit = "dBA";
  const int uw = text_width_font(kFontSmall, unit);
  const int ux = (OLED_WIDTH - uw) / 2;
  draw_text_font(kFontSmall, ux < 0 ? 0 : ux, kUnitY, unit);
}

static bool send_init_cmds() {
  size_t i = 0;
  const size_t n = sizeof(kInitCmds);
  bool any_ack = false;
  while (i < n) {
    const uint8_t c = kInitCmds[i];
    const bool two_byte = (c == 0xFD || c == 0xD5 || c == 0xA8 || c == 0xD3 ||
                           c == 0xDA || c == 0x81 || c == 0xD9 || c == 0xDB ||
                           c == 0x8D || c == 0xAD || c == 0xDC);
    bool ok = false;
    if (two_byte && i + 1 < n) {
      ok = oled_cmd2(c, kInitCmds[i + 1]);
      i += 2;
    } else {
      ok = oled_cmd(c);
      i += 1;
    }
    if (ok) {
      any_ack = true;
    } else {
      Serial.printf("OLED: cmd 0x%02X NACK — continuing\n", static_cast<unsigned>(c));
    }
  }
  return any_ack;
}

static void oled_bus_timeout(uint16_t ms) {
  Wire.setTimeOut(ms);
}

static void oled_reenable_analog() {
  (void)oled_cmd(0xAF);
  (void)oled_cmd2(0x81, 0xFF);
  (void)oled_cmd2(0x8D, 0x14);
  (void)oled_cmd2(0xAD, 0x8B);
  (void)oled_cmd(0x32);
  (void)oled_cmd2(0xDC, 0x03);
}

// Probe already found the panel. Commands one at a time so a NACK on a
// clone-specific opcode cannot abort the rest. Do not hold I2cGuard across
// booster-settle delays (sensor task is already running).
static void oled_hw_init() {
  const uint16_t prev_to = Wire.getTimeOut();
  {
    I2cGuard lock;
    oled_bus_timeout(100);
    (void)send_init_cmds();
  }
  delay(400);  // longer settle after display ON; bus free for the meter

  {
    I2cGuard lock;
    oled_bus_timeout(100);
    oled_reenable_analog();
    (void)oled_cmd(0xA1);
    (void)oled_cmd(0xC8);
    (void)oled_cmd(0xA6);
    (void)oled_cmd(0xA5);
  }
  Serial.println("OLED: all-pixels-on A1/C8 (glass should flash white)");
  delay(400);

  {
    I2cGuard lock;
    oled_bus_timeout(100);
    (void)oled_cmd(0xA0);  // alternate COM/segment remap
    (void)oled_cmd(0xC0);
    (void)oled_cmd2(0xDA, 0x12);
    (void)oled_cmd(0xA6);
    (void)oled_cmd(0xA5);
    (void)oled_cmd(0xAF);
  }
  Serial.println("OLED: all-pixels-on remap A0/C0");
  delay(400);

  {
    I2cGuard lock;
    oled_bus_timeout(100);
    (void)oled_cmd(0xA7);  // invert; with 0xA5 this can look white or black
    (void)oled_cmd(0xA5);
    (void)oled_cmd(0xAF);
  }
  Serial.println("OLED: invert all-pixels-on (A7+A5)");
  delay(400);

  {
    I2cGuard lock;
    oled_bus_timeout(100);
    (void)oled_cmd(0xA4);
    (void)oled_cmd(0xA6);
    (void)oled_cmd(0xA1);
    (void)oled_cmd(0xC8);
    (void)oled_cmd(0xAF);
    memset(g_fb, 0xFF, sizeof(g_fb));
    (void)flush_fb();
  }
  Serial.println("OLED: all-FF RAM (glass should be white)");
  delay(300);

  {
    I2cGuard lock;
    oled_bus_timeout(100);
    (void)oled_cmd(0xA4);
    (void)oled_cmd(0xA6);
    (void)oled_cmd(0xA1);
    (void)oled_cmd(0xC8);
    (void)oled_cmd(0xAF);
    fb_clear();
    const bool cleared = flush_fb();
    if (!cleared) {
      Serial.println("OLED: GDDRAM write failed once — retrying page flush");
      (void)flush_fb();
    }
    (void)oled_cmd(0xAF);
    Wire.setTimeOut(prev_to);
  }
  Serial.println(
      "OLED: analog/VCC if glass stayed black — measure OLED VCC; keep 3.3V (do not put 5V VCC on this shared I2C bus)");
}

static void oled_task(void* /*arg*/) {
  const TickType_t period = pdMS_TO_TICKS(kOledPeriodMs);
  TickType_t last = xTaskGetTickCount();
  char last_ssid[17] = {0};
  char last_ip[16] = {0};
  int last_db = -2;
  bool last_ok = false;
  int fails = 0;

  for (;;) {
    const WifiInfo wifi = wifi_net_info();
    char ssid[17];
    char ip[16];
    sanitize_text(ssid, sizeof(ssid), wifi.ssid);
    if (wifi.mode == WifiMode::Sta) {
      sanitize_text(ip, sizeof(ip), wifi.ip);
    } else {
      sanitize_text(ip, sizeof(ip), kApIp);
    }

    const LevelSample s = sample_load();
    const int db_now = s.ok ? static_cast<int>(s.db) : -1;

    const bool changed = (strcmp(ssid, last_ssid) != 0) || (strcmp(ip, last_ip) != 0) ||
                         (db_now != last_db) || (s.ok != last_ok);
    if (changed) {
      compose_frame(ssid, ip, s.ok, static_cast<unsigned>(s.db));
      bool flushed = false;
      {
        I2cGuard lock;
        const uint16_t prev_to = Wire.getTimeOut();
        Wire.setTimeOut(100);
        flushed = flush_fb();
        Wire.setTimeOut(prev_to);
      }
      if (!flushed) {
        fails += 1;
        if (fails >= kFailLimit) {
          Serial.println("OLED: bus error — stopping display; web UI and LEDs still running");
          g_ok = false;
          vTaskDelete(nullptr);
          return;
        }
      } else {
        fails = 0;
        (void)snprintf(last_ssid, sizeof(last_ssid), "%s", ssid);
        (void)snprintf(last_ip, sizeof(last_ip), "%s", ip);
        last_db = db_now;
        last_ok = s.ok;
      }
    }
    vTaskDelayUntil(&last, period);
  }
}

bool oled_start() {
  if (g_ok) {
    return true;
  }
  if (!i2c_bus_has_mutex()) {
    Serial.println("OLED: no I2C mutex — skipping display; web UI and LEDs still running");
    return false;
  }

  uint8_t found = 0;
  {
    I2cGuard lock;
    if (probe_addr(OLED_I2C_ADDR)) {
      found = OLED_I2C_ADDR;
    } else if (probe_addr(OLED_I2C_ADDR_ALT)) {
      found = OLED_I2C_ADDR_ALT;
    }
  }
  if (found == 0) {
    Serial.println("OLED: not found at 0x3C or 0x3D — continuing without display");
    return false;
  }
  g_addr = found;
  Serial.printf("OLED: SSD1309 128x64 @ 0x%02X  SDA=GPIO%d SCL=GPIO%d (page mode; missing panel is OK)\n",
                static_cast<unsigned>(g_addr), PIN_I2C_SDA, PIN_I2C_SCL);

  oled_hw_init();

  const BaseType_t created = xTaskCreatePinnedToCore(
      oled_task, "oled", kOledStack, nullptr, kOledPriority, nullptr, kOledCore);
  if (created != pdPASS) {
    Serial.println("OLED: task failed — continuing without display");
    return false;
  }

  g_ok = true;
  return true;
}
