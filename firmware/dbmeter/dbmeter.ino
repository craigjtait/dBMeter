#include <Wire.h>

#include "dbm.h"
#include "i2c_bus.h"
#include "led.h"
#include "oled.h"
#include "pins.h"
#include "sample.h"
#include "web.h"
#include "wifi_net.h"

// Dual-core: I2C/sensor on core 1 (LED bar and OLED share that core at
// lower priority). Wi-Fi + HTTP/WebSocket on core 0.

static constexpr uint32_t SERIAL_BAUD = 115200;
static constexpr uint32_t PRINT_INTERVAL_MS = 500;  // ~2 Hz serial, same as bring-up
static constexpr uint32_t SENSOR_PERIOD_MS = 40;    // poll faster than Tavg; mailbox is latest-sample
static constexpr UBaseType_t SENSOR_PRIORITY = 6;
static constexpr uint32_t SENSOR_STACK = 4096;
static constexpr BaseType_t SENSOR_CORE = 1;

static uint8_t g_version = 0;
static uint32_t g_id = 0;
static bool g_sensor_ok = false;

static void sensor_halt_message(const char* message) {
  Serial.println(message);
  Serial.println("Check 3V3 (not 5V), GND, SDA=GPIO8, SCL=GPIO9, external 4.7 kOhm pull-ups.");
  Serial.println("Sensor offline — Wi-Fi / web UI still starting.");
}

static void sensor_task(void* /*arg*/) {
  const TickType_t period = pdMS_TO_TICKS(SENSOR_PERIOD_MS);
  TickType_t last = xTaskGetTickCount();
  uint32_t last_print = 0;

  for (;;) {
    uint8_t db = 0;
    uint8_t min_db = 0;
    uint8_t max_db = 0;
    bool got = false;
    {
      I2cGuard lock;
      got = dbm_read_levels(Wire, db, min_db, max_db);
    }
    if (got) {
      sample_store(db, min_db, max_db);
      const uint32_t now = millis();
      if ((now - last_print) >= PRINT_INTERVAL_MS) {
        last_print = now;
        Serial.printf("VERSION=0x%02X ID=%08X dB=%u min=%u max=%u\n", g_version, g_id, db,
                      min_db, max_db);
      }
    }
    vTaskDelayUntil(&last, period);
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

  sample_init();

  bool wire_ok = false;
  if (!Wire.begin(PIN_I2C_SDA, PIN_I2C_SCL, I2C_FREQ_HZ)) {
    sensor_halt_message("Wire.begin failed");
  } else {
    wire_ok = true;
    Wire.setTimeOut(50);
    if (!i2c_bus_mutex_init()) {
      Serial.println("I2C mutex failed — OLED disabled; sensor still polling");
    }
    DbmInitResult result = DbmInitResult::BusError;
    {
      I2cGuard lock;
      result = dbm_init(Wire, g_version, g_id);
    }
    Serial.printf("VERSION=0x%02X (expected 0x%02X Regular MEMS)\n", g_version,
                  DBM_VERSION_REGULAR);

    switch (result) {
      case DbmInitResult::Ok:
        g_sensor_ok = true;
        break;
      case DbmInitResult::BusError:
        sensor_halt_message("I2C bus error (no ACK at 0x48, or read/write failed)");
        break;
      case DbmInitResult::UnexpectedVersion:
        Serial.println("Unexpected VERSION — not polling. Do not use Pro (0x3A) or Spectrum maps.");
        sensor_halt_message("Refusing to continue with a non-Regular module");
        break;
      case DbmInitResult::ScratchFail:
        sensor_halt_message("SCRATCH (0x05) write/read failed");
        break;
    }
  }

  if (g_sensor_ok) {
    Serial.println("Scratch OK");
    Serial.printf("Tavg=%u ms  weight=A\n", DBM_TAVG_FAST_MS);
    Serial.printf("ID=%08X\n", g_id);

    const BaseType_t created =
        xTaskCreatePinnedToCore(sensor_task, "sensor", SENSOR_STACK, nullptr, SENSOR_PRIORITY,
                                nullptr, SENSOR_CORE);
    if (created != pdPASS) {
      Serial.println("Sensor task failed to start");
      g_sensor_ok = false;
    }
  }

  // LED / OLED init failure must not block Wi-Fi or the web UI.
  (void)led_start();

  (void)wifi_net_start();
  if (wire_ok) {
    (void)oled_start();
  } else {
    Serial.println("OLED: skipped (no I2C) — web UI and LEDs still running");
  }
  if (!web_start()) {
    Serial.println("Web UI failed to start");
  }
}

void loop() {
  // I2C + LED + OLED on core 1. HTTP/WS on core 0.
  delay(1000);
}
