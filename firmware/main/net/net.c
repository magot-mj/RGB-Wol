/* Wi-Fi STA, Tailscale (microlink), and Wake-on-LAN UDP transport. */
#include "net.h"
#include "wol.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "microlink.h"

#define TAG "net"

static microlink_t *s_ml;
static bool s_ml_started;
static bool s_has_ip;
static char s_ts_key[128];
static char s_ts_host[48];

static void on_ml_state(microlink_t *ml, microlink_state_t state, void *arg) {
  (void)arg;
  if (state == ML_STATE_CONNECTED) {
    char ip[16] = {0};
    microlink_ip_to_str(microlink_get_vpn_ip(ml), ip);
    ESP_LOGI(TAG, "Tailscale connected: %s", ip);
  } else {
    ESP_LOGI(TAG, "Tailscale state=%d", (int)state);
  }
}

static void maybe_start_tailscale(void) {
  if (s_ml_started)
    return;
  if (s_ts_key[0] == '\0' || strncmp(s_ts_key, "tskey-auth-replace", 18) == 0) {
    ESP_LOGW(TAG,
             "TS_AUTH_KEY unset/placeholder; skipping Tailscale (LAN-only)");
    return;
  }

  microlink_config_t cfg;
  memset(&cfg, 0, sizeof(cfg));
  cfg.auth_key = s_ts_key;
  cfg.device_name = s_ts_host[0] ? s_ts_host : "esp32-rgb";
  cfg.enable_derp = true;
  cfg.enable_stun = true;
  cfg.enable_disco = true;
  cfg.max_peers = 8;
  cfg.netcheck_override_enabled = true;
  cfg.netcheck_override_threshold_ms = 10;

  s_ml = microlink_init(&cfg);
  if (!s_ml) {
    ESP_LOGE(TAG, "microlink_init failed");
    return;
  }
  microlink_set_state_callback(s_ml, on_ml_state, NULL);
  esp_err_t rc = microlink_start(s_ml);
  if (rc != ESP_OK) {
    ESP_LOGE(TAG, "microlink_start failed: %s", esp_err_to_name(rc));
    return;
  }
  s_ml_started = true;
  ESP_LOGI(TAG, "Tailscale starting as \"%s\"...", cfg.device_name);
}

static void on_wifi_event(void *arg, esp_event_base_t base, int32_t id,
                          void *data) {
  (void)arg;
  if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
    esp_wifi_connect();
  } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
    s_has_ip = false;
    ESP_LOGW(TAG, "Wi-Fi disconnected; retrying...");
    esp_wifi_connect();
  } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
    ip_event_got_ip_t *ev = (ip_event_got_ip_t *)data;
    s_has_ip = true;
    ESP_LOGI(TAG, "Wi-Fi LAN IP: " IPSTR, IP2STR(&ev->ip_info.ip));
    maybe_start_tailscale();
  }
}

void net_init(const char *wifi_ssid, const char *wifi_pass,
              const char *ts_auth_key, const char *ts_hostname) {
  if (ts_auth_key)
    snprintf(s_ts_key, sizeof(s_ts_key), "%s", ts_auth_key);
  if (ts_hostname)
    snprintf(s_ts_host, sizeof(s_ts_host), "%s", ts_hostname);

  ESP_ERROR_CHECK(esp_netif_init());
  ESP_ERROR_CHECK(esp_event_loop_create_default());
  esp_netif_create_default_wifi_sta();

  wifi_init_config_t icfg = WIFI_INIT_CONFIG_DEFAULT();
  ESP_ERROR_CHECK(esp_wifi_init(&icfg));

  ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID,
                                             on_wifi_event, NULL));
  ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP,
                                             on_wifi_event, NULL));

  wifi_config_t wcfg;
  memset(&wcfg, 0, sizeof(wcfg));
  if (wifi_ssid)
    snprintf((char *)wcfg.sta.ssid, sizeof(wcfg.sta.ssid), "%s", wifi_ssid);
  if (wifi_pass)
    snprintf((char *)wcfg.sta.password, sizeof(wcfg.sta.password), "%s",
             wifi_pass);

  ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
  ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wcfg));
  ESP_ERROR_CHECK(esp_wifi_start());
}

bool net_send_wol(const char *mac_str) {
  uint8_t mac[6];
  uint8_t pkt[WOL_PACKET_LEN];
  if (!s_has_ip || !wol_parse_mac(mac_str, mac))
    return false;
  if (wol_build_packet(mac, pkt) != WOL_PACKET_LEN)
    return false;

  int fd = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
  if (fd < 0)
    return false;

  int yes = 1;
  setsockopt(fd, SOL_SOCKET, SO_BROADCAST, &yes, sizeof(yes));

  struct sockaddr_in dst;
  memset(&dst, 0, sizeof(dst));
  dst.sin_family = AF_INET;
  dst.sin_port = htons(9);
  dst.sin_addr.s_addr = htonl(INADDR_BROADCAST);

  bool ok = false;
  for (int i = 0; i < 3; i++) {
    if (sendto(fd, pkt, sizeof(pkt), 0, (struct sockaddr *)&dst, sizeof(dst)) ==
        (ssize_t)sizeof(pkt)) {
      ok = true;
    }
    vTaskDelay(pdMS_TO_TICKS(20));
  }
  close(fd);
  ESP_LOGI(TAG, "WoL magic packet %s -> %s", ok ? "sent" : "failed", mac_str);
  return ok;
}
