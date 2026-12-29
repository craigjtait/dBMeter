#pragma once

#include <stdint.h>

enum class WifiMode : uint8_t { Ap = 0, Sta = 1 };

struct WifiInfo {
  WifiMode mode;
  char ssid[33];
  char ip[16];
};

// STA: try each SSID in wifi_secrets.h (or NVS) in list order, 15 s each;
// join the first that connects. If none connect (or the list is empty),
// open soft-AP "DbMeter-xxxx" at 192.168.10.1 (192.168.10.0/24).
// Serial.println boot log at 115200: start, STA try/fail per network,
// AP SSID, AP IP, mDNS if STA. Never logs the STA password.
bool wifi_net_start();
WifiInfo wifi_net_info();
