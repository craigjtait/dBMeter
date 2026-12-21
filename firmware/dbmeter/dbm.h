#pragma once

#include <stdint.h>
#include <Wire.h>

// PCB Artists Regular I2C dB module (VERSION expected 0x31).
// Register map: https://pcbartists.com/product-documentation/i2c-decibel-meter-programming-manual/

static constexpr uint8_t DBM_ADDR = 0x48;
static constexpr uint8_t DBM_VERSION_REGULAR = 0x31;

static constexpr uint8_t DBM_REG_VERSION = 0x00;
static constexpr uint8_t DBM_REG_ID3 = 0x01;
static constexpr uint8_t DBM_REG_ID2 = 0x02;
static constexpr uint8_t DBM_REG_ID1 = 0x03;
static constexpr uint8_t DBM_REG_ID0 = 0x04;
static constexpr uint8_t DBM_REG_SCRATCH = 0x05;
static constexpr uint8_t DBM_REG_CONTROL = 0x06;
static constexpr uint8_t DBM_REG_TAVG_HIGH = 0x07;
static constexpr uint8_t DBM_REG_TAVG_LOW = 0x08;
static constexpr uint8_t DBM_REG_RESET = 0x09;
static constexpr uint8_t DBM_REG_DECIBEL = 0x0A;
static constexpr uint8_t DBM_REG_MIN = 0x0B;
static constexpr uint8_t DBM_REG_MAX = 0x0C;

static constexpr uint8_t DBM_CONTROL_A_WEIGHT = 0x02;  // PD=0, filter=A, INT off
static constexpr uint16_t DBM_TAVG_FAST_MS = 125;      // 0x007D; write HIGH then LOW
static constexpr uint8_t DBM_RESET_CLEAR_MINMAX = 0x02;
static constexpr uint8_t DBM_SCRATCH_PROBE = 0x5A;
static constexpr uint8_t DBM_INVALID_DB = 255;  // vendor Regular sketch skips 255
static constexpr uint32_t DBM_READY_DELAY_MS = 5;

enum class DbmInitResult : uint8_t {
  Ok = 0,
  BusError,
  UnexpectedVersion,
  ScratchFail,
};

bool dbm_read8(TwoWire& bus, uint8_t reg, uint8_t& value);
bool dbm_write8(TwoWire& bus, uint8_t reg, uint8_t value);
bool dbm_read_n(TwoWire& bus, uint8_t reg, uint8_t* buf, uint8_t n);

// Wait ≥5 ms after power, verify VERSION, scratch-test 0x05, set A-weight
// and Tavg=125 ms (HIGH then LOW), clear min/max. Does not use Pro/Spectrum maps.
DbmInitResult dbm_init(TwoWire& bus, uint8_t& version, uint32_t& id);

// Reads DECIBEL/MIN/MAX. Returns false on I2C error or DECIBEL==255.
bool dbm_read_levels(TwoWire& bus, uint8_t& db, uint8_t& min_db, uint8_t& max_db);
