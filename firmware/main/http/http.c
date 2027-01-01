/* Hub Class A HTTP server (/hub/{manifest,state,command}) and /wol endpoint. */
#include "http.h"
#include "net.h"
#include "proto.h"
#include "rgb_ble.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "esp_http_server.h"
#include "esp_log.h"

#define TAG "http"

static char s_token[96];
static char s_opti_mac[24];

static bool const_time_eq(const char *a, const char *b) {
  size_t la = strlen(a), lb = strlen(b);
  size_t n = la < lb ? la : lb;
  unsigned char diff = (unsigned char)(la ^ lb);
  for (size_t i = 0; i < n; i++) {
    diff |= (unsigned char)(a[i] ^ b[i]);
  }
  return diff == 0;
}

static bool check_auth(httpd_req_t *req) {
  if (s_token[0] == '\0')
    return true;
  size_t len = httpd_req_get_hdr_value_len(req, "Authorization");
  char hdr[128];
  char expected[112];
  snprintf(expected, sizeof(expected), "Bearer %s", s_token);
  if (len == 0 || len >= sizeof(hdr) ||
      httpd_req_get_hdr_value_str(req, "Authorization", hdr, sizeof(hdr)) !=
          ESP_OK ||
      !const_time_eq(hdr, expected)) {
    httpd_resp_set_status(req, "401 Unauthorized");
    httpd_resp_set_type(req, "application/json");
    httpd_resp_sendstr(req, "{\"error\":\"unauthorized\"}");
    return false;
  }
  return true;
}

static esp_err_t send_json(httpd_req_t *req, const char *status, cJSON *root) {
  char *txt = cJSON_PrintUnformatted(root);
  httpd_resp_set_status(req, status);
  httpd_resp_set_type(req, "application/json");
  esp_err_t rc = httpd_resp_sendstr(req, txt ? txt : "{}");
  cJSON_free(txt);
  cJSON_Delete(root);
  return rc;
}

static cJSON *build_state_obj(void) {
  ble_state_t st;
  ble_get_state(&st);

  char hex[8];
  format_hex_rgb(st.hue_r, st.hue_g, st.hue_b, hex);
  const char *slug = mode_slug(st.mode_code);

  cJSON *vals = cJSON_CreateObject();
  cJSON_AddBoolToObject(vals, "power", st.power);
  cJSON_AddStringToObject(vals, "color", hex);
  cJSON_AddNumberToObject(vals, "brightness", st.brightness_pct);
  cJSON_AddStringToObject(vals, "mode", slug ? slug : "static");
  cJSON_AddNumberToObject(vals, "speed", st.speed_pct);
  cJSON_AddBoolToObject(vals, "ble_connected", st.connected);

  cJSON *root = cJSON_CreateObject();
  cJSON_AddItemToObject(root, "values", vals);
  cJSON_AddNumberToObject(root, "updatedAtMs",
                          0); /* Hub stamps server epoch ms */
  return root;
}

static cJSON *add_visible_when(cJSON *ent, const char *key, const char *val) {
  cJSON *vw = cJSON_CreateObject();
  cJSON_AddStringToObject(vw, "entity", "mode");
  cJSON_AddStringToObject(vw, key, val);
  cJSON_AddItemToObject(ent, "visibleWhen", vw);
  return ent;
}

static esp_err_t handle_manifest(httpd_req_t *req) {
  if (!check_auth(req))
    return ESP_OK;

  cJSON *root = cJSON_CreateObject();
  cJSON_AddStringToObject(root, "id", "rgb-wol");
  cJSON_AddStringToObject(root, "name", "Room Lights");
  cJSON_AddStringToObject(root, "group", "Room");
  cJSON *ents = cJSON_AddArrayToObject(root, "entities");

  /* power */
  cJSON *e = cJSON_CreateObject();
  cJSON_AddStringToObject(e, "id", "power");
  cJSON_AddStringToObject(e, "label", "Power");
  cJSON_AddStringToObject(e, "type", "bool");
  cJSON_AddStringToObject(e, "access", "rw");
  cJSON_AddStringToObject(e, "prominence", "header");
  cJSON_AddItemToArray(ents, e);

  /* mode (grouped pills: Static | Fade | Pulse | Strobe | Jump) */
  e = cJSON_CreateObject();
  cJSON_AddStringToObject(e, "id", "mode");
  cJSON_AddStringToObject(e, "label", "Mode");
  cJSON_AddStringToObject(e, "type", "enum");
  cJSON_AddStringToObject(e, "access", "rw");
  cJSON_AddStringToObject(e, "prominence", "primary");
  cJSON *opts = cJSON_AddArrayToObject(e, "options");
  cJSON *opt = cJSON_CreateObject();
  cJSON_AddStringToObject(opt, "value", "static");
  cJSON_AddStringToObject(opt, "label", "Static");
  cJSON_AddStringToObject(opt, "group", "Static");
  cJSON_AddStringToObject(opt, "color", "#9bb0d4");
  cJSON_AddItemToArray(opts, opt);
  size_t mcount = 0;
  const mode_info_t *mlist = modes_list(&mcount);
  for (size_t i = 0; i < mcount; i++) {
    opt = cJSON_CreateObject();
    cJSON_AddStringToObject(opt, "value", mlist[i].slug);
    cJSON_AddStringToObject(opt, "label", mlist[i].label);
    cJSON_AddStringToObject(opt, "group", mlist[i].group);
    cJSON_AddStringToObject(opt, "color", mlist[i].color);
    cJSON_AddItemToArray(opts, opt);
  }
  cJSON_AddItemToArray(ents, e);

  /* color */
  e = cJSON_CreateObject();
  cJSON_AddStringToObject(e, "id", "color");
  cJSON_AddStringToObject(e, "label", "Color");
  cJSON_AddStringToObject(e, "type", "string");
  cJSON_AddStringToObject(e, "format", "color");
  cJSON_AddStringToObject(e, "access", "rw");
  cJSON_AddStringToObject(e, "prominence", "primary");
  add_visible_when(e, "eq", "static");
  cJSON_AddItemToArray(ents, e);

  /* brightness */
  e = cJSON_CreateObject();
  cJSON_AddStringToObject(e, "id", "brightness");
  cJSON_AddStringToObject(e, "label", "Brightness");
  cJSON_AddStringToObject(e, "type", "number");
  cJSON_AddStringToObject(e, "access", "rw");
  cJSON_AddStringToObject(e, "prominence", "primary");
  cJSON_AddStringToObject(e, "unit", "%");
  cJSON_AddNumberToObject(e, "min", 0);
  cJSON_AddNumberToObject(e, "max", 100);
  cJSON_AddNumberToObject(e, "step", 1);
  add_visible_when(e, "eq", "static");
  cJSON_AddItemToArray(ents, e);

  /* speed */
  e = cJSON_CreateObject();
  cJSON_AddStringToObject(e, "id", "speed");
  cJSON_AddStringToObject(e, "label", "Speed");
  cJSON_AddStringToObject(e, "type", "number");
  cJSON_AddStringToObject(e, "access", "rw");
  cJSON_AddStringToObject(e, "prominence", "primary");
  cJSON_AddStringToObject(e, "unit", "%");
  cJSON_AddNumberToObject(e, "min", 1);
  cJSON_AddNumberToObject(e, "max", 100);
  cJSON_AddNumberToObject(e, "step", 1);
  add_visible_when(e, "neq", "static");
  cJSON_AddItemToArray(ents, e);

  /* ble_connected */
  e = cJSON_CreateObject();
  cJSON_AddStringToObject(e, "id", "ble_connected");
  cJSON_AddStringToObject(e, "label", "BLE Link");
  cJSON_AddStringToObject(e, "type", "bool");
  cJSON_AddStringToObject(e, "access", "ro");
  cJSON_AddStringToObject(e, "prominence", "secondary");
  cJSON_AddItemToArray(ents, e);

  /* release_ble */
  e = cJSON_CreateObject();
  cJSON_AddStringToObject(e, "id", "release_ble");
  cJSON_AddStringToObject(e, "label", "Release BLE (5m)");
  cJSON_AddStringToObject(e, "type", "trigger");
  cJSON_AddStringToObject(e, "access", "wo");
  cJSON_AddStringToObject(e, "prominence", "secondary");
  cJSON_AddItemToArray(ents, e);

  /* wake_opti */
  e = cJSON_CreateObject();
  cJSON_AddStringToObject(e, "id", "wake_opti");
  cJSON_AddStringToObject(e, "label", "Wake Opti");
  cJSON_AddStringToObject(e, "type", "trigger");
  cJSON_AddStringToObject(e, "access", "wo");
  cJSON_AddStringToObject(e, "prominence", "secondary");
  cJSON_AddItemToArray(ents, e);

  return send_json(req, "200 OK", root);
}

static esp_err_t handle_state(httpd_req_t *req) {
  if (!check_auth(req))
    return ESP_OK;
  return send_json(req, "200 OK", build_state_obj());
}

static esp_err_t handle_command(httpd_req_t *req) {
  if (!check_auth(req))
    return ESP_OK;

  char body[512];
  if (req->content_len <= 0 || req->content_len >= (int)sizeof(body)) {
    cJSON *err = cJSON_CreateObject();
    cJSON_AddBoolToObject(err, "ok", false);
    cJSON_AddStringToObject(err, "outcome", "rejected");
    cJSON_AddStringToObject(err, "reason", "invalid body length");
    cJSON_AddItemToObject(err, "state", build_state_obj());
    return send_json(req, "400 Bad Request", err);
  }

  int got = 0;
  while (got < req->content_len) {
    int n = httpd_req_recv(req, body + got, req->content_len - got);
    if (n <= 0)
      return ESP_FAIL;
    got += n;
  }
  body[got] = '\0';

  cJSON *in = cJSON_Parse(body);
  const cJSON *ent_item =
      in ? cJSON_GetObjectItemCaseSensitive(in, "entity") : NULL;
  const cJSON *val_item =
      in ? cJSON_GetObjectItemCaseSensitive(in, "value") : NULL;
  const char *ent = cJSON_IsString(ent_item) ? ent_item->valuestring : NULL;

  bool ok = false;
  const char *outcome = "rejected";
  const char *reason = NULL;

  if (!ent) {
    reason = "missing entity";
  } else if (strcmp(ent, "release_ble") == 0) {
    ble_release(300);
    ok = true;
    outcome = "applied";
  } else if (strcmp(ent, "wake_opti") == 0) {
    ok = net_send_wol(s_opti_mac);
    outcome = ok ? "applied" : "rejected";
    if (!ok)
      reason = "wol send failed";
  } else if (!ble_is_connected()) {
    outcome = "offline";
    reason = "ble strip disconnected";
  } else if (strcmp(ent, "power") == 0 && cJSON_IsBool(val_item)) {
    ok = ble_set_power(cJSON_IsTrue(val_item));
    outcome = ok ? "applied" : "offline";
  } else if (strcmp(ent, "color") == 0 && cJSON_IsString(val_item)) {
    uint8_t r, g, b;
    if (parse_hex_rgb(val_item->valuestring, &r, &g, &b)) {
      ok = ble_set_color(r, g, b, false);
      outcome = ok ? "applied" : "offline";
    } else {
      reason = "expected #rrggbb";
    }
  } else if (strcmp(ent, "brightness") == 0 && cJSON_IsNumber(val_item)) {
    int v = val_item->valueint;
    if (v < 0)
      v = 0;
    if (v > 100)
      v = 100;
    ok = ble_set_brightness((uint8_t)v, true);
    outcome = ok ? "applied" : "offline";
  } else if (strcmp(ent, "mode") == 0 && cJSON_IsString(val_item)) {
    uint8_t code = 0;
    if (mode_from_slug(val_item->valuestring, &code)) {
      ok = ble_set_mode(code);
      outcome = ok ? "applied" : "offline";
    } else {
      reason = "unknown mode";
    }
  } else if (strcmp(ent, "speed") == 0 && cJSON_IsNumber(val_item)) {
    int v = val_item->valueint;
    if (v < 1)
      v = 1;
    if (v > 100)
      v = 100;
    ok = ble_set_speed((uint8_t)v);
    outcome = ok ? "applied" : "offline";
  } else {
    reason = "unsupported entity or value";
  }

  if (in)
    cJSON_Delete(in);

  cJSON *res = cJSON_CreateObject();
  cJSON_AddBoolToObject(res, "ok", ok);
  cJSON_AddStringToObject(res, "outcome", outcome);
  if (reason)
    cJSON_AddStringToObject(res, "reason", reason);
  cJSON_AddItemToObject(res, "state", build_state_obj());
  return send_json(req, "200 OK", res);
}

static esp_err_t handle_wol(httpd_req_t *req) {
  if (!check_auth(req))
    return ESP_OK;
  bool ok = net_send_wol(s_opti_mac);
  cJSON *res = cJSON_CreateObject();
  cJSON_AddBoolToObject(res, "ok", ok);
  return send_json(req, ok ? "200 OK" : "500 Internal Server Error", res);
}

void http_start(const char *bearer_token, const char *opti_mac) {
  if (bearer_token)
    snprintf(s_token, sizeof(s_token), "%s", bearer_token);
  if (opti_mac)
    snprintf(s_opti_mac, sizeof(s_opti_mac), "%s", opti_mac);

  httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
  cfg.stack_size = 6144;
  cfg.max_uri_handlers = 8;
  cfg.lru_purge_enable = true;
  cfg.recv_wait_timeout = 5;
  cfg.send_wait_timeout = 5;

  httpd_handle_t srv = NULL;
  ESP_ERROR_CHECK(httpd_start(&srv, &cfg));

  const httpd_uri_t routes[] = {
      {.uri = "/hub/manifest", .method = HTTP_GET, .handler = handle_manifest},
      {.uri = "/hub/state", .method = HTTP_GET, .handler = handle_state},
      {.uri = "/hub/command", .method = HTTP_POST, .handler = handle_command},
      {.uri = "/wol", .method = HTTP_POST, .handler = handle_wol},
  };
  for (size_t i = 0; i < sizeof(routes) / sizeof(routes[0]); i++) {
    ESP_ERROR_CHECK(httpd_register_uri_handler(srv, &routes[i]));
  }
  ESP_LOGI(TAG, "HTTP server listening on :80 (/hub/*, /wol)");
}
