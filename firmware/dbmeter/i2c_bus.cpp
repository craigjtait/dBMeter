#include "i2c_bus.h"

#include <Arduino.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

static SemaphoreHandle_t g_mux = nullptr;

bool i2c_bus_mutex_init() {
  if (g_mux != nullptr) {
    return true;
  }
  g_mux = xSemaphoreCreateMutex();
  return g_mux != nullptr;
}

bool i2c_bus_has_mutex() {
  return g_mux != nullptr;
}

I2cGuard::I2cGuard() {
  if (g_mux != nullptr) {
    (void)xSemaphoreTake(g_mux, portMAX_DELAY);
  }
}

I2cGuard::~I2cGuard() {
  if (g_mux != nullptr) {
    (void)xSemaphoreGive(g_mux);
  }
}
