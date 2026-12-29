/*
 * ohf_deep_encode.c — Standalone MIT C99 reference TX encoder for OHFD30 / OHFD60 / OHFD120.
 *
 * Bit-for-bit identical to native/crates/ohf-phy/src/deep_snr.rs.
 * Zero malloc, zero floats, ~1019 bytes of ROM tables (AVR), ~126 bytes stack.
 */
#include "ohf_deep_encode.h"

#include <stddef.h>
#include <string.h>

#ifndef OHFD_PROGMEM
#define OHFD_PROGMEM
#endif
#ifndef OHFD_READ_U8
#define OHFD_READ_U8(p) (*(const uint8_t *)(p))
#endif
#ifndef OHFD_READ_U16
#define OHFD_READ_U16(p) (*(const uint16_t *)(p))
#endif
#ifndef OHFD_READ_U32
#define OHFD_READ_U32(p) (*(const uint32_t *)(p))
#endif

static const char OHFD_CALL_ALPHABET[] OHFD_PROGMEM = " 0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ/";
static const char OHFD_TEXT6_ALPHABET[] OHFD_PROGMEM =
    " 0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ/-+.?!:#@*=_()[]<>,;^$%&'\"~";

static const int8_t OHFD_POWER_TABLE_DBM[28] OHFD_PROGMEM = {
    -30, -27, -23, -20, -17, -13, -10, -7, -3, 0, 3, 7, 10, 13, 17, 20, 23, 27,
    30, 33, 37, 40, 43, 47, 50, 53, 57, 60
};

static const uint8_t OHFD_GRAY8_ENC[8] OHFD_PROGMEM = { 0, 1, 3, 2, 6, 7, 5, 4 };

static const uint8_t OHFD_COSTAS[3][7] OHFD_PROGMEM = {
    { 0, 1, 5, 3, 6, 2, 4 }, /* OHFD30 */
    { 0, 1, 6, 4, 3, 5, 2 }, /* OHFD60 */
    { 1, 3, 2, 5, 6, 0, 4 }  /* OHFD120 */
};

/* 648-byte (18 x 36) circulant systematic generator matrix P for QC-LDPC(432, 144), Z=8, seed=114 */
static const uint8_t OHFD_LDPC_G_CIRC[18][36] OHFD_PROGMEM = {
    { 0xBC, 0x69, 0x6E, 0x56, 0xF5, 0x81, 0x46, 0x76, 0x34, 0x81, 0xA6, 0x65, 0x11, 0x63, 0x3B, 0xEC, 0xBE, 0x4D, 0x50, 0x94, 0x3A, 0x88, 0x76, 0x79, 0x1D, 0xBD, 0x72, 0x90, 0xE2, 0x06, 0xD9, 0x6A, 0x74, 0x44, 0x5E, 0xE4 },
    { 0xF8, 0xCD, 0x23, 0x4A, 0xD3, 0x14, 0x3D, 0x68, 0x0A, 0x73, 0x39, 0xA4, 0x60, 0xE3, 0xEC, 0xD8, 0x7E, 0x72, 0xFE, 0x30, 0xF7, 0x03, 0xD9, 0xF1, 0xA8, 0xCA, 0x52, 0xA2, 0xD7, 0x7F, 0xA1, 0x93, 0xEF, 0x58, 0x7C, 0x7A },
    { 0x5B, 0x3C, 0xC9, 0x68, 0x1B, 0x02, 0x8D, 0x62, 0x9D, 0x9C, 0x73, 0x86, 0x42, 0xB9, 0x79, 0xC4, 0x63, 0xE6, 0x7A, 0xE6, 0x4D, 0x12, 0xF2, 0xB6, 0xC2, 0x89, 0x05, 0xE7, 0xF0, 0x5F, 0x89, 0x37, 0x98, 0x98, 0xAD, 0xE4 },
    { 0x15, 0xFA, 0x4D, 0x07, 0x28, 0xCE, 0x64, 0xBD, 0x33, 0x65, 0xF9, 0x70, 0x6F, 0x79, 0xC4, 0x7B, 0x05, 0x73, 0x09, 0x57, 0x88, 0x7B, 0x89, 0x2A, 0x03, 0xB6, 0xE8, 0x82, 0x20, 0x57, 0xF7, 0x9B, 0x11, 0xDB, 0x8A, 0x7A },
    { 0x63, 0xF1, 0xD6, 0xA6, 0xD5, 0x55, 0xE4, 0xD2, 0x6C, 0x82, 0xC2, 0x6A, 0x31, 0x50, 0x13, 0xA5, 0xBA, 0x85, 0xE5, 0xFD, 0xCA, 0x89, 0x26, 0xC6, 0x48, 0x9F, 0x20, 0x9C, 0xA5, 0x16, 0x43, 0x2C, 0x95, 0x4C, 0xB9, 0x28 },
    { 0xAF, 0x5A, 0xEF, 0x19, 0x96, 0xA0, 0xDD, 0x86, 0xE6, 0x95, 0x1C, 0x91, 0x29, 0x03, 0x94, 0x2D, 0xD2, 0x38, 0x29, 0xD1, 0x0B, 0x09, 0x69, 0x5F, 0x2B, 0xE9, 0xAE, 0x07, 0x7A, 0x20, 0x1A, 0xC1, 0x16, 0x48, 0xD7, 0x98 },
    { 0x1F, 0xE7, 0x58, 0x90, 0x62, 0xBA, 0x24, 0x62, 0x6C, 0xE1, 0x9C, 0x09, 0xBE, 0x6D, 0x60, 0xC4, 0x44, 0x39, 0x33, 0x1E, 0x23, 0xF5, 0xC0, 0x3E, 0xD4, 0x11, 0xC3, 0x69, 0x3A, 0xB3, 0x89, 0xC9, 0x46, 0xAF, 0x8F, 0x91 },
    { 0x24, 0x8C, 0x2B, 0x79, 0x10, 0x7E, 0xF5, 0x5D, 0xD8, 0x35, 0x1A, 0x97, 0x45, 0xF5, 0x5C, 0xBA, 0x02, 0x34, 0x0F, 0x32, 0xD9, 0x2A, 0xB8, 0x48, 0xC1, 0x7A, 0x89, 0x56, 0x59, 0x12, 0x75, 0xA1, 0xB3, 0x51, 0x12, 0x5C },
    { 0x84, 0x84, 0xC2, 0xCE, 0x21, 0xA1, 0x58, 0x92, 0xC2, 0xDB, 0x57, 0x6C, 0x13, 0xDF, 0x97, 0xA5, 0x24, 0xAE, 0x0C, 0xCF, 0x9B, 0x98, 0x2F, 0x09, 0x97, 0x20, 0x06, 0xA6, 0x78, 0x8C, 0x4A, 0x75, 0x37, 0xC4, 0x42, 0x46 },
    { 0x85, 0xD8, 0x05, 0x6E, 0x9D, 0xDD, 0x1F, 0x37, 0x28, 0x56, 0xB6, 0xE6, 0xDC, 0xDB, 0x28, 0x6E, 0xB3, 0x4D, 0x16, 0x97, 0xDC, 0xE6, 0x50, 0x0B, 0xC1, 0xD3, 0x9F, 0xA5, 0xC6, 0x2C, 0xDC, 0x6B, 0xBB, 0x37, 0xD2, 0x6E },
    { 0x23, 0x75, 0x20, 0xFD, 0x22, 0x00, 0x91, 0x11, 0x23, 0xB3, 0x60, 0xDF, 0xFC, 0x66, 0x3B, 0x22, 0x44, 0xC2, 0x70, 0xB3, 0xC2, 0xE6, 0x76, 0x46, 0xA2, 0xED, 0x14, 0x7F, 0x7E, 0x0E, 0x44, 0x16, 0x85, 0x37, 0x93, 0x93 },
    { 0x41, 0xC7, 0xCA, 0x9B, 0xD5, 0x09, 0x30, 0x6F, 0xCB, 0xCB, 0x70, 0x99, 0xB7, 0xD5, 0x5C, 0xDE, 0xBA, 0xE0, 0x00, 0xC6, 0xD3, 0xBD, 0xBC, 0x82, 0xFF, 0x3E, 0x36, 0xD1, 0x7D, 0x48, 0xBD, 0x07, 0xA7, 0xFD, 0xA0, 0x9D },
    { 0x97, 0x2F, 0xAD, 0xC4, 0x69, 0x32, 0xE8, 0xF6, 0x69, 0x05, 0x2C, 0x4C, 0x6A, 0x86, 0x1C, 0xED, 0x2D, 0x50, 0xF1, 0x3F, 0x84, 0x53, 0x30, 0x2F, 0x9C, 0x12, 0xF3, 0x2C, 0x65, 0xAB, 0xDF, 0xC2, 0x09, 0x9A, 0xCB, 0x3F },
    { 0xA1, 0x5B, 0x29, 0xF8, 0x96, 0x80, 0xD8, 0x85, 0xC7, 0xD1, 0x3B, 0x8F, 0x56, 0x83, 0xE4, 0x0B, 0xD2, 0x76, 0x2C, 0x8A, 0xB1, 0xB3, 0xC9, 0x43, 0x63, 0x6A, 0x5A, 0xBE, 0xAF, 0xC1, 0x16, 0xB3, 0x63, 0x9D, 0xD0, 0x91 },
    { 0x58, 0xF9, 0x70, 0x86, 0xBB, 0xBF, 0xD6, 0xF7, 0x74, 0x5F, 0x96, 0x68, 0xAB, 0x51, 0xD6, 0xEF, 0x77, 0x2D, 0xF3, 0x3B, 0xA2, 0x5D, 0xAD, 0xB0, 0x59, 0xE9, 0x9E, 0x6C, 0xCA, 0x83, 0xDF, 0x69, 0x45, 0xEA, 0x2C, 0x49 },
    { 0x2B, 0x80, 0x5E, 0xE7, 0x85, 0x40, 0x11, 0x13, 0xB9, 0xCF, 0x91, 0x7E, 0x7C, 0xAF, 0x49, 0x26, 0xB0, 0x23, 0xCA, 0xF9, 0x04, 0xE3, 0x92, 0x54, 0x24, 0x6F, 0xA6, 0xD3, 0x9A, 0x5B, 0x4C, 0x19, 0x08, 0x1F, 0x15, 0xB6 },
    { 0xA1, 0xA6, 0x0C, 0xA1, 0xD7, 0xEA, 0x7F, 0x5F, 0x0E, 0xC1, 0xF7, 0x1A, 0x25, 0x39, 0x82, 0xBE, 0xEA, 0xAF, 0xA0, 0x71, 0x56, 0x29, 0x05, 0x47, 0xAE, 0x97, 0x47, 0x6A, 0x20, 0x43, 0x7D, 0x7D, 0xA8, 0x49, 0xD1, 0xF8 },
    { 0x69, 0xB8, 0xD5, 0xA7, 0x9E, 0x9A, 0x3D, 0x55, 0x20, 0x4D, 0xEA, 0x72, 0xE4, 0x3C, 0x3A, 0xAA, 0xD3, 0xD1, 0xA3, 0xB9, 0x1D, 0x27, 0x74, 0x52, 0xE6, 0x60, 0x19, 0xCE, 0x0D, 0xA0, 0x55, 0xAE, 0x3A, 0x39, 0x94, 0x34 }
};

static char to_upper_ascii(char c) {
    if (c >= 'a' && c <= 'z') {
        return (char)(c - ('a' - 'A'));
    }
    return c;
}

static int find_char_idx(const char *alphabet, uint32_t alpha_len, char ch) {
    uint32_t i;
    for (i = 0; i < alpha_len; ++i) {
        if ((char)OHFD_READ_U8(&alphabet[i]) == ch) {
            return (int)i;
        }
    }
    return -1;
}

static int is_ws(char c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}

static int trim_bounds(const char *s, size_t *out_start, size_t *out_len) {
    size_t len;
    size_t start = 0;
    if (!s) {
        *out_start = 0;
        *out_len = 0;
        return 0;
    }
    len = strlen(s);
    while (start < len && is_ws(s[start])) {
        ++start;
    }
    while (len > start && is_ws(s[len - 1])) {
        --len;
    }
    *out_start = start;
    *out_len = len - start;
    return 0;
}

static int pack_base38(const char *s, uint32_t width, uint64_t *out_val) {
    size_t start = 0, len = 0;
    uint32_t i;
    uint64_t val = 0;
    trim_bounds(s, &start, &len);
    if (len > width) {
        return OHFD_ERR_CALLSIGN;
    }
    for (i = 0; i < width; ++i) {
        char ch = (i < len) ? to_upper_ascii(s[start + i]) : ' ';
        int idx;
        if (i < len && ch == ' ') {
            return OHFD_ERR_CALLSIGN;
        }
        idx = find_char_idx(OHFD_CALL_ALPHABET, 38u, ch);
        if (idx < 0) {
            return OHFD_ERR_CALLSIGN;
        }
        val = val * 38u + (uint64_t)idx;
    }
    *out_val = val;
    return OHFD_OK;
}

static int pack_text6(const char *s, uint32_t max_chars, uint64_t *out_val) {
    size_t len = 0;
    uint32_t i;
    uint64_t val = 0;
    if (s) {
        len = strlen(s);
        while (len > 0 && is_ws(s[len - 1])) {
            --len;
        }
    }
    if (len > max_chars) {
        return OHFD_ERR_PAYLOAD;
    }
    for (i = 0; i < max_chars; ++i) {
        char ch = (i < len) ? to_upper_ascii(s[i]) : ' ';
        int idx = find_char_idx(OHFD_TEXT6_ALPHABET, 64u, ch);
        if (idx < 0) {
            return OHFD_ERR_PAYLOAD;
        }
        val = (val << 6) | (uint64_t)idx;
    }
    *out_val = val;
    return OHFD_OK;
}

int ohfd_pack_grid(const char *grid, uint32_t *out_grid25) {
    size_t start = 0, len = 0;
    char g[6];
    uint32_t f1, f2, s1, s2, u1, u2;
    if (!out_grid25) {
        return OHFD_ERR_ARG;
    }
    trim_bounds(grid, &start, &len);
    if (len == 0) {
        *out_grid25 = 0x1FFFFFFu; /* NO_FIX */
        return OHFD_OK;
    }
    if (len == 4) {
        g[0] = to_upper_ascii(grid[start + 0]);
        g[1] = to_upper_ascii(grid[start + 1]);
        g[2] = grid[start + 2];
        g[3] = grid[start + 3];
        g[4] = 'M';
        g[5] = 'M';
    } else if (len >= 6) {
        g[0] = to_upper_ascii(grid[start + 0]);
        g[1] = to_upper_ascii(grid[start + 1]);
        g[2] = grid[start + 2];
        g[3] = grid[start + 3];
        g[4] = to_upper_ascii(grid[start + 4]);
        g[5] = to_upper_ascii(grid[start + 5]);
    } else {
        return OHFD_ERR_GRID;
    }
    if (g[0] < 'A' || g[0] > 'R' || g[1] < 'A' || g[1] > 'R' ||
        g[2] < '0' || g[2] > '9' || g[3] < '0' || g[3] > '9' ||
        g[4] < 'A' || g[4] > 'X' || g[5] < 'A' || g[5] > 'X') {
        return OHFD_ERR_GRID;
    }
    f1 = (uint32_t)(g[0] - 'A');
    f2 = (uint32_t)(g[1] - 'A');
    s1 = (uint32_t)(g[2] - '0');
    s2 = (uint32_t)(g[3] - '0');
    u1 = (uint32_t)(g[4] - 'A');
    u2 = (uint32_t)(g[5] - 'A');
    *out_grid25 = ((((f1 * 18u + f2) * 10u + s1) * 10u + s2) * 24u + u1) * 24u + u2;
    return OHFD_OK;
}

uint8_t ohfd_pack_power_dbm(int8_t power_dbm) {
    uint8_t best_idx = 0;
    int16_t best_err = 32767;
    uint8_t i;
    if (power_dbm == OHFD_POWER_NA) {
        return 31u;
    }
    for (i = 0; i < 28u; ++i) {
        int8_t tbl = (int8_t)OHFD_READ_U8(&OHFD_POWER_TABLE_DBM[i]);
        int16_t err = (int16_t)tbl - (int16_t)power_dbm;
        if (err < 0) {
            err = (int16_t)(-err);
        }
        if (err < best_err) {
            best_err = err;
            best_idx = i;
        }
    }
    return best_idx;
}

static int16_t clamp_i16(int16_t v, int16_t lo, int16_t hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

int ohfd_payload_beacon(uint8_t caps, const char *tag5, uint64_t *out_p38) {
    uint64_t tag30 = 0;
    int rc;
    if (!out_p38) return OHFD_ERR_ARG;
    rc = pack_text6(tag5, 5u, &tag30);
    if (rc != OHFD_OK) return rc;
    *out_p38 = (((uint64_t)caps) << 30) | tag30;
    return OHFD_OK;
}

typedef struct {
    uint32_t start_hz;
    uint32_t step_hz;
    uint16_t count;
} ohfd_freq_seg_t;

static const ohfd_freq_seg_t OHFD_FREQ_SEGS[21] OHFD_PROGMEM = {
    {   1800000u,   100u, 2001u }, /* 160m */
    {   3500000u,   100u, 5001u }, /* 80m */
    {   5250000u,   100u, 1601u }, /* 60m */
    {   7000000u,   100u, 3001u }, /* 40m */
    {  10100000u,   100u,  501u }, /* 30m */
    {  14000000u,   100u, 3501u }, /* 20m */
    {  18068000u,   100u, 1001u }, /* 17m */
    {  21000000u,   100u, 4501u }, /* 15m */
    {  24890000u,   100u, 1001u }, /* 12m */
    {  28000000u,   100u, 2001u }, /* 10m CW/Digi */
    {  28300000u,   100u, 2001u }, /* 10m SSB */
    {  29500000u,  5000u,   41u }, /* 10m FM */
    {  50000000u,   100u, 1501u }, /* 6m CW/SSB */
    {  50250000u,   100u, 1001u }, /* 6m Digi/SSB */
    {  52500000u,  5000u,   21u }, /* 6m FM */
    { 144000000u,   100u, 3501u }, /* 2m Weak-Sig */
    { 145200000u, 12500u,   33u }, /* 2m FM R1/R3 */
    { 146400000u,  5000u,   41u }, /* 2m FM R2 */
    { 147420000u,  5000u,   34u }, /* 2m FM R2 upper */
    { 433400000u, 12500u,   17u }, /* 70cm FM R1 */
    { 446000000u,  5000u,   21u }  /* 70cm FM R2 */
};

uint16_t ohfd_freq_hz_to_idx(uint32_t freq_hz) {
    uint32_t base = 0;
    uint32_t i;
    for (i = 0; i < 21u; ++i) {
        uint32_t start_hz = OHFD_READ_U32(&OHFD_FREQ_SEGS[i].start_hz);
        uint32_t step_hz = OHFD_READ_U32(&OHFD_FREQ_SEGS[i].step_hz);
        uint32_t count = (uint32_t)OHFD_READ_U16(&OHFD_FREQ_SEGS[i].count);
        uint32_t end_hz = start_hz + (count - 1u) * step_hz;
        if (freq_hz >= start_hz && freq_hz <= end_hz) {
            uint32_t off = (freq_hz - start_hz + step_hz / 2u) / step_hz;
            if (off < count) {
                return (uint16_t)(base + off);
            }
        }
        base += count;
    }
    return OHFD_FREQ_IDX_NA;
}

int ohfd_payload_balloon(
    int8_t gps_even_sec, int8_t grid8_suffix, int32_t altitude_m,
    int16_t temp_c, int32_t voltage_mv, int16_t speed_kt,
    uint64_t *out_p38
) {
    uint64_t gt, g8, alt, temp, volt, spd;
    if (!out_p38) return OHFD_ERR_ARG;
    if (gps_even_sec == OHFD_GPS_NO_FIX) {
        gt = 31u;
    } else if (gps_even_sec == OHFD_GPS_STALE) {
        gt = 30u;
    } else if (gps_even_sec >= 0 && gps_even_sec <= 58 && (gps_even_sec & 1) == 0) {
        gt = (uint64_t)(gps_even_sec / 2);
    } else {
        return OHFD_ERR_PAYLOAD;
    }
    if (grid8_suffix < 0) {
        g8 = 127u;
    } else if (grid8_suffix <= 99) {
        g8 = (uint64_t)grid8_suffix;
    } else {
        return OHFD_ERR_PAYLOAD;
    }
    if (altitude_m < 0) {
        alt = 1023u;
    } else if (altitude_m < 15990) {
        alt = ((uint64_t)altitude_m + 10u) / 20u;
        if (alt > 799u) alt = 799u;
    } else {
        uint64_t above = (altitude_m > 16000) ? (uint64_t)(altitude_m - 16000) : 0u;
        alt = 800u + (above + 60u) / 120u;
        if (alt > 1022u) alt = 1022u;
    }
    if (temp_c == OHFD_TEMP_NA) {
        temp = 63u;
    } else {
        temp = (uint64_t)((clamp_i16(temp_c, -70, 54) + 70 + 1) / 2);
        if (temp > 62u) temp = 62u;
    }
    if (voltage_mv < 0) {
        volt = 63u;
    } else {
        int32_t mv = voltage_mv;
        if (mv < 1800) mv = 1800;
        if (mv > 5520) mv = 5520;
        volt = ((uint64_t)(mv - 1800) + 30u) / 60u;
        if (volt > 62u) volt = 62u;
    }
    if (speed_kt < 0) {
        spd = 15u;
    } else {
        spd = ((uint64_t)speed_kt + 6u) / 12u;
        if (spd > 14u) spd = 14u;
    }
    *out_p38 = (gt << 33) | (g8 << 26) | (alt << 16) | (temp << 10) | (volt << 4) | spd;
    return OHFD_OK;
}

int ohfd_payload_weather(
    int16_t voltage_dv, int16_t temp_tenths_c, int32_t pressure_hpa,
    int16_t humidity_pct, int16_t wind_kt, uint8_t alarm_flags,
    uint64_t *out_p38
) {
    uint64_t v, t, p, h, w, alm;
    if (!out_p38) return OHFD_ERR_ARG;
    if (voltage_dv < 0) {
        v = 127u;
    } else {
        v = ((uint64_t)voltage_dv + 1u) / 2u;
        if (v > 126u) v = 126u;
    }
    if (temp_tenths_c == OHFD_TEMP_TENTHS_NA) {
        t = 255u;
    } else {
        int16_t clamped = clamp_i16(temp_tenths_c, -450, 820);
        t = ((uint64_t)(clamped + 450) + 2u) / 5u;
        if (t > 254u) t = 254u;
    }
    if (pressure_hpa < 0) {
        p = 127u;
    } else {
        int32_t hpa = pressure_hpa;
        if (hpa < 930) hpa = 930;
        if (hpa > 1056) hpa = 1056;
        p = (uint64_t)(hpa - 930);
    }
    if (humidity_pct < 0) {
        h = 63u;
    } else {
        int16_t pct = clamp_i16(humidity_pct, 0, 100);
        h = ((uint64_t)pct + 1u) / 2u;
    }
    if (wind_kt < 0) {
        w = 31u;
    } else {
        w = ((uint64_t)wind_kt + 1u) / 2u;
        if (w > 30u) w = 30u;
    }
    alm = (uint64_t)(alarm_flags & 0x1Fu);
    *out_p38 = (v << 31) | (t << 23) | (p << 16) | (h << 10) | (w << 5) | alm;
    return OHFD_OK;
}

int ohfd_payload_aprs_telem(const uint8_t ch[4], uint8_t digital_bits, uint64_t *out_p38) {
    if (!ch || !out_p38) return OHFD_ERR_ARG;
    *out_p38 = (((uint64_t)ch[0]) << 30) |
               (((uint64_t)ch[1]) << 22) |
               (((uint64_t)ch[2]) << 14) |
               (((uint64_t)ch[3]) << 6) |
               ((uint64_t)(digital_bits & 0x3Fu));
    return OHFD_OK;
}

int ohfd_payload_short_text(uint8_t category, const char *text6, uint64_t *out_p38) {
    uint64_t txt36 = 0;
    int rc;
    if (!out_p38) return OHFD_ERR_ARG;
    rc = pack_text6(text6, 6u, &txt36);
    if (rc != OHFD_OK) return rc;
    *out_p38 = (((uint64_t)(category & 0x03u)) << 36) | txt36;
    return OHFD_OK;
}

int ohfd_payload_self_spot(
    uint16_t freq_idx, uint8_t mode, uint32_t activity_ref, uint64_t *out_p38
) {
    if (!out_p38) return OHFD_ERR_ARG;
    if (freq_idx != OHFD_FREQ_IDX_NA && freq_idx >= OHFD_SPOT_FREQ_COUNT) {
        return OHFD_ERR_PAYLOAD;
    }
    if (activity_ref > 0x7FFFFu) {
        return OHFD_ERR_PAYLOAD;
    }
    *out_p38 = (((uint64_t)(freq_idx & 0x7FFFu)) << 23) |
               (((uint64_t)(mode & 0x0Fu)) << 19) |
               ((uint64_t)(activity_ref & 0x7FFFFu));
    return OHFD_OK;
}

int ohfd_payload_precision_pos(
    uint8_t lat_sub7, uint8_t lon_sub7, int16_t course_deg,
    int16_t speed_kt, int16_t voltage_dv, int16_t temp_c,
    uint8_t check_in_status, uint64_t *out_p38
) {
    uint64_t crs, spd, volt, tmp;
    if (!out_p38) return OHFD_ERR_ARG;
    if (check_in_status > 8u) return OHFD_ERR_PAYLOAD;
    if (course_deg < 0) {
        crs = 31u;
    } else {
        uint16_t deg = (uint16_t)(course_deg % 360);
        crs = (uint64_t)(((deg + 6u) / 12u) % 30u);
    }
    if (speed_kt < 0) {
        spd = 31u;
    } else {
        spd = ((uint64_t)speed_kt + 1u) / 2u;
        if (spd > 30u) spd = 30u;
    }
    if (voltage_dv < 0) {
        volt = 31u;
    } else {
        volt = ((uint64_t)voltage_dv + 2u) / 5u;
        if (volt > 30u) volt = 30u;
    }
    if (temp_c == OHFD_TEMP_NA) {
        tmp = 31u;
    } else {
        tmp = (uint64_t)((clamp_i16(temp_c, -40, 80) + 40 + 2) / 4);
        if (tmp > 30u) tmp = 30u;
    }
    *out_p38 = (((uint64_t)(lat_sub7 & 0x7Fu)) << 31) |
               (((uint64_t)(lon_sub7 & 0x7Fu)) << 24) |
               (crs << 19) |
               (spd << 14) |
               (volt << 9) |
               (tmp << 4) |
               ((uint64_t)(check_in_status & 0x0Fu));
    return OHFD_OK;
}

int ohfd_payload_page_ack(const char *target_call6, uint8_t reason, uint64_t *out_p38) {
    size_t start = 0, len = 0;
    uint64_t call32 = 0;
    int rc;
    if (!out_p38 || !target_call6) return OHFD_ERR_ARG;
    trim_bounds(target_call6, &start, &len);
    if (len == 0u || len > 6u) return OHFD_ERR_CALLSIGN;
    rc = pack_base38(target_call6, 6u, &call32);
    if (rc != OHFD_OK) return rc;
    *out_p38 = (0ULL << 35) | (call32 << 3) | ((uint64_t)(reason & 0x07u));
    return OHFD_OK;
}

int ohfd_payload_emcomm_sitrep(
    uint8_t severity, uint8_t needs_mask, uint8_t headcount_bucket,
    int16_t battery_dv, uint16_t net_freq_idx, uint8_t net_mode,
    uint64_t *out_p38
) {
    uint64_t batt, body;
    if (!out_p38) return OHFD_ERR_ARG;
    if (net_freq_idx != OHFD_FREQ_IDX_NA && net_freq_idx >= OHFD_SPOT_FREQ_COUNT) {
        return OHFD_ERR_PAYLOAD;
    }
    if (battery_dv < 0) {
        batt = 31u;
    } else {
        batt = ((uint64_t)battery_dv + 2u) / 5u;
        if (batt > 30u) batt = 30u;
    }
    body = (((uint64_t)(severity & 0x0Fu)) << 31) |
           (((uint64_t)(needs_mask & 0x0Fu)) << 27) |
           (((uint64_t)(headcount_bucket & 0x0Fu)) << 23) |
           (batt << 18) |
           (((uint64_t)(net_freq_idx & 0x7FFFu)) << 3) |
           ((uint64_t)(net_mode & 0x07u));
    *out_p38 = (1ULL << 35) | body;
    return OHFD_OK;
}

int ohfd_payload_extended_call(const char *suffix3, uint8_t caps, uint16_t aux11, uint64_t *out_p38) {
    uint64_t suf16 = 0;
    int rc;
    if (!out_p38) return OHFD_ERR_ARG;
    rc = pack_base38(suffix3, 3u, &suf16);
    if (rc != OHFD_OK) return rc;
    *out_p38 = (2ULL << 35) | (suf16 << 19) | (((uint64_t)caps) << 11) | ((uint64_t)(aux11 & 0x7FFu));
    return OHFD_OK;
}

int ohfd_payload_raw35(uint64_t bits35, uint64_t *out_p38) {
    if (!out_p38) return OHFD_ERR_ARG;
    *out_p38 = (7ULL << 35) | (bits35 & ((1ULL << 35) - 1ULL));
    return OHFD_OK;
}

static void push_bits(uint8_t out[OHFD_INFO_BYTES], uint32_t *pos, uint64_t val, uint32_t nbits) {
    uint32_t i;
    for (i = nbits; i > 0u; --i) {
        if (((val >> (i - 1u)) & 1u) != 0u) {
            out[*pos / 8u] |= (uint8_t)(1u << (7u - (*pos % 8u)));
        }
        ++(*pos);
    }
}

int ohfd_pack_frame(const ohfd_frame_t *frame, uint8_t out_info[OHFD_INFO_BYTES]) {
    size_t start = 0, len = 0;
    uint64_t call42 = 0;
    uint32_t grid25 = 0;
    uint8_t pwr5;
    uint32_t pos = 0;
    int rc;

    if (!frame || !out_info || !frame->callsign) return OHFD_ERR_ARG;
    if (frame->ssid > 15u || frame->schema > 7u) return OHFD_ERR_ARG;

    trim_bounds(frame->callsign, &start, &len);
    if (len < 2u || len > 8u) return OHFD_ERR_CALLSIGN;
    rc = pack_base38(frame->callsign, 8u, &call42);
    if (rc != OHFD_OK) return rc;

    rc = ohfd_pack_grid(frame->grid6, &grid25);
    if (rc != OHFD_OK) return rc;

    pwr5 = ohfd_pack_power_dbm(frame->power_dbm);

    memset(out_info, 0, OHFD_INFO_BYTES);
    push_bits(out_info, &pos, call42, 42u);
    push_bits(out_info, &pos, (uint64_t)frame->ssid, 4u);
    push_bits(out_info, &pos, (uint64_t)grid25, 25u);
    push_bits(out_info, &pos, (uint64_t)pwr5, 5u);
    push_bits(out_info, &pos, (uint64_t)(frame->seq & 0x07u), 3u);
    push_bits(out_info, &pos, (uint64_t)frame->schema, 3u);
    push_bits(out_info, &pos, frame->payload38 & ((1ULL << 38) - 1ULL), 38u);
    return OHFD_OK;
}

uint32_t ohfd_crc24q(const uint8_t *data, uint32_t len) {
    uint32_t crc = 0xB704CEu;
    uint32_t i, b;
    for (i = 0; i < len; ++i) {
        crc ^= ((uint32_t)data[i]) << 16;
        for (b = 0; b < 8u; ++b) {
            crc <<= 1;
            if ((crc & 0x01000000u) != 0u) {
                crc ^= 0x01864CFBu;
            }
        }
    }
    return crc & 0x00FFFFFFu;
}

static uint8_t circ8_mul(uint8_t u, uint8_t g) {
    uint8_t acc = 0u;
    uint8_t r;
    for (r = 0; r < 8u; ++r) {
        if (((u >> (7u - r)) & 1u) != 0u) {
            uint8_t rot = (r == 0u) ? g : (uint8_t)((g >> r) | (uint8_t)(g << (8u - r)));
            acc ^= rot;
        }
    }
    return acc;
}

void ohfd_ldpc_encode(const uint8_t msg[OHFD_MSG_BYTES], uint8_t out_cw[OHFD_CODE_BYTES]) {
    uint8_t bi, bj;
    memcpy(out_cw, msg, OHFD_MSG_BYTES);
    for (bj = 0; bj < 36u; ++bj) {
        uint8_t acc = 0u;
        for (bi = 0; bi < 18u; ++bi) {
            uint8_t g = OHFD_READ_U8(&OHFD_LDPC_G_CIRC[bi][bj]);
            acc ^= circ8_mul(msg[bi], g);
        }
        out_cw[OHFD_MSG_BYTES + bj] = acc;
    }
}

static uint8_t get_bit(const uint8_t *buf, uint32_t bit_idx) {
    return (uint8_t)((buf[bit_idx / 8u] >> (7u - (bit_idx % 8u))) & 1u);
}

int ohfd_encode_symbols(
    const ohfd_frame_t *frame,
    uint8_t tier,
    uint8_t out_symbols[OHFD_TOTAL_SYMBOLS]
) {
    uint8_t msg[OHFD_MSG_BYTES];
    uint8_t cw[OHFD_CODE_BYTES];
    uint8_t interleaved[OHFD_CODE_BYTES];
    uint32_t crc;
    uint16_t lfsr = 0xACE1u;
    uint32_t i, j, d_idx = 0, out_idx = 0, block;
    int rc;

    if (!frame || !out_symbols || tier > OHFD_TIER_120) {
        return OHFD_ERR_ARG;
    }

    rc = ohfd_pack_frame(frame, msg);
    if (rc != OHFD_OK) {
        return rc;
    }

    crc = ohfd_crc24q(msg, OHFD_INFO_BYTES);
    msg[15] = (uint8_t)((crc >> 16) & 0xFFu);
    msg[16] = (uint8_t)((crc >> 8) & 0xFFu);
    msg[17] = (uint8_t)(crc & 0xFFu);

    ohfd_ldpc_encode(msg, cw);

    /* LFSR whitening + coprime interleaver (i * 137 + 19) % 432 into bit-packed 54-byte buffer */
    memset(interleaved, 0, sizeof(interleaved));
    for (i = 0; i < OHFD_CODE_BITS; ++i) {
        uint8_t wbit = (uint8_t)(lfsr & 1u);
        uint16_t fb = (uint16_t)((lfsr ^ (lfsr >> 2) ^ (lfsr >> 3) ^ (lfsr >> 5)) & 1u);
        uint8_t cbit = get_bit(cw, i);
        uint32_t dst = (i * 137u + 19u) % OHFD_CODE_BITS;
        lfsr = (uint16_t)((lfsr >> 1) | (fb << 15));
        if ((cbit ^ wbit) != 0u) {
            interleaved[dst / 8u] |= (uint8_t)(1u << (7u - (dst % 8u)));
        }
    }

    for (block = 0; block < 4u; ++block) {
        for (j = 0; j < 7u; ++j) {
            out_symbols[out_idx++] = OHFD_READ_U8(&OHFD_COSTAS[tier][j]);
        }
        if (block < 3u) {
            for (j = 0; j < 48u; ++j) {
                uint32_t bit0 = 3u * d_idx;
                uint8_t val = (uint8_t)((get_bit(interleaved, bit0) << 2) |
                                        (get_bit(interleaved, bit0 + 1u) << 1) |
                                        get_bit(interleaved, bit0 + 2u));
                out_symbols[out_idx++] = OHFD_READ_U8(&OHFD_GRAY8_ENC[val]);
                ++d_idx;
            }
        }
    }
    return OHFD_OK;
}
