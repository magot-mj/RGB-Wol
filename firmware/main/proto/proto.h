
#ifndef PROTO_H
#define PROTO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MODE_STATIC        0x41u
#define POWER_ON           0x23u
#define POWER_OFF          0x24u
#define STATUS_LEN         12u
#define MODE_COUNT         23u

/* Standard Triones speed wire delay range: 0x01 = fastest, 0x1F (31) = slowest. */
#define WIRE_SPEED_MIN     1u
#define WIRE_SPEED_MAX     31u

typedef enum {
    ORDER_RGB = 0,
    ORDER_RBG = 1,
    ORDER_GRB = 2,
    ORDER_GBR = 3,
    ORDER_BRG = 4,
    ORDER_BGR = 5,
} order_t;

typedef struct {
    uint8_t code;
    const char *slug;   /* Hub enum value, e.g. "fade_7" */
    const char *label;  /* Human-readable UI label */
    const char *group;  /* Mode group pill, e.g. "Fade" */
    const char *color;  /* Accent hex ("#e8453c") or "rainbow" */
} mode_info_t;

typedef struct {
    bool power;
    bool is_static;
    uint8_t mode_code;      /* 0x41 for static, or 0x25..0x38 / 0x61..0x63 */
    uint8_t speed_wire;     /* Raw wire delay byte from data[5] */
    uint8_t speed_pct;      /* 1..100 (100 = fastest) */
    uint8_t raw_r;          /* Unmapped, brightness-scaled R (0..255) */
    uint8_t raw_g;          /* Unmapped, brightness-scaled G (0..255) */
    uint8_t raw_b;          /* Unmapped, brightness-scaled B (0..255) */
    uint8_t hue_r;          /* Normalized full-brightness R (0..255) */
    uint8_t hue_g;          /* Normalized full-brightness G (0..255) */
    uint8_t hue_b;          /* Normalized full-brightness B (0..255) */
    uint8_t brightness_pct; /* 0..100 derived from max(raw_r, raw_g, raw_b) */
} status_t;

/* Channel order mapping (logical RGB <-> wire order). */
void remap_rgb(order_t order, uint8_t r, uint8_t g, uint8_t b, uint8_t out[3]);
void unmap_rgb(order_t order, const uint8_t wire[3], uint8_t *r, uint8_t *g, uint8_t *b);

/* Scale logical RGB hue by brightness_pct (0..100, clamped). */
void scale_rgb(uint8_t r, uint8_t g, uint8_t b, uint8_t brightness_pct,
                       uint8_t *out_r, uint8_t *out_g, uint8_t *out_b);

/* Outbound frame encoders. Return frame length in bytes (0 on invalid input). */
size_t encode_power(bool on, uint8_t out[3]);
size_t encode_query_status(uint8_t out[3]);
size_t encode_static_rgb(order_t order, uint8_t r, uint8_t g, uint8_t b,
                                 uint8_t brightness_pct, uint8_t out[7]);
size_t encode_fast_rgb(order_t order, uint8_t r, uint8_t g, uint8_t b,
                               uint8_t brightness_pct, uint8_t out[7]);
size_t encode_mode(uint8_t mode_code, uint8_t speed_pct, uint8_t out[4]);

/* Inbound 12-byte 0x66 status decoder. Returns true on valid status frame. */
bool decode_status(const uint8_t *buf, size_t len, order_t order,
                           status_t *out);

/* Speed conversion: 1..100% (100 = fastest) <-> wire delay (1..31, 1 = fastest). */
uint8_t speed_pct_to_wire(uint8_t speed_pct);
uint8_t speed_wire_to_pct(uint8_t speed_wire);

/* Built-in mode registry (static 0x41 + 23 built-in modes). */
bool mode_is_valid(uint8_t mode_code);
const mode_info_t *modes_list(size_t *count);
const char *mode_slug(uint8_t mode_code);
bool mode_from_slug(const char *slug, uint8_t *out_code);

/* Hex color helpers ("#rrggbb"). */
bool parse_hex_rgb(const char *hex, uint8_t *r, uint8_t *g, uint8_t *b);
void format_hex_rgb(uint8_t r, uint8_t g, uint8_t b, char out[8]);

/* Perceptual gamma 2.2 LUT (sRGB <-> linear LED PWM). */
uint8_t gamma_encode(uint8_t srgb);
uint8_t gamma_decode(uint8_t linear);

#ifdef __cplusplus
}
#endif

#endif /* PROTO_H */
