#include "wifi_secrets_inc.h"

#if __has_include("wifi_secrets.h")
#include "wifi_secrets.h"
#endif

#ifndef WIFI_STA_SSID
#define WIFI_STA_SSID ""
#endif
#ifndef WIFI_STA_PASSWORD
#define WIFI_STA_PASSWORD ""
#endif

const char* wifi_secrets_ssid() {
  return WIFI_STA_SSID;
}

const char* wifi_secrets_password() {
  return WIFI_STA_PASSWORD;
}
