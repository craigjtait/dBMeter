#include "web.h"

#include "history.h"
#include "sample.h"
#include "web_page.h"

#include <Arduino.h>
#include <esp_http_server.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <sdkconfig.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if !defined(CONFIG_HTTPD_WS_SUPPORT) || !CONFIG_HTTPD_WS_SUPPORT
#error "Arduino-ESP32 must be built with CONFIG_HTTPD_WS_SUPPORT (WebSocket)."
#endif

static constexpr int kMaxWsClients = 4;
static constexpr uint32_t kPushPeriodMs = 100;  // 10 Hz
static constexpr size_t kJsonBuf = 160;
static constexpr size_t kMaxClientFrame = 64;
static constexpr size_t kHistChunk = 96;

static httpd_handle_t g_httpd = nullptr;
static int g_ws_fds[kMaxWsClients];
static portMUX_TYPE g_ws_mux = portMUX_INITIALIZER_UNLOCKED;
static TaskHandle_t g_push_task = nullptr;

struct WsSendJob {
  httpd_handle_t hd;
  int fd;
  httpd_ws_frame_t frame;
  char payload[kJsonBuf];
};

static void ws_clients_init() {
  portENTER_CRITICAL(&g_ws_mux);
  for (int i = 0; i < kMaxWsClients; i++) {
    g_ws_fds[i] = -1;
  }
  portEXIT_CRITICAL(&g_ws_mux);
}

static void ws_add(int fd) {
  if (fd < 0) {
    return;
  }
  portENTER_CRITICAL(&g_ws_mux);
  for (int i = 0; i < kMaxWsClients; i++) {
    if (g_ws_fds[i] == fd) {
      portEXIT_CRITICAL(&g_ws_mux);
      return;
    }
  }
  for (int i = 0; i < kMaxWsClients; i++) {
    if (g_ws_fds[i] < 0) {
      g_ws_fds[i] = fd;
      break;
    }
  }
  portEXIT_CRITICAL(&g_ws_mux);
}

static void ws_remove(int fd) {
  portENTER_CRITICAL(&g_ws_mux);
  for (int i = 0; i < kMaxWsClients; i++) {
    if (g_ws_fds[i] == fd) {
      g_ws_fds[i] = -1;
    }
  }
  portEXIT_CRITICAL(&g_ws_mux);
}

static void set_common_hdrs(httpd_req_t* req) {
  (void)httpd_resp_set_hdr(req, "X-Content-Type-Options", "nosniff");
  (void)httpd_resp_set_hdr(req, "Cache-Control", "no-store");
  (void)httpd_resp_set_hdr(req, "Referrer-Policy", "no-referrer");
}

static esp_err_t send_json(httpd_req_t* req) {
  char buf[kJsonBuf];
  const int n = sample_format_json(buf, sizeof(buf));
  if (n < 0) {
    return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "json");
  }
  set_common_hdrs(req);
  (void)httpd_resp_set_type(req, "application/json");
  return httpd_resp_send(req, buf, n);
}

static esp_err_t root_get(httpd_req_t* req) {
  set_common_hdrs(req);
  (void)httpd_resp_set_type(req, "text/html; charset=utf-8");
  return httpd_resp_send(req, WEB_PAGE, HTTPD_RESP_USE_STRLEN);
}

static esp_err_t api_level_get(httpd_req_t* req) {
  return send_json(req);
}

// GET /api/history — firmware-owned uint8 dB samples only. No query params.
// Chunked so a 2400-point dump does not sit on the httpd task stack.
static esp_err_t api_history_get(httpd_req_t* req) {
  const size_t cap = history_capacity();
  uint8_t* snap = static_cast<uint8_t*>(malloc(cap));
  size_t count = 0;
  if (snap != nullptr) {
    count = history_copy(snap, cap);
  }
  const uint32_t seq = history_seq();
  const uint32_t dt = history_period_ms();

  set_common_hdrs(req);
  (void)httpd_resp_set_type(req, "application/json");

  char hdr[96];
  const int hn = snprintf(hdr, sizeof(hdr),
                          "{\"dt_ms\":%u,\"n\":%u,\"count\":%u,\"seq\":%u,\"samples\":[",
                          static_cast<unsigned>(dt), static_cast<unsigned>(cap),
                          static_cast<unsigned>(count), static_cast<unsigned>(seq));
  if (hn < 0 || static_cast<size_t>(hn) >= sizeof(hdr)) {
    if (snap != nullptr) {
      free(snap);
    }
    return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "json");
  }

  esp_err_t err = httpd_resp_send_chunk(req, hdr, hn);
  if (err == ESP_OK && snap != nullptr && count > 0) {
    char batch[kHistChunk];
    size_t used = 0;
    for (size_t i = 0; i < count; i++) {
      char num[8];
      const int nl = snprintf(num, sizeof(num), "%s%u", (i == 0) ? "" : ",",
                              static_cast<unsigned>(snap[i]));
      if (nl < 0 || static_cast<size_t>(nl) >= sizeof(num)) {
        err = ESP_FAIL;
        break;
      }
      if (used + static_cast<size_t>(nl) >= sizeof(batch)) {
        err = httpd_resp_send_chunk(req, batch, static_cast<ssize_t>(used));
        used = 0;
        if (err != ESP_OK) {
          break;
        }
      }
      memcpy(batch + used, num, static_cast<size_t>(nl));
      used += static_cast<size_t>(nl);
    }
    if (err == ESP_OK && used > 0) {
      err = httpd_resp_send_chunk(req, batch, static_cast<ssize_t>(used));
    }
  }
  if (snap != nullptr) {
    free(snap);
  }
  if (err == ESP_OK) {
    err = httpd_resp_send_chunk(req, "]}", 2);
  }
  // Finish the chunked body even on a mid-stream error so the socket
  // is not left hanging; then drop the session if we failed.
  const esp_err_t fin = httpd_resp_send_chunk(req, nullptr, 0);
  if (err != ESP_OK) {
    return err;
  }
  return fin;
}

static esp_err_t ws_handler(httpd_req_t* req) {
  if (req->method == HTTP_GET) {
    ws_add(httpd_req_to_sockfd(req));
    return ESP_OK;
  }

  const int fd = httpd_req_to_sockfd(req);
  httpd_ws_frame_t pkt = {};
  esp_err_t err = httpd_ws_recv_frame(req, &pkt, 0);
  if (err != ESP_OK) {
    ws_remove(fd);
    return err;
  }
  if (pkt.type == HTTPD_WS_TYPE_CLOSE) {
    ws_remove(fd);
    return ESP_OK;
  }
  // Drop client payloads. This socket is server-push only — no commands.
  if (pkt.len > kMaxClientFrame) {
    ws_remove(fd);
    httpd_sess_trigger_close(req->handle, fd);
    return ESP_FAIL;
  }
  if (pkt.len > 0) {
    uint8_t drop[kMaxClientFrame];
    pkt.payload = drop;
    err = httpd_ws_recv_frame(req, &pkt, pkt.len);
    if (err != ESP_OK) {
      ws_remove(fd);
      return err;
    }
  }
  return ESP_OK;
}

static void ws_queued_send(void* arg) {
  WsSendJob* job = static_cast<WsSendJob*>(arg);
  if (job == nullptr) {
    return;
  }
  const esp_err_t err = httpd_ws_send_frame_async(job->hd, job->fd, &job->frame);
  if (err != ESP_OK) {
    ws_remove(job->fd);
  }
  free(job);
}

static void ws_broadcast(const char* json, size_t len) {
  if (g_httpd == nullptr || json == nullptr || len == 0 || len >= kJsonBuf) {
    return;
  }

  int fds[kMaxWsClients];
  int n = 0;
  portENTER_CRITICAL(&g_ws_mux);
  for (int i = 0; i < kMaxWsClients; i++) {
    if (g_ws_fds[i] >= 0) {
      fds[n++] = g_ws_fds[i];
    }
  }
  portEXIT_CRITICAL(&g_ws_mux);

  for (int i = 0; i < n; i++) {
    WsSendJob* job = static_cast<WsSendJob*>(calloc(1, sizeof(WsSendJob)));
    if (job == nullptr) {
      continue;
    }
    job->hd = g_httpd;
    job->fd = fds[i];
    memcpy(job->payload, json, len);
    job->payload[len] = '\0';
    job->frame.type = HTTPD_WS_TYPE_TEXT;
    job->frame.payload = reinterpret_cast<uint8_t*>(job->payload);
    job->frame.len = len;
    job->frame.final = true;
    if (httpd_queue_work(g_httpd, ws_queued_send, job) != ESP_OK) {
      free(job);
    }
  }
}

static void ws_push_task(void* /*arg*/) {
  const TickType_t period = pdMS_TO_TICKS(kPushPeriodMs);
  TickType_t last = xTaskGetTickCount();
  char buf[kJsonBuf];
  for (;;) {
    const int n = sample_format_json(buf, sizeof(buf));
    if (n > 0) {
      ws_broadcast(buf, static_cast<size_t>(n));
    }
    vTaskDelayUntil(&last, period);
  }
}

bool web_start() {
  if (g_httpd != nullptr) {
    return true;
  }
  ws_clients_init();

  httpd_config_t config = HTTPD_DEFAULT_CONFIG();
  config.server_port = 80;
  config.lru_purge_enable = true;
  config.max_open_sockets = 7;
  config.stack_size = 8192;
  config.core_id = 0;  // Wi-Fi / lwIP core; I2C + LED stay on core 1
  config.task_priority = 5;

  if (httpd_start(&g_httpd, &config) != ESP_OK) {
    Serial.println("HTTP: httpd_start failed");
    g_httpd = nullptr;
    return false;
  }

  httpd_uri_t root = {};
  root.uri = "/";
  root.method = HTTP_GET;
  root.handler = root_get;
  root.is_websocket = false;

  httpd_uri_t api = {};
  api.uri = "/api/level";
  api.method = HTTP_GET;
  api.handler = api_level_get;
  api.is_websocket = false;

  httpd_uri_t ws = {};
  ws.uri = "/ws";
  ws.method = HTTP_GET;
  ws.handler = ws_handler;
  ws.is_websocket = true;

  if (httpd_register_uri_handler(g_httpd, &root) != ESP_OK ||
      httpd_register_uri_handler(g_httpd, &api) != ESP_OK ||
      httpd_register_uri_handler(g_httpd, &ws) != ESP_OK) {
    Serial.println("HTTP: URI register failed");
    httpd_stop(g_httpd);
    g_httpd = nullptr;
    return false;
  }

  // Optional: live page, /api/level, and /ws stay up if this fails.
  httpd_uri_t hist = {};
  hist.uri = "/api/history";
  hist.method = HTTP_GET;
  hist.handler = api_history_get;
  hist.is_websocket = false;
  const bool hist_ok = httpd_register_uri_handler(g_httpd, &hist) == ESP_OK;
  if (!hist_ok) {
    Serial.println("HTTP: /api/history skipped — live UI still running");
  }

  // Push task on core 0 so a slow browser cannot stall I2C on core 1.
  const BaseType_t ok = xTaskCreatePinnedToCore(ws_push_task, "ws_push", 4096, nullptr, 3,
                                                &g_push_task, 0);
  if (ok != pdPASS) {
    Serial.println("HTTP: ws_push task failed");
    httpd_stop(g_httpd);
    g_httpd = nullptr;
    return false;
  }

  if (hist_ok) {
    Serial.println("HTTP: /  /api/level  /api/history  /ws  (10 Hz JSON; 5 min RAM @ 125 ms)");
  } else {
    Serial.println("HTTP: /  /api/level  /ws  (10 Hz JSON)");
  }
  return true;
}
