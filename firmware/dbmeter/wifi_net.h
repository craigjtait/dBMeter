#pragma once

#include <stdint.h>

enum class WifiMode : uint8_t { Ap = 0, Sta = 1 };

struct WifiInfo {
  WifiMode mode;
  char ssid[33];
  char ip[16];
};

// STA if NVS (or wifi_secrets.h) has an SSID; otherwise / on failure, soft-AP
// "DbMeter-xxxx" at 192.168.10.1. Never logs the STA password.
bool wifi_net_start();
WifiInfo wifi_net_info();
