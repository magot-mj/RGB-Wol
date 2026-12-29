/* Production entry: NimBLE RGB strip + Wi-Fi/Tailscale + Hub Class A HTTP +
 * WoL. */
#include "http.h"
#include "microlink.h"
#include "net.h"
#include "rgb_ble.h"
#include "secrets.h"

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "nvs_flash.h"

#define TAG "rgb_main"

void app_main(void) {
  esp_log_level_set("ml_wg_mgr", ESP_LOG_WARN);
  esp_log_level_set("ml_derp", ESP_LOG_WARN);
  esp_log_level_set("ml_stun", ESP_LOG_WARN);
  esp_log_level_set("ml_coord", ESP_LOG_WARN);

  esp_err_t err = nvs_flash_init();
  if (err == ESP_ERR_NVS_NO_FREE_PAGES ||
      err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
    ESP_ERROR_CHECK(nvs_flash_erase());
    err = nvs_flash_init();
  }
  ESP_ERROR_CHECK(err);

  microlink_json_memory_init();

  ble_init(RGB_TARGET_MAC, RGB_CHANNEL_ORDER);
  net_init(WIFI_SSID, WIFI_PASS, TS_AUTH_KEY, TS_HOSTNAME);
  http_start(HUB_BEARER_TOKEN, OPTI_MAC);

  ESP_LOGI(TAG, "Started. Heap: internal=%u B, psram=%u B",
           (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
           (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
}
