/*
 * OHFD_Beacon_Si5351.ino — Standalone OHFD30 / OHFD60 / OHFD120 beacon transmitter
 * using Etherkit JTEncode + Etherkit Si5351Arduino (v2.x).
 *
 * OHFD30, OHFD60, and OHFD120 are open-hf-2800's asynchronous deep-SNR narrowband
 * 8-FSK beacon and telemetry modes (no NTP or GPS time sync required).
 *
 * Libraries (install via Arduino Library Manager):
 *   - Etherkit JTEncode (JTEncode.h)
 *   - Etherkit Si5351Arduino (si5351.h)
 *
 * RF SAFETY & LEGALITY:
 *   - The Si5351 outputs a square wave (~+10 dBm at 8 mA) rich in odd harmonics.
 *   - For local bench testing: use a dummy load / attenuator (never overdrive a receiver).
 *   - For on-air testing: a band-appropriate low-pass filter (LPF) is MANDATORY.
 *   - Set MY_CALLSIGN, MY_GRID6, and TX_POWER_DBM accurately before transmitting on air.
 *
 * SERIAL CONSOLE (115200 baud):
 *   3   Send one OHFD30  burst now (27.52 s, 6.2500 Hz spacing, 50.0 Hz BW)
 *   6   Send one OHFD60  burst now (55.04 s, 3.1250 Hz spacing, 25.0 Hz BW)
 *   1   Send one OHFD120 burst now (110.08 s, 1.5625 Hz spacing, 12.5 Hz BW)
 *   c   Send a 10 s steady calibration carrier at DIAL_FREQ_HZ + SUBBAND_CENTER_OFFSET_HZ
 *   a   Toggle automatic D30 -> D60 -> D120 beacon cycle (default: ON)
 *   s   Print current station/frequency settings
 *   x   Abort an active transmission immediately
 *   h   Show help
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
 * THE SOFTWARE.
 */

#include <stdint.h>
#include <Wire.h>
#include <si5351.h>
#include <JTEncode.h>

/* ==========================================================================
 * 1. USER CONFIGURATION — EDIT THESE BEFORE ON-AIR USE
 * ========================================================================== */

#define MY_CALLSIGN   "N0CALL"    /* 2..8 chars in [0-9A-Z/]; CHANGE BEFORE ON-AIR TX! */
#define MY_SSID       0           /* 0..15 */
#define MY_GRID6      "AA00aa"    /* 4 or 6-char Maidenhead grid (or NULL for NO_FIX) */
#define TX_POWER_DBM  10          /* Extended WSPR 0/3/7 dBm in -30..+60 (8 mA Si5351 ~ +10 dBm) */

/* open-hf-2800 US-FCC USB-DATA dial frequencies (Hz). The OHFD sub-band sits at
 * DIAL_FREQ_HZ + 2500..2700 Hz (center +2600 Hz), clear of the 4 narrow 500 Hz slots.
 *   160m: 1845000ULL   80m: 3581000ULL   40m: 7088000ULL   30m: 10133000ULL
 *    20m: 14145000ULL  17m: 18095000ULL  15m: 21165000ULL  12m: 24908000ULL
 *    10m: 28110000ULL   6m: 50330000ULL
 */
#define DIAL_FREQ_HZ              14145000ULL
#define SUBBAND_CENTER_OFFSET_HZ  2600L     /* Default OHFD center in USB passband (Hz) */

/* Sub-band frequency spreading:
 *   1 = pseudo-randomly place tone 0 inside [-75, +75 - bw] Hz around center (on-air friendly)
 *   0 = fix tone 0 at SUBBAND_CENTER_OFFSET_HZ + FIXED_OFFSET_HZ (convenient on the bench)
 */
#define RANDOMIZE_SUBBAND_OFFSET  0
#define FIXED_OFFSET_HZ           0L        /* Used when RANDOMIZE_SUBBAND_OFFSET == 0 */

/* Si5351 crystal & hardware setup */
#define TX_CLK            SI5351_CLK0
#define TX_DRIVE          SI5351_DRIVE_8MA   /* 2MA (~3 dBm) for bench, 8MA (~10 dBm) w/ LPF */
#define XTAL_LOAD_CAP     SI5351_CRYSTAL_LOAD_8PF
#define XTAL_FREQ_HZ      0UL                /* 0 = library default 25 MHz */
#define XTAL_CORR_PPB     0L                 /* Calibration correction in ppb (use 'c' cmd!) */

/* Lock PLLA to a fixed 700 MHz VCO (28 * 25 MHz) via set_freq_manual() so hopping tones
 * only changes Multisynth divider registers (zero PLL resets, glitch-free CP-8FSK).
 * Covers all HF/6m bands 1.8..54 MHz (MS divider stays within 12.9..389, well inside 8..900). */
#define USE_MANUAL_PLL    1
#define FIXED_PLL_HZ      700000000ULL

/* Optional external PA / T-R switch PTT pin (active HIGH) */
#define ENABLE_PTT_PIN    0
#define PTT_PIN           7
#define PTT_LEAD_MS       50UL
#define PTT_TAIL_MS       50UL

/* Status LED (solid ON during TX) */
#ifdef LED_BUILTIN
  #define STATUS_LED_PIN  LED_BUILTIN
#else
  #define STATUS_LED_PIN  -1
#endif

/* Automatic cycle timing (ms). Use 15000UL on the bench; 120000UL+ on the air. */
#define AUTO_CYCLE_DEFAULT    1
#define CYCLE_DELAY_MS        15000UL
#define CAL_CARRIER_MS        10000UL
#define SERIAL_BAUD           115200UL

/* ==========================================================================
 * 2. CONSTANTS & STATE
 * ========================================================================== */

static const uint64_t CENTIHZ_PER_HZ = 100ULL;
static const uint64_t FIXED_PLL_CHZ  = FIXED_PLL_HZ * 100ULL;

Si5351   si5351;
JTEncode jtencode;

static bool     g_si5351_ok  = false;
static bool     g_auto_cycle = (AUTO_CYCLE_DEFAULT != 0);
static uint8_t  g_seq        = 0;       /* Rolling 3-bit sequence (0..7) */
static uint8_t  g_tier_idx   = 0;       /* Rotates 0 -> 1 -> 2 (D30 -> D60 -> D120) */
#if RANDOMIZE_SUBBAND_OFFSET
static uint32_t g_rng_state  = 0x6D2B79F5UL;
#endif
static uint32_t g_next_tx_ms = 0;

/* ==========================================================================
 * 3. HELPERS
 * ========================================================================== */

#if RANDOMIZE_SUBBAND_OFFSET
static uint32_t xorshift32(void) {
  uint32_t x = g_rng_state;
  x ^= x << 13;
  x ^= x >> 17;
  x ^= x << 5;
  g_rng_state = x;
  return x;
}
#endif

static uint32_t tier_symbol_us(uint8_t tier) {
  switch (tier) {
    case OHFD_TIER_30:  return 160000UL;   /* 160 ms -> df = 6.2500 Hz, 27.52 s total */
    case OHFD_TIER_60:  return 320000UL;   /* 320 ms -> df = 3.1250 Hz, 55.04 s total */
    default:            return 640000UL;   /* 640 ms -> df = 1.5625 Hz, 110.08 s total */
  }
}

#if RANDOMIZE_SUBBAND_OFFSET
static uint32_t tier_bw_hz(uint8_t tier) {
  switch (tier) {
    case OHFD_TIER_30:  return 50UL;
    case OHFD_TIER_60:  return 25UL;
    default:            return 13UL;       /* 12.5 Hz rounded up for margin */
  }
}
#endif

static const char *tier_name(uint8_t tier) {
  switch (tier) {
    case OHFD_TIER_30:  return "OHFD30";
    case OHFD_TIER_60:  return "OHFD60";
    default:            return "OHFD120";
  }
}

/*
 * Exact tone offset in 0.01 Hz units (zero floating point, zero cumulative drift):
 *   OHFD30:  df = 6.2500 Hz -> tone * 625
 *   OHFD60:  df = 3.1250 Hz -> round(tone * 625 / 2)
 *   OHFD120: df = 1.5625 Hz -> round(tone * 625 / 4)
 */
static uint64_t tone_offset_chz(uint8_t tier, uint8_t tone) {
  uint64_t num = (uint64_t)tone * 625ULL;
  switch (tier) {
    case OHFD_TIER_30:  return num;
    case OHFD_TIER_60:  return (num + 1ULL) / 2ULL;
    default:            return (num + 2ULL) / 4ULL;
  }
}

static void set_rf_freq(uint64_t freq_chz) {
#if USE_MANUAL_PLL
  si5351.set_freq_manual(freq_chz, FIXED_PLL_CHZ, TX_CLK);
#else
  si5351.set_freq(freq_chz, TX_CLK);
#endif
}

static void set_tx_indicators(bool on) {
#if ENABLE_PTT_PIN
  digitalWrite(PTT_PIN, on ? HIGH : LOW);
#endif
  if (STATUS_LED_PIN >= 0) {
    digitalWrite(STATUS_LED_PIN, on ? HIGH : LOW);
  }
}

static void rf_key_on(uint64_t start_freq_chz) {
  set_rf_freq(start_freq_chz);
#if ENABLE_PTT_PIN
  digitalWrite(PTT_PIN, HIGH);
  delay(PTT_LEAD_MS);
#endif
  if (STATUS_LED_PIN >= 0) {
    digitalWrite(STATUS_LED_PIN, HIGH);
  }
  si5351.output_enable(TX_CLK, 1);
}

static void rf_key_off(void) {
  si5351.output_enable(TX_CLK, 0);
#if ENABLE_PTT_PIN
  delay(PTT_TAIL_MS);
#endif
  set_tx_indicators(false);
}

static int32_t choose_offset_hz(uint8_t tier) {
#if RANDOMIZE_SUBBAND_OFFSET
  int32_t bw = (int32_t)tier_bw_hz(tier);
  int32_t span = 150 - bw;           /* [-75, +75 - bw] Hz inside 200 Hz sub-band */
  if (span < 10) span = 10;
  return -75L + (int32_t)(xorshift32() % (uint32_t)span);
#else
  (void)tier;
  return FIXED_OFFSET_HZ;
#endif
}

static void print_u64_hz(uint64_t chz) {
  uint64_t whole = chz / 100ULL;
  uint32_t frac  = (uint32_t)(chz % 100ULL);
  Serial.print((unsigned long)whole);
  Serial.print('.');
  if (frac < 10) Serial.print('0');
  Serial.print(frac);
}

static void print_help(void) {
  Serial.println(F("\nCommands: 3=OHFD30  6=OHFD60  1=OHFD120  c=10s cal carrier  a=auto  s=status  x=abort  h=help"));
}

static void print_status(void) {
  uint64_t center_chz = (DIAL_FREQ_HZ + (uint64_t)SUBBAND_CENTER_OFFSET_HZ) * CENTIHZ_PER_HZ;
  Serial.print(F("Call: "));     Serial.print(MY_CALLSIGN);
  Serial.print(F("  SSID: "));   Serial.print(MY_SSID);
  Serial.print(F("  Grid: "));   Serial.print(MY_GRID6 ? MY_GRID6 : "NO_FIX");
  Serial.print(F("  Pwr: "));    Serial.print(TX_POWER_DBM); Serial.println(F(" dBm"));
  Serial.print(F("Dial: "));     Serial.print((unsigned long)DIAL_FREQ_HZ);
  Serial.print(F(" Hz  OHFD center: "));
  print_u64_hz(center_chz);
  Serial.println(F(" Hz"));
  Serial.print(F("Si5351: "));   Serial.print(g_si5351_ok ? F("OK") : F("NOT FOUND"));
  Serial.print(F("  Corr: "));   Serial.print(XTAL_CORR_PPB); Serial.print(F(" ppb"));
  Serial.print(F("  Auto: "));   Serial.print(g_auto_cycle ? F("ON") : F("OFF"));
  Serial.print(F("  Next seq: ")); Serial.println(g_seq);
}

/* Drain serial during TX and return true if user requested abort ('x'). */
static bool check_abort_key(void) {
  while (Serial.available() > 0) {
    char c = (char)Serial.read();
    if (c == 'x' || c == 'X') {
      return true;
    }
  }
  return false;
}

/* ==========================================================================
 * 4. ENCODE & TRANSMIT
 * ========================================================================== */

static bool transmit_ohfd(uint8_t tier) {
  uint8_t syms[OHFD_SYMBOL_COUNT];
  uint32_t sym_us = tier_symbol_us(tier);
  int32_t off_hz = choose_offset_hz(tier);
  int64_t base_offset_hz = (int64_t)SUBBAND_CENTER_OFFSET_HZ + (int64_t)off_hz;
  uint64_t tone0_chz = (uint64_t)((int64_t)DIAL_FREQ_HZ + base_offset_hz) * CENTIHZ_PER_HZ;
  uint8_t schema = OHFD_SCHEMA_BEACON;
  int rc = OHFD_OK;

  switch (tier) {
    case OHFD_TIER_30:
      /* Simple WSPR-style Schema 0 beacon call */
      rc = jtencode.ohfd30_encode(MY_CALLSIGN, MY_GRID6, TX_POWER_DBM, syms,
                                  MY_SSID, g_seq, OHFD_CAP_QRP, "TEST3");
      break;
    case OHFD_TIER_60: {
      /* Full typed-schema frame call (Schema 4: 6-character short text) */
      uint64_t p38 = 0;
      schema = OHFD_SCHEMA_SHORT_TEXT;
      rc = ohfd_payload_short_text(0u, "D60 OK", &p38);
      if (rc == OHFD_OK) {
        ohfd_frame_t frame;
        frame.callsign  = MY_CALLSIGN;
        frame.ssid      = MY_SSID;
        frame.grid6     = MY_GRID6;
        frame.power_dbm = TX_POWER_DBM;
        frame.seq       = g_seq;
        frame.schema    = schema;
        frame.payload38 = p38;
        rc = jtencode.ohfd60_encode(&frame, syms);
      }
      break;
    }
    default:
      rc = jtencode.ohfd120_encode(MY_CALLSIGN, MY_GRID6, TX_POWER_DBM, syms,
                                   MY_SSID, g_seq, OHFD_CAP_QRP, "D120!");
      break;
  }

  if (rc != OHFD_OK) {
    Serial.print(F("Encode error: ")); Serial.println(rc);
    return false;
  }

  Serial.print(F("[TX] "));    Serial.print(tier_name(tier));
  Serial.print(F(" seq="));    Serial.print(g_seq);
  Serial.print(F(" schema=")); Serial.print(schema);
  Serial.print(F(" tone0="));  print_u64_hz(tone0_chz);
  Serial.print(F(" Hz (audio "));
  Serial.print((long)base_offset_hz);
  Serial.print(F(" Hz) ... "));

  if (!g_si5351_ok) {
    Serial.println(F("SKIPPED (Si5351 not detected)"));
    return false;
  }

  bool aborted = false;
  rf_key_on(tone0_chz + tone_offset_chz(tier, syms[0]));
  uint32_t next_us = micros();

  for (uint16_t i = 0; i < OHFD_SYMBOL_COUNT; ++i) {
    if (i > 0) {
      set_rf_freq(tone0_chz + tone_offset_chz(tier, syms[i]));
    }
    next_us += sym_us;
    while ((int32_t)(micros() - next_us) < 0) {
      if (check_abort_key()) {
        aborted = true;
        break;
      }
    }
    if (aborted) {
      break;
    }
  }

  rf_key_off();
  g_seq = (uint8_t)((g_seq + 1u) & 0x07u);

  Serial.println(aborted ? F("ABORTED") : F("DONE"));
  return !aborted;
}

static void transmit_cal_carrier(void) {
  uint64_t center_chz = (DIAL_FREQ_HZ + (uint64_t)SUBBAND_CENTER_OFFSET_HZ) * CENTIHZ_PER_HZ;
  Serial.print(F("[CAL] 10 s steady carrier at "));
  print_u64_hz(center_chz);
  Serial.println(F(" Hz (press 'x' to stop) ..."));

  if (!g_si5351_ok) {
    Serial.println(F("SKIPPED (Si5351 not detected)"));
    return;
  }

  rf_key_on(center_chz);
  uint32_t start_ms = millis();
  bool aborted = false;
  while ((uint32_t)(millis() - start_ms) < CAL_CARRIER_MS) {
    if (check_abort_key()) {
      aborted = true;
      break;
    }
  }
  rf_key_off();
  Serial.println(aborted ? F("ABORTED") : F("DONE"));
}

/* ==========================================================================
 * 5. ARDUINO ENTRY POINTS
 * ========================================================================== */

void setup() {
  Serial.begin(SERIAL_BAUD);
  while (!Serial && millis() < 1500UL) {
    /* Wait briefly for native-USB boards (RP2040 / Leonardo / ESP32-S3) */
  }

#if ENABLE_PTT_PIN
  pinMode(PTT_PIN, OUTPUT);
  digitalWrite(PTT_PIN, LOW);
#endif
  if (STATUS_LED_PIN >= 0) {
    pinMode(STATUS_LED_PIN, OUTPUT);
    digitalWrite(STATUS_LED_PIN, LOW);
  }

#if RANDOMIZE_SUBBAND_OFFSET
#if defined(A0)
  g_rng_state ^= ((uint32_t)analogRead(A0) << 16) ^ micros();
#else
  g_rng_state ^= micros();
#endif
  if (g_rng_state == 0) g_rng_state = 0x6D2B79F5UL;
#endif

  Serial.println(F("\n=== Etherkit JTEncode + Si5351 OHFD30/60/120 Beacon ==="));

  g_si5351_ok = si5351.init(XTAL_LOAD_CAP, XTAL_FREQ_HZ, XTAL_CORR_PPB);
  if (g_si5351_ok) {
    si5351.set_ms_source(TX_CLK, SI5351_PLLA);
    si5351.drive_strength(TX_CLK, TX_DRIVE);
    si5351.output_enable(TX_CLK, 0);
  } else {
    Serial.println(F("WARNING: Si5351 not found on I2C bus (check SDA/SCL/power)."));
  }

  print_status();
  print_help();

  g_next_tx_ms = millis() + 3000UL;
}

void loop() {
  bool manual_ran = false;

  while (Serial.available() > 0) {
    char cmd = (char)Serial.read();
    switch (cmd) {
      case '3':
        transmit_ohfd(OHFD_TIER_30);
        manual_ran = true;
        break;
      case '6':
        transmit_ohfd(OHFD_TIER_60);
        manual_ran = true;
        break;
      case '1':
        transmit_ohfd(OHFD_TIER_120);
        manual_ran = true;
        break;
      case 'c':
      case 'C':
        transmit_cal_carrier();
        manual_ran = true;
        break;
      case 'a':
      case 'A':
        g_auto_cycle = !g_auto_cycle;
        Serial.print(F("Auto-cycle: "));
        Serial.println(g_auto_cycle ? F("ON") : F("OFF"));
        g_next_tx_ms = millis() + CYCLE_DELAY_MS;
        break;
      case 's':
      case 'S':
        print_status();
        break;
      case 'h':
      case 'H':
      case '?':
        print_help();
        break;
      default:
        break;
    }
  }

  if (manual_ran) {
    g_next_tx_ms = millis() + CYCLE_DELAY_MS;
    return;
  }

  if (g_auto_cycle && (int32_t)(millis() - g_next_tx_ms) >= 0) {
    transmit_ohfd(g_tier_idx);
    g_tier_idx = (uint8_t)((g_tier_idx + 1u) % 3u);
    g_next_tx_ms = millis() + CYCLE_DELAY_MS;
  }
}
