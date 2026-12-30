#pragma once

// Mutex for the shared Wire bus (dB meter @ 0x48 and SSD1309 OLED @ 0x3C).
// Wire on ESP32 is not thread-safe; sensor_task and oled_task both use it.

bool i2c_bus_mutex_init();
bool i2c_bus_has_mutex();

class I2cGuard {
 public:
  I2cGuard();
  ~I2cGuard();
  I2cGuard(const I2cGuard&) = delete;
  I2cGuard& operator=(const I2cGuard&) = delete;
};
