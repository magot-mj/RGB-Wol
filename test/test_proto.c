/* Native host unit tests for proto and wol.
 * Build & run:
 *   gcc -std=c99 -Wall -Wextra -Werror -Ifirmware/main \
 *       test/test_proto.c firmware/main/proto.c firmware/main/wol.c \
 *       -o test/test_proto && ./test/test_proto
 */
#include "proto.h"
#include "wol.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_failures = 0;

#define EXPECT_TRUE(cond) do { \
    if (!(cond)) { \
        fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        g_failures++; \
    } \
} while (0)

#define EXPECT_EQ_U(a, b) do { \
    unsigned long _a = (unsigned long)(a); \
    unsigned long _b = (unsigned long)(b); \
    if (_a != _b) { \
        fprintf(stderr, "FAIL %s:%d: %s (%lu) != %s (%lu)\n", \
                __FILE__, __LINE__, #a, _a, #b, _b); \
        g_failures++; \
    } \
} while (0)

#define EXPECT_MEM_EQ(a, b, n) do { \
    if (memcmp((a), (b), (n)) != 0) { \
        fprintf(stderr, "FAIL %s:%d: memory mismatch (%zu bytes)\n", \
                __FILE__, __LINE__, (size_t)(n)); \
        g_failures++; \
    } \
} while (0)

static void test_power_and_query(void) {
    uint8_t buf[3];
    const uint8_t exp_on[3] = {0xCC, 0x23, 0x33};
    const uint8_t exp_off[3] = {0xCC, 0x24, 0x33};
    const uint8_t exp_q[3] = {0xEF, 0x01, 0x77};

    EXPECT_EQ_U(encode_power(true, buf), 3);
    EXPECT_MEM_EQ(buf, exp_on, 3);

    EXPECT_EQ_U(encode_power(false, buf), 3);
    EXPECT_MEM_EQ(buf, exp_off, 3);

    EXPECT_EQ_U(encode_query_status(buf), 3);
    EXPECT_MEM_EQ(buf, exp_q, 3);
}

static void test_channel_order_roundtrip(void) {
    const order_t orders[] = {
        ORDER_RGB, ORDER_RBG, ORDER_GRB,
        ORDER_GBR, ORDER_BRG, ORDER_BGR
    };
    for (size_t i = 0; i < sizeof(orders) / sizeof(orders[0]); i++) {
        uint8_t wire[3], r = 0, g = 0, b = 0;
        remap_rgb(orders[i], 0x11, 0x22, 0x33, wire);
        unmap_rgb(orders[i], wire, &r, &g, &b);
        EXPECT_EQ_U(r, 0x11);
        EXPECT_EQ_U(g, 0x22);
        EXPECT_EQ_U(b, 0x33);
    }

    uint8_t grb[3];
    remap_rgb(ORDER_GRB, 0xAA, 0xBB, 0xCC, grb);
    EXPECT_EQ_U(grb[0], 0xBB);
    EXPECT_EQ_U(grb[1], 0xAA);
    EXPECT_EQ_U(grb[2], 0xCC);
}

static void test_static_and_fast_rgb(void) {
    uint8_t frame[7];

    /* Full brightness RGB */
    const uint8_t exp_static[7] = {0x56, 0xFF, 0x80, 0x20, 0x00, 0xF0, 0xAA};
    EXPECT_EQ_U(encode_static_rgb(ORDER_RGB, 0xFF, 0x80, 0x20, 100, frame), 7);
    EXPECT_MEM_EQ(frame, exp_static, 7);

    /* 50% brightness with GRB wire order: R=128, G=64, B=0 -> wire [64, 128, 0] */
    const uint8_t exp_grb[7] = {0x56, 64, 128, 0, 0x00, 0xF0, 0xAA};
    EXPECT_EQ_U(encode_static_rgb(ORDER_GRB, 255, 128, 0, 50, frame), 7);
    EXPECT_MEM_EQ(frame, exp_grb, 7);

    /* Fast non-persistent RGB */
    const uint8_t exp_fast[7] = {0x78, 0x40, 0x80, 0xFF, 0x00, 0xF0, 0xEE};
    EXPECT_EQ_U(encode_fast_rgb(ORDER_RGB, 0x40, 0x80, 0xFF, 100, frame), 7);
    EXPECT_MEM_EQ(frame, exp_fast, 7);

    /* Fast RGB avoids 00 00 00 via 10 05 05 guard */
    const uint8_t exp_fast_zero[7] = {0x78, 0x10, 0x05, 0x05, 0x00, 0xF0, 0xEE};
    EXPECT_EQ_U(encode_fast_rgb(ORDER_RGB, 0xFF, 0xFF, 0xFF, 0, frame), 7);
    EXPECT_MEM_EQ(frame, exp_fast_zero, 7);
}

static void test_modes_and_speed(void) {
    uint8_t frame[4];

    EXPECT_EQ_U(speed_pct_to_wire(100), 1);
    EXPECT_EQ_U(speed_pct_to_wire(1), 31);
    EXPECT_EQ_U(speed_pct_to_wire(0), 31);    /* clamped */
    EXPECT_EQ_U(speed_pct_to_wire(200), 1);   /* clamped */
    EXPECT_EQ_U(speed_wire_to_pct(1), 100);
    EXPECT_EQ_U(speed_wire_to_pct(31), 1);

    /* Valid built-in mode at max speed */
    const uint8_t exp_mode[4] = {0xBB, 0x25, 0x01, 0x44};
    EXPECT_EQ_U(encode_mode(0x25, 100, frame), 4);
    EXPECT_MEM_EQ(frame, exp_mode, 4);

    /* Upper band mode 0x63 at slowest speed */
    const uint8_t exp_mode63[4] = {0xBB, 0x63, 0x1F, 0x44};
    EXPECT_EQ_U(encode_mode(0x63, 1, frame), 4);
    EXPECT_MEM_EQ(frame, exp_mode63, 4);

    /* Invalid mode rejected */
    EXPECT_EQ_U(encode_mode(0x41, 50, frame), 0);
    EXPECT_EQ_U(encode_mode(0x00, 50, frame), 0);
    EXPECT_EQ_U(encode_mode(0x39, 50, frame), 0);

    /* Registry completeness: all 23 built-in modes + static slug */
    size_t count = 0;
    const mode_info_t *list = modes_list(&count);
    EXPECT_TRUE(list != NULL);
    EXPECT_EQ_U(count, MODE_COUNT);
    for (size_t i = 0; i < count; i++) {
        uint8_t code = 0;
        EXPECT_TRUE(mode_is_valid(list[i].code));
        EXPECT_TRUE(mode_from_slug(list[i].slug, &code));
        EXPECT_EQ_U(code, list[i].code);
        EXPECT_TRUE(strcmp(mode_slug(list[i].code), list[i].slug) == 0);
        EXPECT_TRUE(list[i].group != NULL && list[i].group[0] != '\0');
        EXPECT_TRUE(list[i].color != NULL && list[i].color[0] != '\0');
    }

    uint8_t static_code = 0;
    EXPECT_TRUE(mode_from_slug("static", &static_code));
    EXPECT_EQ_U(static_code, MODE_STATIC);
    EXPECT_TRUE(strcmp(mode_slug(MODE_STATIC), "static") == 0);
    EXPECT_TRUE(!mode_from_slug("nonexistent", &static_code));
}

static void test_decode_status(void) {
    /* Static ON, GRB wire order: wire [64, 128, 0] -> logical R=128, G=64, B=0 -> 50% of (255, 128, 0) */
    const uint8_t pkt[12] = {0x66, 0x01, 0x23, 0x41, 0x01, 0x0A, 64, 128, 0, 0x00, 0x00, 0x99};
    status_t st;
    EXPECT_TRUE(decode_status(pkt, sizeof(pkt), ORDER_GRB, &st));
    EXPECT_TRUE(st.power);
    EXPECT_TRUE(st.is_static);
    EXPECT_EQ_U(st.mode_code, 0x41);
    EXPECT_EQ_U(st.raw_r, 128);
    EXPECT_EQ_U(st.raw_g, 64);
    EXPECT_EQ_U(st.raw_b, 0);
    EXPECT_EQ_U(st.brightness_pct, 50);
    EXPECT_EQ_U(st.hue_r, 255);
    EXPECT_EQ_U(st.hue_g, 128);
    EXPECT_EQ_U(st.hue_b, 0);

    /* OFF in built-in mode 0x25, speed 1 (100%) */
    const uint8_t pkt_off[12] = {0x66, 0x01, 0x24, 0x25, 0x01, 0x01, 0, 0, 0, 0, 0, 0x99};
    EXPECT_TRUE(decode_status(pkt_off, sizeof(pkt_off), ORDER_RGB, &st));
    EXPECT_TRUE(!st.power);
    EXPECT_TRUE(!st.is_static);
    EXPECT_EQ_U(st.mode_code, 0x25);
    EXPECT_EQ_U(st.speed_pct, 100);
    EXPECT_EQ_U(st.brightness_pct, 0);

    /* Malformed packets rejected */
    EXPECT_TRUE(!decode_status(pkt, 11, ORDER_RGB, &st));
    uint8_t bad_hdr[12];
    memcpy(bad_hdr, pkt, 12);
    bad_hdr[0] = 0x55;
    EXPECT_TRUE(!decode_status(bad_hdr, 12, ORDER_RGB, &st));
    memcpy(bad_hdr, pkt, 12);
    bad_hdr[2] = 0x99;
    EXPECT_TRUE(!decode_status(bad_hdr, 12, ORDER_RGB, &st));
}

static void test_hex_helpers(void) {
    uint8_t r = 0, g = 0, b = 0;
    char out[8];

    EXPECT_TRUE(parse_hex_rgb("#ff802a", &r, &g, &b));
    EXPECT_EQ_U(r, 0xFF);
    EXPECT_EQ_U(g, 0x80);
    EXPECT_EQ_U(b, 0x2A);

    format_hex_rgb(r, g, b, out);
    EXPECT_TRUE(strcmp(out, "#ff802a") == 0);

    EXPECT_TRUE(parse_hex_rgb("#0A0B0C", &r, &g, &b));
    EXPECT_EQ_U(r, 0x0A);
    EXPECT_EQ_U(g, 0x0B);
    EXPECT_EQ_U(b, 0x0C);

    EXPECT_TRUE(!parse_hex_rgb("ff802a", &r, &g, &b));
    EXPECT_TRUE(!parse_hex_rgb("#fff", &r, &g, &b));
    EXPECT_TRUE(!parse_hex_rgb("#gggggg", &r, &g, &b));
    EXPECT_TRUE(!parse_hex_rgb(NULL, &r, &g, &b));
}

static void test_wol(void) {
    uint8_t mac[6];
    uint8_t pkt[WOL_PACKET_LEN];

    EXPECT_TRUE(wol_parse_mac("aa:bb:cc:dd:ee:ff", mac));
    EXPECT_EQ_U(mac[0], 0xAA);
    EXPECT_EQ_U(mac[5], 0xFF);

    EXPECT_TRUE(wol_parse_mac("12-34-56-78-9A-BC", mac));
    EXPECT_EQ_U(mac[0], 0x12);
    EXPECT_EQ_U(mac[5], 0xBC);

    /* Reject mixed separators, zero MAC, multicast MAC */
    EXPECT_TRUE(!wol_parse_mac("aa:bb-cc:dd:ee:ff", mac));
    EXPECT_TRUE(!wol_parse_mac("00:00:00:00:00:00", mac));
    EXPECT_TRUE(!wol_parse_mac("01:00:5e:00:00:01", mac));
    EXPECT_TRUE(!wol_parse_mac("aa:bb:cc", mac));

    EXPECT_EQ_U(wol_build_packet(mac, pkt), WOL_PACKET_LEN);
    for (int i = 0; i < 6; i++) {
        EXPECT_EQ_U(pkt[i], 0xFF);
    }
    for (int rep = 0; rep < 16; rep++) {
        EXPECT_MEM_EQ(pkt + 6 + rep * 6, mac, 6);
    }
}

static void test_gamma(void) {
    EXPECT_EQ_U(gamma_encode(0), 0);
    EXPECT_EQ_U(gamma_encode(1), 1);
    EXPECT_EQ_U(gamma_encode(128), 56);
    EXPECT_EQ_U(gamma_encode(255), 255);
    for (int i = 1; i < 256; i++) {
        EXPECT_TRUE(gamma_encode((uint8_t)i) >= gamma_encode((uint8_t)(i - 1)));
    }
    EXPECT_EQ_U(gamma_decode(0), 0);
    EXPECT_EQ_U(gamma_decode(56), 128);
    EXPECT_EQ_U(gamma_decode(255), 255);
    for (int lin = 0; lin < 256; lin++) {
        uint8_t s = gamma_decode((uint8_t)lin);
        int back = (int)gamma_encode(s);
        int diff = back > lin ? back - lin : lin - back;
        EXPECT_TRUE(diff <= 1);
    }
}

int main(void) {
    test_power_and_query();
    test_channel_order_roundtrip();
    test_static_and_fast_rgb();
    test_modes_and_speed();
    test_decode_status();
    test_hex_helpers();
    test_gamma();
    test_wol();

    if (g_failures > 0) {
        fprintf(stderr, "%d test(s) failed\n", g_failures);
        return 1;
    }
    printf("All proto + wol tests passed.\n");
    return 0;
}
