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

// Serial must never get CR/LF from an SSID (log injection).
static void print_ssid(const char* ssid) {
  if (ssid == nullptr) {
    return;
  }
  for (const char* p = ssid; *p != '\0'; ++p) {
    const char c = *p;
    Serial.write((c == '\r' || c == '\n') ? static_cast<uint8_t>(' ') : static_cast<uint8_t>(c));
  }
}

static void load_sta_credentials(char* ssid, size_t ssid_len, char* pass, size_t pass_len) {
  copy_bounded(ssid, ssid_len, "");
  copy_bounded(pass, pass_len, "");

  Preferences prefs;
  if (!prefs.begin(kNvsNs, false)) {
    Serial.println("Wi-Fi: NVS open failed");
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
  char ap_ssid[17];
  fill_ap_ssid(ap_ssid, sizeof(ap_ssid));

  WiFi.mode(WIFI_AP);
  const IPAddress ip(192, 168, kApOctet3, 1);
  const IPAddress gw(192, 168, kApOctet3, 1);
  const IPAddress mask(255, 255, 255, 0);
  if (!WiFi.softAPConfig(ip, gw, mask)) {
    Serial.println("Wi-Fi: softAPConfig failed");
  }
  // Open AP: no password in git, and none to type on a phone. LAN-local meter.
  if (!WiFi.softAP(ap_ssid)) {
    Serial.println("Wi-Fi: softAP failed");
    return false;
  }

  g_info.mode = WifiMode::Ap;
  copy_bounded(g_info.ssid, sizeof(g_info.ssid), ap_ssid);
  copy_bounded(g_info.ip, sizeof(g_info.ip), kApIpStr);

  Serial.print("Wi-Fi: AP \"");
  print_ssid(ap_ssid);
  Serial.print("\"  http://");
  Serial.println(kApIpStr);
  return true;
}

static bool start_sta(const char* ssid, const char* pass) {
  WiFi.mode(WIFI_STA);
  WiFi.setHostname(kMdnsHost);
  WiFi.setSleep(false);
  WiFi.begin(ssid, pass);

  Serial.print("Wi-Fi: STA connecting to \"");
  print_ssid(ssid);
  Serial.println("\"");

  const uint32_t start = millis();
  while (WiFi.status() != WL_CONNECTED && (millis() - start) < kStaTimeoutMs) {
    delay(250);
    Serial.print('.');
  }
  Serial.println();

  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("Wi-Fi: STA failed — falling back to AP");
    WiFi.disconnect(true, false);
    return false;
  }

  g_info.mode = WifiMode::Sta;
  copy_bounded(g_info.ssid, sizeof(g_info.ssid), ssid);
  copy_bounded(g_info.ip, sizeof(g_info.ip), WiFi.localIP().toString().c_str());

  Serial.print("Wi-Fi: STA IP=");
  Serial.print(g_info.ip);
  Serial.print("  mDNS=");
  Serial.print(kMdnsHost);
  Serial.println(".local");

  if (!MDNS.begin(kMdnsHost)) {
    Serial.println("Wi-Fi: mDNS failed (IP still works)");
  } else {
    MDNS.addService("http", "tcp", 80);
  }
  return true;
}

bool wifi_net_start() {
  g_info = {};
  copy_bounded(g_info.ip, sizeof(g_info.ip), "0.0.0.0");

  char ssid[33];
  char pass[65];
  load_sta_credentials(ssid, sizeof(ssid), pass, sizeof(pass));

  if (ssid[0] != '\0') {
    if (start_sta(ssid, pass)) {
      return true;
    }
  } else {
    Serial.println("Wi-Fi: no STA SSID in NVS — starting AP");
  }
  return start_ap();
}

WifiInfo wifi_net_info() {
  return g_info;
}
