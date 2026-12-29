#include "wifi_net.h"

#include <Arduino.h>
#include <ESPmDNS.h>
#include <Preferences.h>
#include <WiFi.h>
#include <stdio.h>
#include <string.h>

// STA join timeout before the next network (or AP fallback). Declared before
// wifi_secrets.h so a parse error there cannot hide this constant.
static constexpr uint32_t kStaTimeoutMs = 15000;
static constexpr size_t kMaxSta = 8;
static constexpr size_t kSsidLen = 33;
static constexpr size_t kPassLen = 65;

#if __has_include("wifi_secrets.h")
#include "wifi_secrets.h"
#endif

#ifndef WIFI_STA_SSID
#define WIFI_STA_SSID ""
#endif
#ifndef WIFI_STA_PASSWORD
#define WIFI_STA_PASSWORD ""
#endif

// Single-network files (WIFI_STA_SSID / WIFI_STA_PASSWORD) still work when
// WIFI_STA_LIST is not defined.
#if defined(WIFI_STA_SSID) && !defined(WIFI_STA_LIST)
#define WIFI_STA_LIST {WIFI_STA_SSID, WIFI_STA_PASSWORD},
#endif

struct WifiStaCred {
  const char* ssid;
  const char* password;
};

static const WifiStaCred kFlashSta[] = {
#ifdef WIFI_STA_LIST
    WIFI_STA_LIST
#endif
    {nullptr, nullptr},
};

struct StaCredBuf {
  char ssid[kSsidLen];
  char pass[kPassLen];
};

static constexpr const char* kNvsNs = "wifi";
static constexpr const char* kNvsSsid = "ssid";
static constexpr const char* kNvsPass = "pass";
static constexpr const char* kNvsCount = "n";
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

static void wipe_sta_list(StaCredBuf* list, size_t n) {
  if (list == nullptr) {
    return;
  }
  for (size_t i = 0; i < n; ++i) {
    memset(list[i].pass, 0, sizeof(list[i].pass));
  }
}

static void nvs_slot_keys(size_t i, char* sk, size_t sk_len, char* pk, size_t pk_len) {
  (void)snprintf(sk, sk_len, "s%u", static_cast<unsigned>(i));
  (void)snprintf(pk, pk_len, "p%u", static_cast<unsigned>(i));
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

static size_t collect_flash_sta(StaCredBuf* out, size_t max_n) {
  if (out == nullptr || max_n == 0) {
    return 0;
  }
  size_t n = 0;
  for (size_t i = 0; kFlashSta[i].ssid != nullptr && n < max_n; ++i) {
    const char* ssid = kFlashSta[i].ssid;
    const char* pass = kFlashSta[i].password != nullptr ? kFlashSta[i].password : "";
    if (ssid[0] == '\0') {
      continue;
    }
    copy_bounded(out[n].ssid, sizeof(out[n].ssid), ssid);
    copy_bounded(out[n].pass, sizeof(out[n].pass), pass);
    ++n;
  }
  return n;
}

static void nvs_write_list(Preferences& prefs, const StaCredBuf* list, size_t n) {
  (void)prefs.putUChar(kNvsCount, static_cast<uint8_t>(n));
  for (size_t i = 0; i < kMaxSta; ++i) {
    char sk[4];
    char pk[4];
    nvs_slot_keys(i, sk, sizeof(sk), pk, sizeof(pk));
    if (i < n) {
      (void)prefs.putString(sk, list[i].ssid);
      (void)prefs.putString(pk, list[i].pass);
    } else {
      (void)prefs.remove(sk);
      (void)prefs.remove(pk);
    }
  }
  if (n > 0) {
    (void)prefs.putString(kNvsSsid, list[0].ssid);
    (void)prefs.putString(kNvsPass, list[0].pass);
  } else {
    (void)prefs.putString(kNvsSsid, "");
    (void)prefs.putString(kNvsPass, "");
  }
}

static size_t nvs_read_list(Preferences& prefs, StaCredBuf* out, size_t max_n) {
  if (out == nullptr || max_n == 0) {
    return 0;
  }

  uint8_t stored = prefs.getUChar(kNvsCount, 0);
  size_t n = stored;
  if (n > max_n) {
    n = max_n;
  }

  size_t got = 0;
  for (size_t i = 0; i < n; ++i) {
    char sk[4];
    char pk[4];
    nvs_slot_keys(i, sk, sizeof(sk), pk, sizeof(pk));
    copy_bounded(out[got].ssid, sizeof(out[got].ssid), "");
    copy_bounded(out[got].pass, sizeof(out[got].pass), "");
    (void)prefs.getString(sk, out[got].ssid, sizeof(out[got].ssid));
    (void)prefs.getString(pk, out[got].pass, sizeof(out[got].pass));
    out[got].ssid[sizeof(out[got].ssid) - 1] = '\0';
    out[got].pass[sizeof(out[got].pass) - 1] = '\0';
    if (out[got].ssid[0] != '\0') {
      ++got;
    }
  }

  if (got > 0) {
    return got;
  }

  // Firmware that only stored one pair used keys "ssid" / "pass".
  copy_bounded(out[0].ssid, sizeof(out[0].ssid), "");
  copy_bounded(out[0].pass, sizeof(out[0].pass), "");
  (void)prefs.getString(kNvsSsid, out[0].ssid, sizeof(out[0].ssid));
  (void)prefs.getString(kNvsPass, out[0].pass, sizeof(out[0].pass));
  out[0].ssid[sizeof(out[0].ssid) - 1] = '\0';
  out[0].pass[sizeof(out[0].pass) - 1] = '\0';
  return (out[0].ssid[0] != '\0') ? 1 : 0;
}

static size_t load_sta_list(StaCredBuf* out, size_t max_n) {
  if (out == nullptr || max_n == 0) {
    return 0;
  }

  const size_t flash_n = collect_flash_sta(out, max_n);

  Preferences prefs;
  if (!prefs.begin(kNvsNs, false)) {
    wifi_println("Wi-Fi: NVS open failed");
    return flash_n;
  }

  // Compile-time secrets (gitignored wifi_secrets.h) seed NVS so a reflash
  // can set STA without putting a password in the repo.
  if (flash_n > 0) {
    nvs_write_list(prefs, out, flash_n);
    prefs.end();
    return flash_n;
  }

  const size_t nvs_n = nvs_read_list(prefs, out, max_n);
  prefs.end();
  return nvs_n;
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

  StaCredBuf list[kMaxSta];
  memset(list, 0, sizeof(list));
  const size_t n = load_sta_list(list, kMaxSta);

  bool ok = false;
  if (n == 0) {
    wifi_println("Wi-Fi: no STA SSID — starting AP");
    ok = start_ap();
  } else {
    for (size_t i = 0; i < n; ++i) {
      if (start_sta(list[i].ssid, list[i].pass)) {
        ok = true;
        break;
      }
    }
    if (!ok) {
      ok = start_ap();
    }
  }

  wipe_sta_list(list, n);
  return ok;
}

WifiInfo wifi_net_info() {
  return g_info;
}
