#include "wifi_net.h"

#include <Arduino.h>
#include <ESPmDNS.h>
#include <Preferences.h>
#include <WiFi.h>
#include <stdio.h>
#include <string.h>

// STA join timeout before AP fallback. Declared before wifi_secrets.h.
static constexpr uint32_t kStaTimeoutMs = 15000;

#if __has_include("wifi_secrets.h")
#include "wifi_secrets.h"
#endif

#ifndef WIFI_STA_SSID
#define WIFI_STA_SSID ""
#endif
#ifndef WIFI_STA_PASSWORD
#define WIFI_STA_PASSWORD ""
#endif

static constexpr const char* kNvsNs = "wifi";
static constexpr const char* kNvsSsid = "ssid";
static constexpr const char* kNvsPass = "pass";
static constexpr const char* kMdnsHost = "dbmeter";
// Not 192.168.4.0/24 — that subnet is already in use on Craig's LAN.
static constexpr uint8_t kApOctet3 = 10;
static constexpr const char* kApIpStr = "192.168.10.1";

static WifiInfo g_info = {};

static void copy_bounded(char* dst, size_t dst_len, const char* src) {
  if (dst == nullptr || dst_len == 0) {
    return;
  }
  dst[0] = '\0';
  if (src == nullptr) {
    return;
  }
  (void)snprintf(dst, dst_len, "%s", src);
}

// One Serial.println + flush so USB CDC actually delivers before Wi-Fi calls
// that can stall. Never put a password in these lines.
static void wifi_println(const char* line) {
  Serial.println(line);
  Serial.flush();
}

// Serial must never get CR/LF from an SSID (log injection).
static void sanitize_ssid(char* dst, size_t dst_len, const char* src) {
  if (dst == nullptr || dst_len == 0) {
    return;
  }
  dst[0] = '\0';
  if (src == nullptr) {
    return;
  }
  size_t i = 0;
  for (; src[i] != '\0' && i + 1 < dst_len; ++i) {
    const char c = src[i];
    dst[i] = (c == '\r' || c == '\n') ? ' ' : c;
  }
  dst[i] = '\0';
}

static void wifi_println_ssid(const char* prefix, const char* ssid) {
  char clean[33];
  sanitize_ssid(clean, sizeof(clean), ssid);
  char line[80];
  (void)snprintf(line, sizeof(line), "%s%s", prefix, clean);
  wifi_println(line);
}

static void load_sta_credentials(char* ssid, size_t ssid_len, char* pass, size_t pass_len) {
  copy_bounded(ssid, ssid_len, "");
  copy_bounded(pass, pass_len, "");

  Preferences prefs;
  if (!prefs.begin(kNvsNs, false)) {
    wifi_println("Wi-Fi: NVS open failed");
    return;
  }

  // Compile-time secrets (gitignored wifi_secrets.h) seed NVS so a reflash
  // can set STA without putting a password in the repo.
  if (WIFI_STA_SSID[0] != '\0') {
    (void)prefs.putString(kNvsSsid, WIFI_STA_SSID);
    (void)prefs.putString(kNvsPass, WIFI_STA_PASSWORD);
  }

  const size_t got_ssid = prefs.getString(kNvsSsid, ssid, ssid_len);
  const size_t got_pass = prefs.getString(kNvsPass, pass, pass_len);
  (void)got_ssid;
  (void)got_pass;
  prefs.end();

  ssid[ssid_len - 1] = '\0';
  pass[pass_len - 1] = '\0';
}

static void fill_ap_ssid(char* ssid, size_t ssid_len) {
  uint8_t mac[6] = {0, 0, 0, 0, 0, 0};
  WiFi.macAddress(mac);
  (void)snprintf(ssid, ssid_len, "DbMeter-%02X%02X", mac[4], mac[5]);
}

static bool start_ap() {
  // Mode first so the Wi-Fi MAC is valid; then log SSID before softAP.
  WiFi.mode(WIFI_AP);

  char ap_ssid[17];
  fill_ap_ssid(ap_ssid, sizeof(ap_ssid));
  wifi_println_ssid("Wi-Fi: AP SSID ", ap_ssid);

  const IPAddress ip(192, 168, kApOctet3, 1);
  const IPAddress gw(192, 168, kApOctet3, 1);
  const IPAddress mask(255, 255, 255, 0);
  if (!WiFi.softAPConfig(ip, gw, mask)) {
    wifi_println("Wi-Fi: softAPConfig failed");
  }
  // Open AP: no password in git, and none to type on a phone. LAN-local meter.
  if (!WiFi.softAP(ap_ssid)) {
    wifi_println("Wi-Fi: softAP failed");
    return false;
  }

  g_info.mode = WifiMode::Ap;
  copy_bounded(g_info.ssid, sizeof(g_info.ssid), ap_ssid);
  copy_bounded(g_info.ip, sizeof(g_info.ip), kApIpStr);

  char ap_ip_line[40];
  (void)snprintf(ap_ip_line, sizeof(ap_ip_line), "Wi-Fi: AP IP %s", kApIpStr);
  wifi_println(ap_ip_line);
  return true;
}

static bool start_sta(const char* ssid, const char* pass) {
  wifi_println_ssid("Wi-Fi: STA try ", ssid);

  WiFi.mode(WIFI_STA);
  WiFi.setHostname(kMdnsHost);
  WiFi.setSleep(false);
  WiFi.begin(ssid, pass);

  const uint32_t start = millis();
  while (WiFi.status() != WL_CONNECTED && (millis() - start) < kStaTimeoutMs) {
    delay(250);
  }

  if (WiFi.status() != WL_CONNECTED) {
    wifi_println("Wi-Fi: STA fail");
    WiFi.disconnect(true, false);
    return false;
  }

  g_info.mode = WifiMode::Sta;
  copy_bounded(g_info.ssid, sizeof(g_info.ssid), ssid);
  copy_bounded(g_info.ip, sizeof(g_info.ip), WiFi.localIP().toString().c_str());

  char ip_line[48];
  (void)snprintf(ip_line, sizeof(ip_line), "Wi-Fi: STA IP %s", g_info.ip);
  wifi_println(ip_line);

  if (!MDNS.begin(kMdnsHost)) {
    wifi_println("Wi-Fi: mDNS failed (IP still works)");
  } else {
    MDNS.addService("http", "tcp", 80);
    wifi_println("Wi-Fi: mDNS dbmeter.local");
  }
  return true;
}

bool wifi_net_start() {
  g_info = {};
  copy_bounded(g_info.ip, sizeof(g_info.ip), "0.0.0.0");
  wifi_println("Wi-Fi: start");

  char ssid[33];
  char pass[65];
  load_sta_credentials(ssid, sizeof(ssid), pass, sizeof(pass));

  if (ssid[0] != '\0') {
    if (start_sta(ssid, pass)) {
      return true;
    }
  } else {
    wifi_println("Wi-Fi: no STA SSID — starting AP");
  }
  return start_ap();
}

WifiInfo wifi_net_info() {
  return g_info;
}
