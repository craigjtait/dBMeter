#include <Wire.h>

#include "dbm.h"
#include "pins.h"

// Phase 2 bring-up: Regular I2C dB module over serial only.
// Not in this PR: WS2812 bar (GPIO 21), web UI, or Wi-Fi STA/AP.

static constexpr uint32_t SERIAL_BAUD = 115200;
static constexpr uint32_t PRINT_INTERVAL_MS = 500;  // ~2 Hz

static uint8_t g_version = 0;
static uint32_t g_id = 0;
static bool g_ready = false;

static void halt(const char* message) {
  Serial.println(message);
  Serial.println("Check 3V3 (not 5V), GND, SDA=GPIO8, SCL=GPIO9, external 4.7 kOhm pull-ups.");
  while (true) {
    delay(1000);
  }
}

void setup() {
  Serial.begin(SERIAL_BAUD);
#if defined(ARDUINO_USB_CDC_ON_BOOT) && ARDUINO_USB_CDC_ON_BOOT
  delay(1500);  // native USB CDC enumerate
#else
  delay(200);
#endif

  Serial.println();
  Serial.println("DbMeter bring-up (Regular I2C @ 0x48)");
  Serial.printf("I2C %lu Hz  SDA=GPIO%d  SCL=GPIO%d\n",
                static_cast<unsigned long>(I2C_FREQ_HZ), PIN_I2C_SDA, PIN_I2C_SCL);

  if (!Wire.begin(PIN_I2C_SDA, PIN_I2C_SCL, I2C_FREQ_HZ)) {
    halt("Wire.begin failed");
  }
  Wire.setTimeOut(50);

  const DbmInitResult result = dbm_init(Wire, g_version, g_id);
  Serial.printf("VERSION=0x%02X (expected 0x%02X Regular MEMS)\n", g_version,
                DBM_VERSION_REGULAR);

  switch (result) {
    case DbmInitResult::Ok:
      break;
    case DbmInitResult::BusError:
      halt("I2C bus error (no ACK at 0x48, or read/write failed)");
      break;
    case DbmInitResult::UnexpectedVersion:
      Serial.println("Unexpected VERSION — halt. Do not use Pro (0x3A) or Spectrum maps.");
      halt("Refusing to continue with a non-Regular module");
      break;
    case DbmInitResult::ScratchFail:
      halt("SCRATCH (0x05) write/read failed");
      break;
  }

  Serial.println("Scratch OK");
  Serial.printf("Tavg=%u ms  weight=A\n", DBM_TAVG_FAST_MS);
  Serial.printf("ID=%08X\n", g_id);
  g_ready = true;
}

void loop() {
  if (!g_ready) {
    return;
  }

  uint8_t db = 0;
  uint8_t min_db = 0;
  uint8_t max_db = 0;
  if (dbm_read_levels(Wire, db, min_db, max_db)) {
    Serial.printf("VERSION=0x%02X ID=%08X dB=%u min=%u max=%u\n", g_version, g_id, db,
                  min_db, max_db);
  }

  delay(PRINT_INTERVAL_MS);
}
