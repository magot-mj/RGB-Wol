/* Persistent NimBLE GATT client for HappyLighting / Triones BLE RGB strips. */
#include "rgb_ble.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "host/ble_hs.h"
#include "host/util/util.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"

#define TAG "rgb_ble"
#define UUID_WRITE_SVC 0xFFD5u
#define UUID_WRITE_CHR 0xFFD9u
#define UUID_NOTIFY_SVC 0xFFD0u
#define UUID_NOTIFY_CHR 0xFFD4u
#define UUID_CCCD 0x2902u
#define WRITE_PACE_MS 40u
#define SETTLE_DELAY_US (500LL * 1000LL)
#define RECONNECT_DELAY_US (3000LL * 1000LL)
#define SEEN_MAX 24

typedef struct {
  uint8_t data[8];
  uint8_t len;
} tx_item_t;

static SemaphoreHandle_t s_lock;
static QueueHandle_t s_txq;
static esp_timer_handle_t s_settle_timer;
static esp_timer_handle_t s_reconn_timer;

static uint8_t s_own_addr_type;
static order_t s_order = ORDER_RGB;
static char s_target_mac[18];

static uint16_t s_conn_handle = BLE_HS_CONN_HANDLE_NONE;
static uint16_t s_write_handle;
static uint16_t s_notify_val_handle;
static uint16_t s_notify_svc_end;
static uint16_t s_cccd_handle;
static bool s_ready;
static bool s_connecting;

static uint8_t s_seen_macs[SEEN_MAX][6];
static size_t s_seen_count;

static ble_state_t s_state = {
    .mode_code = MODE_STATIC,
    .speed_pct = 50,
    .hue_r = 255,
    .hue_g = 255,
    .hue_b = 255,
    .brightness_pct = 100,
};

static int64_t now_ms(void) { return esp_timer_get_time() / 1000LL; }

static void format_mac(const uint8_t val[6], char out[18]) {
  snprintf(out, 18, "%02X:%02X:%02X:%02X:%02X:%02X", val[5], val[4], val[3],
           val[2], val[1], val[0]);
}

static bool mac_eq_ci(const char *a, const char *b) {
  if (!a || !b)
    return false;
  while (*a && *b) {
    if (toupper((unsigned char)*a) != toupper((unsigned char)*b))
      return false;
    a++;
    b++;
  }
  return *a == '\0' && *b == '\0';
}

static bool name_matches_strip(const char *name) {
  return strncmp(name, "Triones", 7) == 0 ||
         strncmp(name, "BRGlight", 8) == 0 ||
         strncmp(name, "Light", 5) == 0 ||
         strncmp(name, "QHM", 3) == 0;
}

static bool seen_add(const uint8_t val[6]) {
  for (size_t i = 0; i < s_seen_count; i++) {
    if (memcmp(s_seen_macs[i], val, 6) == 0)
      return false;
  }
  if (s_seen_count < SEEN_MAX) {
    memcpy(s_seen_macs[s_seen_count++], val, 6);
  }
  return true;
}

static bool enqueue_frame(const uint8_t *data, size_t len) {
  if (!data || len == 0 || len > sizeof(((tx_item_t *)0)->data))
    return false;
  tx_item_t item;
  memcpy(item.data, data, len);
  item.len = (uint8_t)len;
  return xQueueSend(s_txq, &item, pdMS_TO_TICKS(100)) == pdTRUE;
}

static void schedule_reconnect_us(int64_t delay_us) {
  esp_timer_stop(s_reconn_timer);
  esp_timer_start_once(s_reconn_timer, delay_us);
}

static void start_scan(void);

static void on_reconn_timer(void *arg) {
  (void)arg;
  xSemaphoreTake(s_lock, portMAX_DELAY);
  s_state.released = false;
  bool busy =
      s_ready || s_connecting || (s_conn_handle != BLE_HS_CONN_HANDLE_NONE);
  xSemaphoreGive(s_lock);
  if (!busy)
    start_scan();
}

static void on_settle_timer(void *arg) {
  (void)arg;
  uint8_t frame[7], sr, sg, sb;
  xSemaphoreTake(s_lock, portMAX_DELAY);
  bool ok = s_ready && s_state.mode_code == MODE_STATIC;
  uint8_t r = s_state.hue_r, g = s_state.hue_g, b = s_state.hue_b,
          br = s_state.brightness_pct;
  xSemaphoreGive(s_lock);
  if (!ok) return;
  scale_rgb(r, g, b, br, &sr, &sg, &sb);
  if (encode_static_rgb(s_order, gamma_encode(sr), gamma_encode(sg),
                        gamma_encode(sb), 100u, frame) == 7u) {
    enqueue_frame(frame, 7u);
  }
}

static void finish_ready(void) {
  xSemaphoreTake(s_lock, portMAX_DELAY);
  s_ready = true;
  s_state.connected = true;
  s_state.updated_ms = now_ms();
  xSemaphoreGive(s_lock);

  ESP_LOGI(
      TAG,
      "GATT ready (write=0x%04x notify=0x%04x cccd=0x%04x); querying status",
      s_write_handle, s_notify_val_handle, s_cccd_handle);
  ble_query_status();
}

static int on_cccd_write(uint16_t conn_handle,
                         const struct ble_gatt_error *error,
                         struct ble_gatt_attr *attr, void *arg) {
  (void)conn_handle;
  (void)attr;
  (void)arg;
  if (error->status != 0) {
    ESP_LOGW(TAG, "CCCD enable failed (rc=%d); continuing write-only",
             error->status);
  }
  finish_ready();
  return 0;
}

static int on_disc_dsc(uint16_t conn_handle, const struct ble_gatt_error *error,
                       uint16_t chr_val_handle, const struct ble_gatt_dsc *dsc,
                       void *arg) {
  (void)chr_val_handle;
  (void)arg;
  if (error->status == 0 && dsc) {
    if (ble_uuid_cmp(&dsc->uuid.u, BLE_UUID16_DECLARE(UUID_CCCD)) == 0) {
      s_cccd_handle = dsc->handle;
    }
    return 0;
  }
  if (s_cccd_handle != 0) {
    uint8_t val[2] = {0x01, 0x00};
    int rc = ble_gattc_write_flat(conn_handle, s_cccd_handle, val, sizeof(val),
                                  on_cccd_write, NULL);
    if (rc == 0)
      return 0;
    ESP_LOGW(TAG, "CCCD write start failed (rc=%d)", rc);
  }
  finish_ready();
  return 0;
}

static int on_disc_svc(uint16_t conn_handle, const struct ble_gatt_error *error,
                       const struct ble_gatt_svc *svc, void *arg);

static int on_disc_chr(uint16_t conn_handle, const struct ble_gatt_error *error,
                       const struct ble_gatt_chr *chr, void *arg) {
  uint16_t target = (uint16_t)(uintptr_t)arg;
  if (error->status == 0 && chr) {
    if (target == UUID_WRITE_CHR)
      s_write_handle = chr->val_handle;
    if (target == UUID_NOTIFY_CHR)
      s_notify_val_handle = chr->val_handle;
    return 0;
  }
  if (target == UUID_WRITE_CHR) {
    if (s_write_handle == 0) {
      ESP_LOGE(TAG, "Write char 0xFFD9 not found; disconnecting");
      ble_gap_terminate(conn_handle, BLE_ERR_REM_USER_CONN_TERM);
      return 0;
    }
    int rc = ble_gattc_disc_svc_by_uuid(
        conn_handle, BLE_UUID16_DECLARE(UUID_NOTIFY_SVC), on_disc_svc,
        (void *)(uintptr_t)UUID_NOTIFY_SVC);
    if (rc != 0)
      finish_ready();
    return 0;
  }
  if (s_notify_val_handle != 0 && s_notify_val_handle < s_notify_svc_end) {
    int rc = ble_gattc_disc_all_dscs(conn_handle, s_notify_val_handle,
                                     s_notify_svc_end, on_disc_dsc, NULL);
    if (rc == 0)
      return 0;
  }
  finish_ready();
  return 0;
}

static int on_disc_svc(uint16_t conn_handle, const struct ble_gatt_error *error,
                       const struct ble_gatt_svc *svc, void *arg) {
  uint16_t target = (uint16_t)(uintptr_t)arg;
  static uint16_t s_svc_start, s_svc_end;

  if (error->status == 0 && svc) {
    s_svc_start = svc->start_handle;
    s_svc_end = svc->end_handle;
    if (target == UUID_NOTIFY_SVC)
      s_notify_svc_end = svc->end_handle;
    return 0;
  }
  if (s_svc_start == 0) {
    if (target == UUID_WRITE_SVC) {
      ESP_LOGE(TAG, "Write service 0xFFD5 not found; disconnecting");
      ble_gap_terminate(conn_handle, BLE_ERR_REM_USER_CONN_TERM);
    } else {
      ESP_LOGW(TAG, "Notify service 0xFFD0 not found; continuing write-only");
      finish_ready();
    }
    return 0;
  }
  uint16_t chr_uuid =
      (target == UUID_WRITE_SVC) ? UUID_WRITE_CHR : UUID_NOTIFY_CHR;
  uint16_t start = s_svc_start, end = s_svc_end;
  s_svc_start = 0;
  s_svc_end = 0;
  int rc = ble_gattc_disc_chrs_by_uuid(
      conn_handle, start, end, BLE_UUID16_DECLARE(chr_uuid), on_disc_chr,
      (void *)(uintptr_t)chr_uuid);
  if (rc != 0) {
    if (target == UUID_WRITE_SVC)
      ble_gap_terminate(conn_handle, BLE_ERR_REM_USER_CONN_TERM);
    else
      finish_ready();
  }
  return 0;
}

static int on_gap_event(struct ble_gap_event *ev, void *arg) {
  (void)arg;
  switch (ev->type) {
  case BLE_GAP_EVENT_DISC: {
    struct ble_hs_adv_fields f;
    char mac[18], name[32] = {0};
    format_mac(ev->disc.addr.val, mac);
    if (ble_hs_adv_parse_fields(&f, ev->disc.data, ev->disc.length_data) == 0 &&
        f.name && f.name_len > 0) {
      size_t n = f.name_len < sizeof(name) - 1 ? f.name_len : sizeof(name) - 1;
      memcpy(name, f.name, n);
      name[n] = '\0';
    }
    bool has_name = (name[0] != '\0');
    bool match = (s_target_mac[0] != '\0')
                     ? mac_eq_ci(mac, s_target_mac)
                     : (has_name && name_matches_strip(name));

    if (has_name && seen_add(ev->disc.addr.val)) {
      ESP_LOGI(TAG, "Scan: %s  rssi=%d  name=\"%s\"%s", mac, ev->disc.rssi,
               name, match ? "  [MATCH]" : "");
    }
    if (match && !s_connecting) {
      s_connecting = true;
      xSemaphoreTake(s_lock, portMAX_DELAY);
      snprintf(s_state.peer_mac, sizeof(s_state.peer_mac), "%s", mac);
      if (has_name)
        snprintf(s_state.peer_name, sizeof(s_state.peer_name), "%s", name);
      xSemaphoreGive(s_lock);

      ble_gap_disc_cancel();
      ESP_LOGI(TAG, "Connecting to %s (%s)...", mac,
               has_name ? name : "target");
      int rc = ble_gap_connect(s_own_addr_type, &ev->disc.addr, 10000, NULL,
                               on_gap_event, NULL);
      if (rc != 0) {
        ESP_LOGW(TAG, "ble_gap_connect failed rc=%d", rc);
        s_connecting = false;
        schedule_reconnect_us(RECONNECT_DELAY_US);
      }
    }
    return 0;
  }

  case BLE_GAP_EVENT_CONNECT:
    s_connecting = false;
    if (ev->connect.status != 0) {
      ESP_LOGW(TAG, "Connect failed status=%d", ev->connect.status);
      schedule_reconnect_us(RECONNECT_DELAY_US);
      return 0;
    }
    s_conn_handle = ev->connect.conn_handle;
    s_write_handle = 0;
    s_notify_val_handle = 0;
    s_notify_svc_end = 0;
    s_cccd_handle = 0;
    ESP_LOGI(TAG, "Connected (handle=%u); discovering GATT", s_conn_handle);
    if (ble_gattc_disc_svc_by_uuid(
            s_conn_handle, BLE_UUID16_DECLARE(UUID_WRITE_SVC), on_disc_svc,
            (void *)(uintptr_t)UUID_WRITE_SVC) != 0) {
      ble_gap_terminate(s_conn_handle, BLE_ERR_REM_USER_CONN_TERM);
    }
    return 0;

  case BLE_GAP_EVENT_DISCONNECT: {
    ESP_LOGW(TAG, "Disconnected (reason=%d)", ev->disconnect.reason);
    esp_timer_stop(s_settle_timer);
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_conn_handle = BLE_HS_CONN_HANDLE_NONE;
    s_ready = false;
    s_connecting = false;
    s_state.connected = false;
    s_state.updated_ms = now_ms();
    bool released = s_state.released;
    xSemaphoreGive(s_lock);
    if (!released)
      schedule_reconnect_us(RECONNECT_DELAY_US);
    return 0;
  }

  case BLE_GAP_EVENT_NOTIFY_RX: {
    uint8_t buf[24];
    uint16_t len = 0;
    if (ble_hs_mbuf_to_flat(ev->notify_rx.om, buf, sizeof(buf), &len) == 0) {
      status_t st;
      if (decode_status(buf, len, s_order, &st)) {
        char hex[8];
        uint8_t sr = gamma_decode(st.raw_r);
        uint8_t sg = gamma_decode(st.raw_g);
        uint8_t sb = gamma_decode(st.raw_b);
        uint8_t mx = sr;
        if (sg > mx) mx = sg;
        if (sb > mx) mx = sb;
        uint8_t br = mx == 0u ? 0u : (uint8_t)(((unsigned)mx * 100u + 127u) / 255u);
        xSemaphoreTake(s_lock, portMAX_DELAY);
        s_state.power = st.power;
        s_state.mode_code = st.mode_code;
        s_state.speed_pct = st.speed_pct;
        s_state.brightness_pct = br;
        if (mx > 0u) {
          unsigned m = (unsigned)mx;
          unsigned half = m / 2u;
          s_state.hue_r = (uint8_t)(((unsigned)sr * 255u + half) / m);
          s_state.hue_g = (uint8_t)(((unsigned)sg * 255u + half) / m);
          s_state.hue_b = (uint8_t)(((unsigned)sb * 255u + half) / m);
        }
        s_state.updated_ms = now_ms();
        format_hex_rgb(s_state.hue_r, s_state.hue_g, s_state.hue_b, hex);
        xSemaphoreGive(s_lock);
        ESP_LOGI(
            TAG,
            "Status: power=%s mode=0x%02X (%s) color=%s br=%u%% speed=%u%%",
            st.power ? "ON" : "OFF", st.mode_code,
            mode_slug(st.mode_code) ? mode_slug(st.mode_code) : "?", hex,
            st.brightness_pct, st.speed_pct);
      }
    }
    return 0;
  }

  default:
    return 0;
  }
}

static void start_scan(void) {
  struct ble_gap_disc_params dp;
  memset(&dp, 0, sizeof(dp));
  dp.passive = 0; /* Active scan so SCAN_RSP device names are captured */
  dp.filter_duplicates = 0; /* Deduplicated locally in seen_add() */
  dp.itvl = 0x50;
  dp.window = 0x30;
  s_seen_count = 0;

  int rc =
      ble_gap_disc(s_own_addr_type, BLE_HS_FOREVER, &dp, on_gap_event, NULL);
  if (rc != 0 && rc != BLE_HS_EALREADY) {
    ESP_LOGW(TAG, "Scan start failed rc=%d", rc);
    schedule_reconnect_us(RECONNECT_DELAY_US);
  } else {
    ESP_LOGI(TAG, "Scanning for BLE strip (target=%s)...",
             s_target_mac[0] ? s_target_mac : "auto");
  }
}

static void on_ble_sync(void) {
  ble_hs_util_ensure_addr(0);
  ble_hs_id_infer_auto(0, &s_own_addr_type);
  start_scan();
}

static void on_ble_reset(int reason) {
  ESP_LOGW(TAG, "NimBLE host reset reason=%d", reason);
}

static void ble_host_task(void *param) {
  (void)param;
  nimble_port_run();
  nimble_port_freertos_deinit();
}

static void ble_tx_task(void *param) {
  (void)param;
  tx_item_t item;
  for (;;) {
    if (xQueueReceive(s_txq, &item, portMAX_DELAY) == pdTRUE) {
      uint16_t conn = s_conn_handle;
      uint16_t hnd = s_write_handle;
      if (conn != BLE_HS_CONN_HANDLE_NONE && hnd != 0) {
        int rc = ble_gattc_write_no_rsp_flat(conn, hnd, item.data, item.len);
        if (rc != 0)
          ESP_LOGW(TAG, "GATT write failed rc=%d", rc);
        vTaskDelay(pdMS_TO_TICKS(WRITE_PACE_MS));
      }
    }
  }
}

void ble_init(const char *target_mac, order_t order) {
  s_order = order;
  s_target_mac[0] = '\0';
  if (target_mac && target_mac[0] != '\0') {
    snprintf(s_target_mac, sizeof(s_target_mac), "%s", target_mac);
  }

  s_lock = xSemaphoreCreateMutex();
  s_txq = xQueueCreate(12, sizeof(tx_item_t));

  const esp_timer_create_args_t settle_args = {.callback = on_settle_timer,
                                               .name = "rgb_settle"};
  const esp_timer_create_args_t reconn_args = {.callback = on_reconn_timer,
                                               .name = "rgb_reconn"};
  ESP_ERROR_CHECK(esp_timer_create(&settle_args, &s_settle_timer));
  ESP_ERROR_CHECK(esp_timer_create(&reconn_args, &s_reconn_timer));

  xTaskCreate(ble_tx_task, "ble_tx", 3072, NULL, 5, NULL);

  ESP_ERROR_CHECK(nimble_port_init());
  ble_hs_cfg.sync_cb = on_ble_sync;
  ble_hs_cfg.reset_cb = on_ble_reset;
  nimble_port_freertos_init(ble_host_task);
}

void ble_get_state(ble_state_t *out) {
  if (!out)
    return;
  xSemaphoreTake(s_lock, portMAX_DELAY);
  *out = s_state;
  xSemaphoreGive(s_lock);
}

bool ble_is_connected(void) {
  xSemaphoreTake(s_lock, portMAX_DELAY);
  bool ok = s_ready && s_state.connected;
  xSemaphoreGive(s_lock);
  return ok;
}

bool ble_query_status(void) {
  uint8_t frame[3];
  if (!ble_is_connected())
    return false;
  encode_query_status(frame);
  return enqueue_frame(frame, 3u);
}

bool ble_set_power(bool on) {
  uint8_t frame[3];
  if (!ble_is_connected())
    return false;
  encode_power(on, frame);
  xSemaphoreTake(s_lock, portMAX_DELAY);
  s_state.power = on;
  s_state.updated_ms = now_ms();
  xSemaphoreGive(s_lock);
  return enqueue_frame(frame, 3u);
}

static bool send_rgb_locked(bool fast) {
  uint8_t frame[7], sr, sg, sb;
  scale_rgb(s_state.hue_r, s_state.hue_g, s_state.hue_b,
            s_state.brightness_pct, &sr, &sg, &sb);
  uint8_t gr = gamma_encode(sr);
  uint8_t gg = gamma_encode(sg);
  uint8_t gb = gamma_encode(sb);
  size_t n = fast ? encode_fast_rgb(s_order, gr, gg, gb, 100u, frame)
                  : encode_static_rgb(s_order, gr, gg, gb, 100u, frame);
  if (n != 7u)
    return false;
  if (fast) {
    esp_timer_stop(s_settle_timer);
    esp_timer_start_once(s_settle_timer, SETTLE_DELAY_US);
  } else {
    esp_timer_stop(s_settle_timer);
  }
  return enqueue_frame(frame, 7u);
}

bool ble_set_color(uint8_t r, uint8_t g, uint8_t b, bool fast) {
  if (!ble_is_connected())
    return false;
  xSemaphoreTake(s_lock, portMAX_DELAY);
  s_state.power = true;
  s_state.mode_code = MODE_STATIC;
  s_state.hue_r = r;
  s_state.hue_g = g;
  s_state.hue_b = b;
  s_state.updated_ms = now_ms();
  bool ok = send_rgb_locked(fast);
  xSemaphoreGive(s_lock);
  return ok;
}

bool ble_set_brightness(uint8_t pct, bool fast) {
  if (!ble_is_connected())
    return false;
  if (pct > 100u)
    pct = 100u;
  xSemaphoreTake(s_lock, portMAX_DELAY);
  s_state.brightness_pct = pct;
  s_state.updated_ms = now_ms();
  bool ok = (s_state.mode_code == MODE_STATIC) ? send_rgb_locked(fast) : true;
  xSemaphoreGive(s_lock);
  return ok;
}

bool ble_set_mode(uint8_t mode_code) {
  if (!ble_is_connected())
    return false;
  if (mode_code == MODE_STATIC) {
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_state.power = true;
    s_state.mode_code = MODE_STATIC;
    s_state.updated_ms = now_ms();
    bool ok = send_rgb_locked(false);
    xSemaphoreGive(s_lock);
    return ok;
  }
  if (!mode_is_valid(mode_code))
    return false;
  uint8_t frame[4];
  xSemaphoreTake(s_lock, portMAX_DELAY);
  s_state.power = true;
  s_state.mode_code = mode_code;
  s_state.updated_ms = now_ms();
  uint8_t sp = s_state.speed_pct;
  xSemaphoreGive(s_lock);
  esp_timer_stop(s_settle_timer);
  if (encode_mode(mode_code, sp, frame) != 4u)
    return false;
  return enqueue_frame(frame, 4u);
}

bool ble_set_speed(uint8_t speed_pct) {
  if (!ble_is_connected())
    return false;
  if (speed_pct < 1u)
    speed_pct = 1u;
  if (speed_pct > 100u)
    speed_pct = 100u;
  uint8_t frame[4];
  xSemaphoreTake(s_lock, portMAX_DELAY);
  s_state.speed_pct = speed_pct;
  s_state.updated_ms = now_ms();
  uint8_t mc = s_state.mode_code;
  xSemaphoreGive(s_lock);
  if (mc == MODE_STATIC)
    return true;
  if (encode_mode(mc, speed_pct, frame) != 4u)
    return false;
  return enqueue_frame(frame, 4u);
}

void ble_release(uint32_t pause_sec) {
  if (pause_sec == 0u)
    pause_sec = 300u;
  esp_timer_stop(s_settle_timer);
  xSemaphoreTake(s_lock, portMAX_DELAY);
  s_state.released = true;
  uint16_t conn = s_conn_handle;
  xSemaphoreGive(s_lock);

  ble_gap_disc_cancel();
  if (conn != BLE_HS_CONN_HANDLE_NONE) {
    ble_gap_terminate(conn, BLE_ERR_REM_USER_CONN_TERM);
  }
  ESP_LOGI(TAG, "BLE released for %lu s", (unsigned long)pause_sec);
  schedule_reconnect_us((int64_t)pause_sec * 1000000LL);
}

void ble_resume(void) {
  esp_timer_stop(s_reconn_timer);
  xSemaphoreTake(s_lock, portMAX_DELAY);
  s_state.released = false;
  bool busy =
      s_ready || s_connecting || (s_conn_handle != BLE_HS_CONN_HANDLE_NONE);
  xSemaphoreGive(s_lock);
  if (!busy)
    start_scan();
}
