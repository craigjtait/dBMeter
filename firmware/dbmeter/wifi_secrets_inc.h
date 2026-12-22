#pragma once

// Compile-time STA seed from optional gitignored wifi_secrets.h.
// Only wifi_secrets_inc.cpp includes that header.
const char* wifi_secrets_ssid();
const char* wifi_secrets_password();
