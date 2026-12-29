#include "proto.h"

#include <stdio.h>
#include <string.h>

static const mode_info_t k_modes[MODE_COUNT] = {
    {0x25u, "fade_7",        "7-Color",     "Fade",   "rainbow"},
    {0x26u, "red_pulse",     "Red",         "Pulse",  "#e8453c"},
    {0x27u, "green_pulse",   "Green",       "Pulse",  "#2ecc71"},
    {0x28u, "blue_pulse",    "Blue",        "Pulse",  "#3b82f6"},
    {0x29u, "yellow_pulse",  "Yellow",      "Pulse",  "#eab308"},
    {0x2Au, "cyan_pulse",    "Cyan",        "Pulse",  "#06b6d4"},
    {0x2Bu, "purple_pulse",  "Purple",      "Pulse",  "#a855f7"},
    {0x2Cu, "white_pulse",   "White",       "Pulse",  "#e5e7eb"},
    {0x2Du, "rg_fade",       "Red / Green", "Fade",   "#d97724"},
    {0x2Eu, "rb_fade",       "Red / Blue",  "Fade",   "#a844d9"},
    {0x2Fu, "gb_fade",       "Green / Blue","Fade",   "#24c4b6"},
    {0x30u, "strobe_7",      "7-Color",     "Strobe", "rainbow"},
    {0x31u, "red_strobe",    "Red",         "Strobe", "#e8453c"},
    {0x32u, "green_strobe",  "Green",       "Strobe", "#2ecc71"},
    {0x33u, "blue_strobe",   "Blue",        "Strobe", "#3b82f6"},
    {0x34u, "yellow_strobe", "Yellow",      "Strobe", "#eab308"},
    {0x35u, "cyan_strobe",   "Cyan",        "Strobe", "#06b6d4"},
    {0x36u, "purple_strobe", "Purple",      "Strobe", "#a855f7"},
    {0x37u, "white_strobe",  "White",       "Strobe", "#e5e7eb"},
    {0x38u, "jump_7",        "7-Color",     "Jump",   "rainbow"},
    {0x61u, "gradual_alt",   "RGB",         "Fade",   "rainbow"},
    {0x62u, "jump_alt",      "RGB",         "Jump",   "rainbow"},
    {0x63u, "strobe_alt",    "RGB",         "Strobe", "rainbow"},
};

static const uint8_t k_gamma22[256] = {
      0,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,
      1,   1,   1,   1,   1,   1,   1,   1,   1,   2,   2,   2,   2,   2,   2,   2,
      3,   3,   3,   3,   3,   4,   4,   4,   4,   5,   5,   5,   5,   6,   6,   6,
      6,   7,   7,   7,   8,   8,   8,   9,   9,   9,  10,  10,  11,  11,  11,  12,
     12,  13,  13,  13,  14,  14,  15,  15,  16,  16,  17,  17,  18,  18,  19,  19,
     20,  20,  21,  22,  22,  23,  23,  24,  25,  25,  26,  26,  27,  28,  28,  29,
     30,  30,  31,  32,  33,  33,  34,  35,  35,  36,  37,  38,  39,  39,  40,  41,
     42,  43,  43,  44,  45,  46,  47,  48,  49,  49,  50,  51,  52,  53,  54,  55,
     56,  57,  58,  59,  60,  61,  62,  63,  64,  65,  66,  67,  68,  69,  70,  71,
     73,  74,  75,  76,  77,  78,  79,  81,  82,  83,  84,  85,  87,  88,  89,  90,
     91,  93,  94,  95,  97,  98,  99, 100, 102, 103, 105, 106, 107, 109, 110, 111,
    113, 114, 116, 117, 119, 120, 121, 123, 124, 126, 127, 129, 130, 132, 133, 135,
    137, 138, 140, 141, 143, 145, 146, 148, 149, 151, 153, 154, 156, 158, 159, 161,
    163, 165, 166, 168, 170, 172, 173, 175, 177, 179, 181, 182, 184, 186, 188, 190,
    192, 194, 196, 197, 199, 201, 203, 205, 207, 209, 211, 213, 215, 217, 219, 221,
    223, 225, 227, 229, 231, 234, 236, 238, 240, 242, 244, 246, 248, 251, 253, 255,
};

static int hex_val(unsigned char c) {
    if (c >= '0' && c <= '9') return (int)(c - '0');
    if (c >= 'a' && c <= 'f') return (int)(c - 'a' + 10);
    if (c >= 'A' && c <= 'F') return (int)(c - 'A' + 10);
    return -1;
}

void remap_rgb(order_t order, uint8_t r, uint8_t g, uint8_t b, uint8_t out[3]) {
    if (!out) return;
    switch (order) {
    case ORDER_RBG: out[0] = r; out[1] = b; out[2] = g; break;
    case ORDER_GRB: out[0] = g; out[1] = r; out[2] = b; break;
    case ORDER_GBR: out[0] = g; out[1] = b; out[2] = r; break;
    case ORDER_BRG: out[0] = b; out[1] = r; out[2] = g; break;
    case ORDER_BGR: out[0] = b; out[1] = g; out[2] = r; break;
    case ORDER_RGB:
    default:        out[0] = r; out[1] = g; out[2] = b; break;
    }
}

void unmap_rgb(order_t order, const uint8_t wire[3], uint8_t *r, uint8_t *g, uint8_t *b) {
    uint8_t lr, lg, lb;
    if (!wire) return;
    switch (order) {
    case ORDER_RBG: lr = wire[0]; lb = wire[1]; lg = wire[2]; break;
    case ORDER_GRB: lg = wire[0]; lr = wire[1]; lb = wire[2]; break;
    case ORDER_GBR: lg = wire[0]; lb = wire[1]; lr = wire[2]; break;
    case ORDER_BRG: lb = wire[0]; lr = wire[1]; lg = wire[2]; break;
    case ORDER_BGR: lb = wire[0]; lg = wire[1]; lr = wire[2]; break;
    case ORDER_RGB:
    default:        lr = wire[0]; lg = wire[1]; lb = wire[2]; break;
    }
    if (r) *r = lr;
    if (g) *g = lg;
    if (b) *b = lb;
}

void scale_rgb(uint8_t r, uint8_t g, uint8_t b, uint8_t brightness_pct,
               uint8_t *out_r, uint8_t *out_g, uint8_t *out_b) {
    unsigned pct = brightness_pct > 100u ? 100u : brightness_pct;
    if (out_r) *out_r = (uint8_t)(((unsigned)r * pct + 50u) / 100u);
    if (out_g) *out_g = (uint8_t)(((unsigned)g * pct + 50u) / 100u);
    if (out_b) *out_b = (uint8_t)(((unsigned)b * pct + 50u) / 100u);
}

size_t encode_power(bool on, uint8_t out[3]) {
    if (!out) return 0u;
    out[0] = 0xCCu;
    out[1] = on ? POWER_ON : POWER_OFF;
    out[2] = 0x33u;
    return 3u;
}

size_t encode_query_status(uint8_t out[3]) {
    if (!out) return 0u;
    out[0] = 0xEFu;
    out[1] = 0x01u;
    out[2] = 0x77u;
    return 3u;
}

size_t encode_static_rgb(order_t order, uint8_t r, uint8_t g, uint8_t b,
                         uint8_t brightness_pct, uint8_t out[7]) {
    uint8_t sr, sg, sb, wire[3];
    if (!out) return 0u;
    scale_rgb(r, g, b, brightness_pct, &sr, &sg, &sb);
    remap_rgb(order, sr, sg, sb, wire);
    out[0] = 0x56u;
    out[1] = wire[0];
    out[2] = wire[1];
    out[3] = wire[2];
    out[4] = 0x00u;
    out[5] = 0xF0u;
    out[6] = 0xAAu;
    return 7u;
}

size_t encode_fast_rgb(order_t order, uint8_t r, uint8_t g, uint8_t b,
                       uint8_t brightness_pct, uint8_t out[7]) {
    uint8_t sr, sg, sb, wire[3];
    if (!out) return 0u;
    scale_rgb(r, g, b, brightness_pct, &sr, &sg, &sb);
    if (sr == 0u && sg == 0u && sb == 0u) {
        sr = 0x10u;
        sg = 0x05u;
        sb = 0x05u;
    }
    remap_rgb(order, sr, sg, sb, wire);
    out[0] = 0x78u;
    out[1] = wire[0];
    out[2] = wire[1];
    out[3] = wire[2];
    out[4] = 0x00u;
    out[5] = 0xF0u;
    out[6] = 0xEEu;
    return 7u;
}

size_t encode_mode(uint8_t mode_code, uint8_t speed_pct, uint8_t out[4]) {
    if (!out || !mode_is_valid(mode_code)) return 0u;
    out[0] = 0xBBu;
    out[1] = mode_code;
    out[2] = speed_pct_to_wire(speed_pct);
    out[3] = 0x44u;
    return 4u;
}

bool decode_status(const uint8_t *buf, size_t len, order_t order, status_t *out) {
    uint8_t mx;
    if (!buf || !out || len != STATUS_LEN) return false;
    if (buf[0] != 0x66u) return false;
    if (buf[2] != POWER_ON && buf[2] != POWER_OFF) return false;

    memset(out, 0, sizeof(*out));
    out->power = (buf[2] == POWER_ON);
    out->mode_code = buf[3];
    out->is_static = (buf[3] == MODE_STATIC);
    out->speed_wire = buf[5];
    out->speed_pct = speed_wire_to_pct(buf[5]);

    unmap_rgb(order, &buf[6], &out->raw_r, &out->raw_g, &out->raw_b);
    mx = out->raw_r;
    if (out->raw_g > mx) mx = out->raw_g;
    if (out->raw_b > mx) mx = out->raw_b;

    if (mx == 0u) {
        out->brightness_pct = 0u;
        out->hue_r = 0u;
        out->hue_g = 0u;
        out->hue_b = 0u;
    } else {
        unsigned m = (unsigned)mx;
        unsigned half = m / 2u;
        out->brightness_pct = (uint8_t)((m * 100u + 127u) / 255u);
        out->hue_r = (uint8_t)(((unsigned)out->raw_r * 255u + half) / m);
        out->hue_g = (uint8_t)(((unsigned)out->raw_g * 255u + half) / m);
        out->hue_b = (uint8_t)(((unsigned)out->raw_b * 255u + half) / m);
    }
    return true;
}

uint8_t speed_pct_to_wire(uint8_t speed_pct) {
    unsigned p = speed_pct;
    if (p < 1u) p = 1u;
    if (p > 100u) p = 100u;
    return (uint8_t)(WIRE_SPEED_MIN +
        ((100u - p) * (WIRE_SPEED_MAX - WIRE_SPEED_MIN) + 49u) / 99u);
}

uint8_t speed_wire_to_pct(uint8_t speed_wire) {
    unsigned w = speed_wire;
    if (w < WIRE_SPEED_MIN) w = WIRE_SPEED_MIN;
    if (w > WIRE_SPEED_MAX) w = WIRE_SPEED_MAX;
    return (uint8_t)(100u -
        ((w - WIRE_SPEED_MIN) * 99u + 15u) / (WIRE_SPEED_MAX - WIRE_SPEED_MIN));
}

bool mode_is_valid(uint8_t mode_code) {
    return (mode_code >= 0x25u && mode_code <= 0x38u) ||
           (mode_code >= 0x61u && mode_code <= 0x63u);
}

const mode_info_t *modes_list(size_t *count) {
    if (count) *count = MODE_COUNT;
    return k_modes;
}

const char *mode_slug(uint8_t mode_code) {
    if (mode_code == MODE_STATIC) return "static";
    for (size_t i = 0; i < MODE_COUNT; i++) {
        if (k_modes[i].code == mode_code) return k_modes[i].slug;
    }
    return NULL;
}

bool mode_from_slug(const char *slug, uint8_t *out_code) {
    if (!slug || !out_code) return false;
    if (strcmp(slug, "static") == 0) {
        *out_code = MODE_STATIC;
        return true;
    }
    for (size_t i = 0; i < MODE_COUNT; i++) {
        if (strcmp(k_modes[i].slug, slug) == 0) {
            *out_code = k_modes[i].code;
            return true;
        }
    }
    return false;
}

bool parse_hex_rgb(const char *hex, uint8_t *r, uint8_t *g, uint8_t *b) {
    int vals[6];
    if (!hex || !r || !g || !b) return false;
    if (hex[0] != '#' || strlen(hex) != 7u) return false;
    for (size_t i = 0; i < 6u; i++) {
        vals[i] = hex_val((unsigned char)hex[i + 1u]);
        if (vals[i] < 0) return false;
    }
    *r = (uint8_t)((vals[0] << 4) | vals[1]);
    *g = (uint8_t)((vals[2] << 4) | vals[3]);
    *b = (uint8_t)((vals[4] << 4) | vals[5]);
    return true;
}

void format_hex_rgb(uint8_t r, uint8_t g, uint8_t b, char out[8]) {
    if (!out) return;
    snprintf(out, 8, "#%02x%02x%02x", r, g, b);
}

uint8_t gamma_encode(uint8_t srgb) {
    return k_gamma22[srgb];
}

uint8_t gamma_decode(uint8_t linear) {
    if (linear == 0u) return 0u;
    if (linear == 255u) return 255u;
    uint8_t best = 0u;
    unsigned best_diff = 256u;
    for (unsigned i = 1u; i < 256u; i++) {
        unsigned v = k_gamma22[i];
        unsigned d = (v > linear) ? (v - linear) : (linear - v);
        if (d < best_diff) {
            best_diff = d;
            best = (uint8_t)i;
            if (d == 0u) break;
        }
    }
    return best;
}
