/*
 * ohf_deep_encode.h — Standalone MIT C99 reference TX encoder for OHFD30 / OHFD60 / OHFD120
 * (open-hf-2800 deep-SNR asynchronous beacon & telemetry mode).
 *
 * Designed for direct drop-in use in microcontrollers (AVR, RP2040, ESP32, STM32) and JTEncode
 * paired with Si5351 / direct-synthesis continuous-phase 8-FSK transmitters:
 *   - Zero dynamic memory allocation (malloc/free never used)
 *   - Zero floating-point math (pure integer / bit arithmetic)
 *   - ~810 bytes of const ROM tables (stored in PROGMEM flash on AVR)
 *   - Compact stack footprint (~126 bytes of working buffers)
 *   - Output: exact 172 channel tones in [0..7]
 *
 * Tier parameters (tone spacing = 1 / T_sym, 8-FSK):
 *   OHFD_TIER_30  (0): T_sym = 160 ms, df = 6.2500 Hz (625 * 0.01 Hz), 27.52 s total, 50.0 Hz BW
 *   OHFD_TIER_60  (1): T_sym = 320 ms, df = 3.1250 Hz (313 * 0.01 Hz), 55.04 s total, 25.0 Hz BW
 *   OHFD_TIER_120 (2): T_sym = 640 ms, df = 1.5625 Hz (156 * 0.01 Hz), 110.08 s total, 12.5 Hz BW
 *
 * Default USB-DATA sub-band: 2500-2700 Hz (center 2600 Hz, clear of 500 Hz slots 1-4).
 *
 * Copyright (c) 2026 Jason Milldrum (NT7S) / open-hf-2800 contributors — MIT License
 */
#ifndef OHF_DEEP_ENCODE_H
#define OHF_DEEP_ENCODE_H

#include <stdint.h>
#include "JTEncode_pgmspace.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Override for custom Harvard-architecture setups; defaults to JTEncode's portable PROGMEM shim. */
#ifndef OHFD_PROGMEM
#define OHFD_PROGMEM PROGMEM
#endif
#ifndef OHFD_READ_U8
#define OHFD_READ_U8(p) pgm_read_byte(p)
#endif

#define OHFD_INFO_BYTES     15u
#define OHFD_MSG_BYTES      18u
#define OHFD_CODE_BYTES     54u
#define OHFD_TOTAL_SYMBOLS  172u
#define OHFD_CODE_BITS      432u

#define OHFD_TIER_30        0u
#define OHFD_TIER_60        1u
#define OHFD_TIER_120       2u

/* Self-describing 3-bit payload schema IDs (0..7) */
#define OHFD_SCHEMA_BEACON         0u
#define OHFD_SCHEMA_BALLOON        1u
#define OHFD_SCHEMA_WEATHER        2u
#define OHFD_SCHEMA_APRS_TELEM     3u
#define OHFD_SCHEMA_SHORT_TEXT     4u
#define OHFD_SCHEMA_EXTENDED_CALL  5u
#define OHFD_SCHEMA_PRECISION_POS  6u
#define OHFD_SCHEMA_RAW            7u

/* Beacon capability flags (Schema 0 / Schema 5) */
#define OHFD_CAP_NONE       0x00u
#define OHFD_CAP_QRP        0x01u
#define OHFD_CAP_POTA       0x02u
#define OHFD_CAP_SOTA       0x04u
#define OHFD_CAP_IGATE      0x08u
#define OHFD_CAP_BBS        0x10u
#define OHFD_CAP_WINLINK    0x20u
#define OHFD_CAP_WIDE       0x40u
#define OHFD_CAP_SPOTTER    0x80u

#define OHFD_POWER_NA       127   /* Sentinel for optional dBm field */

/* Return codes */
#define OHFD_OK                 0
#define OHFD_ERR_ARG           -1
#define OHFD_ERR_CALLSIGN      -2
#define OHFD_ERR_GRID          -3
#define OHFD_ERR_PAYLOAD       -4

/*
 * Common header + 38-bit schema-specific payload (schema 0..7).
 * Pass NULL or "" for grid6 to encode the NO_FIX sentinel (e.g., sunrise pre-GPS lock).
 * Pass OHFD_POWER_NA (127) for power_dbm to encode N/A; otherwise quantized to nearest
 * extended WSPR 0/3/7 step in [-30..+60] dBm.
 */
typedef struct {
    const char *callsign;  /* 2..8 chars in [0-9A-Z/] (up to 11 via schema 5 call_suffix) */
    uint8_t     ssid;      /* 0..15 */
    const char *grid6;     /* 4 or 6-char Maidenhead grid, or NULL/"" for NO_FIX */
    int8_t      power_dbm; /* -30..+60 dBm or OHFD_POWER_NA (127) */
    uint8_t     seq;       /* 0..7 rolling sequence counter */
    uint8_t     schema;    /* 0..7 */
    uint64_t    payload38; /* Pre-packed 38-bit schema payload (use helpers below) */
} ohfd_frame_t;

/* Pack a 6-character Maidenhead grid into 25 bits (or 0x1FFFFFF for NO_FIX). */
int ohfd_pack_grid(const char *grid, uint32_t *out_grid25);

/* Quantize TX power in dBm to the 5-bit index (31 = N/A). */
uint8_t ohfd_pack_power_dbm(int8_t power_dbm);

/* Schema payload builders (each returns 0 on success and populates *out_p38). */
int ohfd_payload_beacon(uint8_t caps, const char *tag5, uint64_t *out_p38);
int ohfd_payload_balloon(
    int8_t  grid8_suffix,  /* 0..99, or -1 for N/A */
    int32_t altitude_m,    /* 0..30660 (30 m steps), or -1 for N/A */
    int16_t temp_c,        /* -64..+62 C, or -128 for N/A */
    int32_t voltage_mv,    /* 1800..5520 mV (60 mV steps), or -1 for N/A */
    int16_t speed_kt,      /* 0..150 kt (5 kt steps), or -1 for N/A */
    uint8_t gps_live,      /* 0 or 1 */
    uint8_t status_bits,   /* 0..3 */
    uint64_t *out_p38
);
int ohfd_payload_weather(
    int16_t voltage_dv,    /* 0..252 (0.2 V steps), or -1 for N/A */
    int16_t temp_c,        /* -45..+81 C, or -128 for N/A */
    int32_t pressure_hpa,  /* 920..1046 hPa, or -1 for N/A */
    int16_t humidity_pct,  /* 0..100% (2% steps), or -1 for N/A */
    int16_t wind_kt,       /* 0..60 kt (2 kt steps), or -1 for N/A */
    uint8_t alarm_flags,   /* 6-bit mask */
    uint64_t *out_p38
);
int ohfd_payload_aprs_telem(const uint8_t ch[4], uint8_t digital_bits, uint64_t *out_p38);
int ohfd_payload_short_text(uint8_t category, const char *text6, uint64_t *out_p38);
int ohfd_payload_extended_call(const char *suffix3, uint8_t caps, uint16_t aux14, uint64_t *out_p38);
int ohfd_payload_precision_pos(
    uint8_t lat_sub7, uint8_t lon_sub7, uint8_t course_deg6,
    uint8_t speed_kt, uint16_t voltage_mv, int8_t temp_c, uint64_t *out_p38
);

/* Low-level pipeline helpers (also useful for golden-vector testing). */
uint32_t ohfd_crc24q(const uint8_t *data, uint32_t len);
int ohfd_pack_frame(const ohfd_frame_t *frame, uint8_t out_info[OHFD_INFO_BYTES]);
void ohfd_ldpc_encode(const uint8_t msg[OHFD_MSG_BYTES], uint8_t out_cw[OHFD_CODE_BYTES]);

/*
 * High-level one-shot encoder: packs frame -> CRC-24Q -> QC-LDPC(432,144) -> LFSR whiten
 * -> interleave -> Gray 8-FSK -> inserts 4x7 tier Costas arrays -> out_symbols[172] in [0..7].
 */
int ohfd_encode_symbols(
    const ohfd_frame_t *frame,
    uint8_t tier,
    uint8_t out_symbols[OHFD_TOTAL_SYMBOLS]
);

#ifdef __cplusplus
}
#endif

#endif /* OHF_DEEP_ENCODE_H */
