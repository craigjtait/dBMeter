#include "dbm.h"

#include <Arduino.h>

bool dbm_write8(TwoWire& bus, uint8_t reg, uint8_t value) {
  bus.beginTransmission(DBM_ADDR);
  if (bus.write(reg) != 1) {
    return false;
  }
  if (bus.write(value) != 1) {
    return false;
  }
  return bus.endTransmission(true) == 0;
}

bool dbm_read_n(TwoWire& bus, uint8_t reg, uint8_t* buf, uint8_t n) {
  if (buf == nullptr || n == 0) {
    return false;
  }

  bus.beginTransmission(DBM_ADDR);
  if (bus.write(reg) != 1) {
    return false;
  }
  // Repeated START as in the vendor programming manual.
  if (bus.endTransmission(false) != 0) {
    return false;
  }

  const uint8_t got =
      static_cast<uint8_t>(bus.requestFrom((uint8_t)DBM_ADDR, (size_t)n, true));
  if (got != n) {
    return false;
  }
  for (uint8_t i = 0; i < n; i++) {
    int b = bus.read();
    if (b < 0) {
      return false;
    }
    buf[i] = static_cast<uint8_t>(b);
  }
  return true;
}

bool dbm_read8(TwoWire& bus, uint8_t reg, uint8_t& value) {
  return dbm_read_n(bus, reg, &value, 1);
}

static bool dbm_scratch_test(TwoWire& bus) {
  uint8_t original = 0;
  if (!dbm_read8(bus, DBM_REG_SCRATCH, original)) {
    return false;
  }
  if (!dbm_write8(bus, DBM_REG_SCRATCH, DBM_SCRATCH_PROBE)) {
    return false;
  }
  uint8_t got = 0;
  if (!dbm_read8(bus, DBM_REG_SCRATCH, got) || got != DBM_SCRATCH_PROBE) {
    (void)dbm_write8(bus, DBM_REG_SCRATCH, original);
    return false;
  }
  return dbm_write8(bus, DBM_REG_SCRATCH, original);
}

DbmInitResult dbm_init(TwoWire& bus, uint8_t& version, uint32_t& id) {
  version = 0;
  id = 0;

  delay(DBM_READY_DELAY_MS);

  if (!dbm_read8(bus, DBM_REG_VERSION, version)) {
    return DbmInitResult::BusError;
  }
  if (version != DBM_VERSION_REGULAR) {
    return DbmInitResult::UnexpectedVersion;
  }

  uint8_t id_bytes[4] = {0, 0, 0, 0};
  if (!dbm_read_n(bus, DBM_REG_ID3, id_bytes, 4)) {
    return DbmInitResult::BusError;
  }
  id = (static_cast<uint32_t>(id_bytes[0]) << 24) |
       (static_cast<uint32_t>(id_bytes[1]) << 16) |
       (static_cast<uint32_t>(id_bytes[2]) << 8) |
       static_cast<uint32_t>(id_bytes[3]);

  if (!dbm_scratch_test(bus)) {
    return DbmInitResult::ScratchFail;
  }

  // CONTROL bits[2:1] = 01 A-weight; PD off; INT off. Do not set reserved bits.
  if (!dbm_write8(bus, DBM_REG_CONTROL, DBM_CONTROL_A_WEIGHT)) {
    return DbmInitResult::BusError;
  }

  // Tavg 125 ms = 0x007D. LOW byte commits the 16-bit value — write HIGH first.
  const uint8_t tavg_high = static_cast<uint8_t>((DBM_TAVG_FAST_MS >> 8) & 0xFF);
  const uint8_t tavg_low = static_cast<uint8_t>(DBM_TAVG_FAST_MS & 0xFF);
  if (!dbm_write8(bus, DBM_REG_TAVG_HIGH, tavg_high) ||
      !dbm_write8(bus, DBM_REG_TAVG_LOW, tavg_low)) {
    return DbmInitResult::BusError;
  }

  if (!dbm_write8(bus, DBM_REG_RESET, DBM_RESET_CLEAR_MINMAX)) {
    return DbmInitResult::BusError;
  }

  // Filter/Tavg changes take at least one averaging window to apply.
  delay(DBM_TAVG_FAST_MS);
  return DbmInitResult::Ok;
}

bool dbm_read_levels(TwoWire& bus, uint8_t& db, uint8_t& min_db, uint8_t& max_db) {
  uint8_t levels[3] = {0, 0, 0};
  if (!dbm_read_n(bus, DBM_REG_DECIBEL, levels, 3)) {
    return false;
  }
  db = levels[0];
  min_db = levels[1];
  max_db = levels[2];
  if (db == DBM_INVALID_DB) {
    return false;
  }
  return true;
}
