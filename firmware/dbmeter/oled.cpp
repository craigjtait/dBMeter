#include "oled.h"

#include "i2c_bus.h"
#include "pins.h"
#include "sample.h"
#include "wifi_net.h"

#include <Arduino.h>
#include <U8g2lib.h>
#include <Wire.h>
#include <stdio.h>
#include <string.h>

static constexpr uint32_t kOledPeriodMs = 200;
static constexpr UBaseType_t kOledPriority = 3;  // below LED (4) and sensor (6)
static constexpr uint32_t kOledStack = 8192;
static constexpr BaseType_t kOledCore = 1;
static constexpr int kFailLimit = 3;
static constexpr const char* kApIp = "192.168.10.1";

// U8g2 HW I2C: clock/data U8X8_PIN_NONE so it uses the existing Wire
// (SDA=8, SCL=9). 4-pin module has no RES. NONAME0 = column offset 0.
static U8G2_SSD1309_128X64_NONAME0_F_HW_I2C g_u8g2(U8G2_R0, /* reset=*/U8X8_PIN_NONE,
                                                   /* clock=*/U8X8_PIN_NONE, /* data=*/U8X8_PIN_NONE);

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

static void draw_frame(const char* ssid, const char* ip, bool db_ok, unsigned db) {
  char db_buf[8];
  if (db_ok) {
    (void)snprintf(db_buf, sizeof(db_buf), "%u", db);
  } else {
    (void)snprintf(db_buf, sizeof(db_buf), "--");
  }

  g_u8g2.clearBuffer();

  g_u8g2.setFont(u8g2_font_helvB10_tr);
  g_u8g2.setFontPosTop();
  g_u8g2.drawStr(0, 0, ssid != nullptr ? ssid : "");
  g_u8g2.drawStr(0, 13, ip != nullptr ? ip : "");

  g_u8g2.setFont(u8g2_font_logisoso28_tn);
  g_u8g2.setFontPosBaseline();
  const int db_w = g_u8g2.getStrWidth(db_buf);
  int db_x = (OLED_WIDTH - db_w) / 2;
  if (db_x < 0) {
    db_x = 0;
  }
  g_u8g2.drawStr(db_x, 54, db_buf);

  g_u8g2.setFont(u8g2_font_helvR08_tr);
  const char* unit = "dBA";
  const int uw = g_u8g2.getStrWidth(unit);
  int ux = (OLED_WIDTH - uw) / 2;
  if (ux < 0) {
    ux = 0;
  }
  g_u8g2.drawStr(ux, 63, unit);
}

static bool flush_display() {
  const uint16_t prev_to = Wire.getTimeOut();
  Wire.setTimeOut(100);
  g_u8g2.sendBuffer();
  Wire.setTimeOut(prev_to);
  Wire.beginTransmission(g_addr);
  return Wire.endTransmission() == 0;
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
      draw_frame(ssid, ip, s.ok, static_cast<unsigned>(s.db));
      bool flushed = false;
      {
        I2cGuard lock;
        flushed = flush_display();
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

  g_u8g2.setI2CAddress(static_cast<uint8_t>(found << 1));
  g_u8g2.setBusClock(I2C_FREQ_HZ);

  bool began = false;
  {
    I2cGuard lock;
    const uint16_t prev_to = Wire.getTimeOut();
    Wire.setTimeOut(100);
    began = g_u8g2.begin();
    if (began) {
      g_u8g2.setContrast(255);
      g_u8g2.clearBuffer();
      g_u8g2.sendBuffer();
    }
    Wire.setTimeOut(prev_to);
  }
  if (!began) {
    Serial.println("OLED: U8g2 begin failed — continuing without display");
    return false;
  }

  const BaseType_t created = xTaskCreatePinnedToCore(
      oled_task, "oled", kOledStack, nullptr, kOledPriority, nullptr, kOledCore);
  if (created != pdPASS) {
    Serial.println("OLED: task failed — continuing without display");
    return false;
  }

  g_ok = true;
  Serial.printf("OLED: SSD1309 128x64 U8g2 @ 0x%02X  SDA=GPIO%d SCL=GPIO%d (missing panel is OK)\n",
                static_cast<unsigned>(g_addr), PIN_I2C_SDA, PIN_I2C_SCL);
  return true;
}
