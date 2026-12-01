/*
 * JTEncode high-priority bug harness.
 *
 * Each check runs in a forked child process so an AddressSanitizer abort
 * in one check does not abort the others. Exit codes:
 *   0  = PASS (no bug found)
 *   1  = DETECTED (check failed or crashed)
 *
 * ASan/LSan catch the memory-corruption and leak checks; the remaining
 * checks assert deterministically: exact Maidenhead grid + null
 * terminator, power sentinel + round-down/exact-match values, and
 * callsign member termination.
 *
 * Child stderr is captured to a temp file so the parent can print a short
 * evidence excerpt instead of dumping full ASan reports to the terminal.
 */

#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <functional>
#include <sys/wait.h>
#include <fcntl.h>
#include <unistd.h>

#ifndef REPO_ROOT
#define REPO_ROOT "."
#endif

#define private public
#include "JTEncode.h"
#undef private
#ifdef JTENCODE_FULL_PACKMSG
#include "upstream_pack77.h"
#endif

// ---------------------------------------------------------------------------
// Test bodies. Return 0 = PASS, 1 = DETECTED.
// ASan-crash tests abort inside the library; the parent reports that as
// DETECTED and prints the first line of the ASan report as evidence.
// ---------------------------------------------------------------------------

static int test_jt9_oob()
{
  JTEncode enc;
  uint8_t symbols[JT9_SYMBOL_COUNT];
  enc.jt9_encode("NT7S", symbols);
  return 0;
}

static int test_fsq_encode_overflow()
{
  JTEncode enc;
  char call[21];
  memset(call, 'B', 20); call[20] = 0;
  char msg[131];
  memset(msg, 'A', 130); msg[130] = 0;
  // 2 symbols per char x (3 + 20 + 2 + 130) chars + 1 terminator + slack
  uint8_t symbols[320];
  enc.fsq_encode(call, msg, symbols);
  return 0;
}

static int test_jt4_strcpy_overflow()
{
  JTEncode enc;
  char msg[20];
  memset(msg, 'A', 19); msg[19] = 0;
  uint8_t symbols[JT4_SYMBOL_COUNT];
  enc.jt4_encode(msg, symbols);
  return 0;
}

static int test_jt4_frame_length()
{
  // 206-tone frame, all tones in {0..3}; catches uninitialized reads and
  // wrong symbol-count assumptions.
  JTEncode enc;
  uint8_t symbols[JT4_SYMBOL_COUNT];
  memset(symbols, 0xFF, sizeof(symbols));
  enc.jt4_encode("NT7S", symbols);
  for (int i = 0; i < JT4_SYMBOL_COUNT; i++) {
    if (symbols[i] > 3) return 1;
  }
  return 0;
}

// Bit-exact reference output for "NT7S" (Python reimplementation of the
// WSJT-X gen4/encode4 algorithm, same 72-bit packing as the library).
static int test_jt4_bit_exact()
{
  JTEncode enc;
  uint8_t symbols[JT4_SYMBOL_COUNT];
  enc.jt4_encode("NT7S", symbols);
  static const uint8_t expected[] = {
    2, 0, 0, 1, 1, 0, 0, 2, 3, 3, 0, 1, 3, 2, 2, 3,
    0, 3, 0, 2, 0, 2, 2, 2, 0, 1, 1, 0, 0, 2, 0, 2,
    0, 0, 0, 0, 2, 0, 0, 1, 2, 1, 1, 0, 1, 3, 2, 3,
    2, 1, 3, 1, 1, 1, 0, 3, 2, 2, 0, 1, 0, 0, 3, 0,
    0, 3, 3, 3, 1, 1, 0, 0, 2, 1, 0, 1, 2, 2, 2, 3,
    3, 1, 3, 2, 1, 1, 2, 2, 3, 2, 0, 2, 1, 1, 2, 1,
    0, 1, 2, 1, 0, 3, 2, 1, 3, 1, 3, 1, 2, 3, 0, 1,
    2, 3, 1, 2, 3, 0, 3, 2, 1, 3, 1, 0, 0, 3, 0, 1,
    3, 0, 1, 3, 3, 1, 2, 2, 0, 0, 3, 3, 2, 3, 1, 0,
    0, 0, 3, 3, 1, 2, 1, 3, 1, 0, 3, 3, 3, 0, 2, 3,
    2, 2, 2, 1, 3, 2, 1, 1, 0, 0, 1, 2, 2, 2, 3, 1,
    1, 1, 3, 3, 2, 0, 3, 1, 2, 0, 2, 2, 1, 1, 2, 0,
    2, 3, 2, 1, 1, 0, 3, 1, 3, 1, 2, 3, 0, 1,
  };
  for (int i = 0; i < JT4_SYMBOL_COUNT; i++) {
    if (symbols[i] != expected[i]) return 1;
  }
  return 0;
}

// Negative-report message must trigger the inverted sync (WSJT-X gen4).
// Bit-exact reference for "AAAAAAA -05".
static int test_jt4_inverted_sync()
{
  JTEncode enc;
  uint8_t symbols[JT4_SYMBOL_COUNT];
  enc.jt4_encode("AAAAAAA -05", symbols);
  static const uint8_t expected[] = {
    1, 1, 1, 2, 0, 3, 3, 1, 0, 0, 1, 0, 0, 3, 3, 0,
    1, 2, 3, 3, 3, 1, 1, 3, 1, 2, 2, 1, 3, 1, 3, 1,
    3, 3, 3, 1, 1, 3, 1, 0, 1, 0, 0, 3, 0, 2, 1, 0,
    3, 0, 2, 0, 0, 0, 1, 2, 1, 1, 1, 2, 3, 1, 2, 1,
    1, 2, 2, 2, 2, 2, 1, 3, 3, 0, 3, 0, 3, 3, 1, 0,
    2, 0, 0, 3, 2, 0, 1, 3, 2, 1, 1, 3, 0, 2, 1, 0,
    3, 2, 3, 2, 1, 0, 3, 2, 2, 2, 2, 2, 3, 0, 3, 0,
    3, 0, 2, 3, 0, 3, 0, 1, 0, 2, 2, 3, 3, 0, 1, 0,
    0, 3, 0, 2, 0, 2, 1, 3, 3, 1, 2, 2, 3, 0, 2, 1,
    3, 3, 0, 0, 0, 3, 2, 2, 2, 3, 0, 0, 0, 1, 3, 0,
    3, 1, 1, 0, 0, 3, 2, 2, 3, 3, 2, 3, 1, 1, 0, 0,
    2, 2, 0, 2, 1, 1, 0, 0, 1, 1, 1, 1, 0, 2, 3, 1,
    1, 0, 3, 2, 0, 3, 2, 2, 2, 2, 1, 0, 1, 0,
  };
  for (int i = 0; i < JT4_SYMBOL_COUNT; i++) {
    if (symbols[i] != expected[i]) return 1;
  }
  return 0;
}

static int test_rs_inst_null_guard()
{
  JTEncode enc;
  enc.free_rs_int(enc.rs_inst);  // free the real codec, then simulate init failure
  enc.rs_inst = NULL;
  uint8_t symbols[JT65_SYMBOL_COUNT];
  memset(symbols, 0xFF, sizeof(symbols));
  enc.jt65_encode("NT7S", symbols);
  // The RS guard must emit a deterministic zero table and the encode must
  // complete; a crash here is caught by the child exit status.
  if (symbols[0] != 0) {
    printf("symbols[0] = %u (expected 0)\n", (unsigned)symbols[0]);
    return 1;
  }
  if (symbols[1] != 2) {
    printf("symbols[1] = %u (expected 2)\n", (unsigned)symbols[1]);
    return 1;
  }
  return 0;
}

static int test_jt65_strcpy_overflow()
{
  JTEncode enc;
  char msg[20];
  memset(msg, 'A', 19); msg[19] = 0;
  uint8_t symbols[JT65_SYMBOL_COUNT];
  enc.jt65_encode(msg, symbols);
  return 0;
}

static int test_ft8_strcpy_overflow()
{
  JTEncode enc;
  char msg[20];
  memset(msg, 'A', 19); msg[19] = 0;
  uint8_t symbols[FT8_SYMBOL_COUNT];
  enc.ft8_encode(msg, symbols);
  return 0;
}

// FT4 frame structure: 105 symbols, all tones in {0..3}, ramp symbols at
// index 0 and 104 are tone 0, Costas sync arrays at 1-4 / 34-37 / 67-70 / 100-103.
static int test_ft4_frame_structure()
{
  JTEncode enc;
  uint8_t symbols[FT4_SYMBOL_COUNT];
  memset(symbols, 0xFF, sizeof(symbols));
  enc.ft4_encode("TNX 73 GL", symbols);
  for (int i = 0; i < FT4_SYMBOL_COUNT; i++) {
    if (symbols[i] > 3) return 1;
  }
  if (symbols[0] != 0 || symbols[FT4_SYMBOL_COUNT - 1] != 0) return 1;
  // Costas 4x4 arrays (0-based indices)
  const uint8_t s1[4] = {0, 1, 3, 2};
  const uint8_t s2[4] = {1, 0, 2, 3};
  const uint8_t s3[4] = {2, 3, 1, 0};
  const uint8_t s4[4] = {3, 2, 0, 1};
  if (symbols[1] != s1[0] || symbols[2] != s1[1] || symbols[3] != s1[2] || symbols[4] != s1[3]) return 1;
  if (symbols[34] != s2[0] || symbols[35] != s2[1] || symbols[36] != s2[2] || symbols[37] != s2[3]) return 1;
  if (symbols[67] != s3[0] || symbols[68] != s3[1] || symbols[69] != s3[2] || symbols[70] != s3[3]) return 1;
  if (symbols[100] != s4[0] || symbols[101] != s4[1] || symbols[102] != s4[2] || symbols[103] != s4[3]) return 1;
  return 0;
}

// FT4 bit-exact reference output for "TNX 73 GL". The 77-bit payload was
// checked against an independent pack77 implementation; the CRC-14 and
// LDPC parity are the correct (WSJT-X/ft8_lib) values. Vectors were
// regenerated after the CRC fix — see docs/FT8_FT4_CRC_BUG.md.
static int test_ft4_bit_exact()
{
  JTEncode enc;
  uint8_t symbols[FT4_SYMBOL_COUNT];
  enc.ft4_encode("TNX 73 GL", symbols);
  static const uint8_t expected[] = {
    0, 0, 1, 3, 2, 1, 0, 3, 3, 1, 1, 2, 3, 3, 0, 3, 2, 3, 3, 2, 3, 1, 2, 3,
    0, 2, 2, 0, 0, 3, 0, 0, 1, 2, 1, 0, 2, 3, 2, 3, 3, 3, 2, 2, 3, 0, 3, 3,
    0, 2, 1, 2, 0, 0, 1, 3, 1, 2, 1, 1, 0, 1, 0, 2, 2, 3, 0, 2, 3, 1, 0, 3,
    3, 0, 3, 0, 3, 1, 1, 1, 1, 2, 0, 2, 1, 1, 0, 2, 1, 0, 2, 3, 3, 2, 3, 2,
    0, 1, 3, 3, 3, 2, 0, 1, 0
  };
  for (int i = 0; i < FT4_SYMBOL_COUNT; i++) {
    if (symbols[i] != expected[i]) return 1;
  }
  return 0;
}

// FT8 bit-exact reference output for "TNX 73 GL" (see the FT4 note above;
// regenerated after the CRC fix — see docs/FT8_FT4_CRC_BUG.md).
static int test_ft8_bit_exact()
{
  JTEncode enc;
  uint8_t symbols[FT8_SYMBOL_COUNT];
  enc.ft8_encode("TNX 73 GL", symbols);
  static const uint8_t expected[] = {
    3, 1, 4, 0, 6, 5, 2, 0, 0, 0, 0, 0, 0, 0, 3, 0, 4, 6, 5, 5, 1, 7, 3, 7,
    4, 1, 3, 7, 5, 0, 0, 0, 1, 6, 7, 3, 3, 1, 4, 0, 6, 5, 2, 6, 3, 1, 0, 5,
    4, 4, 0, 3, 7, 5, 6, 4, 2, 3, 7, 6, 7, 2, 3, 4, 5, 5, 5, 0, 1, 2, 3, 5,
    3, 1, 4, 0, 6, 5, 2
  };
  for (int i = 0; i < FT8_SYMBOL_COUNT; i++) {
    if (symbols[i] != expected[i]) return 1;
  }
  return 0;
}


// ---------------------------------------------------------------------------
// FT Type 1/2 full-packmsg tests — only meaningful when JTENCODE_FULL_PACKMSG
// is defined (the compact path has no Type 1/2 support).
// ---------------------------------------------------------------------------
static int test_ft4_type12_bit_exact()
{
#ifndef JTENCODE_FULL_PACKMSG
  return 0; // skip: compact path has no Type 1/2 support
#else
  JTEncode enc;
  uint8_t symbols[FT4_SYMBOL_COUNT];
  enc.ft4_encode("WA9XYZ KA1ABC R FN42", symbols);
  static const uint8_t expected[] = {
    0, 0, 1, 3, 2, 3, 3, 2, 1, 1, 1, 1, 3, 2, 3, 1, 0, 1, 2, 0, 0, 0, 1, 2,
    3, 3, 2, 3, 0, 2, 3, 3, 1, 2, 1, 0, 2, 3, 2, 2, 2, 3, 3, 1, 2, 3, 3, 0,
    3, 0, 0, 3, 3, 0, 3, 2, 1, 3, 2, 1, 3, 3, 2, 3, 1, 0, 0, 2, 3, 1, 0, 1,
    0, 2, 3, 2, 3, 3, 0, 0, 1, 3, 1, 3, 0, 1, 3, 2, 1, 2, 1, 2, 3, 1, 0, 2,
    3, 3, 1, 0, 3, 2, 0, 1, 0
  };
  for (int i = 0; i < FT4_SYMBOL_COUNT; i++)
    if (symbols[i] != expected[i]) return 1;
  return 0;
#endif
}

static int test_ft8_type12_bit_exact()
{
#ifndef JTENCODE_FULL_PACKMSG
  return 0; // skip
#else
  JTEncode enc;
  uint8_t symbols[FT8_SYMBOL_COUNT];
  enc.ft8_encode("WA9XYZ KA1ABC R FN42", symbols);
  static const uint8_t expected[] = {
    3, 1, 4, 0, 6, 5, 2, 7, 1, 4, 0, 5, 1, 6, 6, 4, 1, 1, 3, 7, 0, 4, 3, 5,
    5, 1, 3, 6, 0, 2, 1, 5, 2, 0, 3, 1, 3, 1, 4, 0, 6, 5, 2, 6, 5, 6, 2, 5,
    2, 1, 2, 0, 4, 3, 2, 6, 3, 7, 6, 5, 6, 4, 2, 4, 6, 3, 4, 3, 6, 1, 6, 3,
    3, 1, 4, 0, 6, 5, 2
  };
  for (int i = 0; i < FT8_SYMBOL_COUNT; i++)
    if (symbols[i] != expected[i]) return 1;
  return 0;
#endif
}

// DE-prefixed messages must be treated as standard Type 1 (not telemetry).
// Regression test for the DE/telemetry dispatch bug in upstream_pack77: a
// DE-prefixed message was being interpreted as telemetry — the telemetry
// guard ran before split77 (which upper-cases the message in place, so the
// prefix check inside pack77_1 saw "DE " instead of the original case) and
// never rejected CQ/DE/QRZ-prefixed messages.
static int test_de_prefix_not_telemetry()
{
#ifndef JTENCODE_FULL_PACKMSG
  return 0;  // compact path not exercised here (same guard logic, not upstream_pack77)
#else
  char buf[37];
  memset(buf, 0, sizeof(buf));
  strncpy(buf, "DE K1ABC CN84", 36);
  uint8_t c[77];
  memset(c, 0, sizeof(c));
  UpstreamPack77::upstream_pack77(buf, c);
  // Standard Type 1: i3 = 1 written MSB-first into bits 74..76 (0,0,1)
  int i3 = (c[74] << 2) | (c[75] << 1) | c[76];
  if (i3 != 1) return 1;
  // And the message must NOT be rewritten to the telemetry form
  if (strstr(buf, "      DE") && !strstr(buf, "K1ABC")) return 1;

  // Sanity: a valid single-word 18-hex message still encodes as telemetry
  char buf2[37];
  memset(buf2, 0, sizeof(buf2));
  strncpy(buf2, "0123456789ABCDEF01", 36);
  uint8_t c2[77];
  memset(c2, 0, sizeof(c2));
  UpstreamPack77::upstream_pack77(buf2, c2);
  int n3 = c2[71] | (c2[72] << 1) | (c2[73] << 2);  // LSB-first bits 71-73
  if (n3 != 5) return 1;  // telemetry must keep n3=5 (bits 71..73)
  return 0;
#endif
}

static int test_ft4_free_text_invalid_char()
{
#ifndef JTENCODE_FULL_PACKMSG
  return 0;
#else
  char buf[37];
  memset(buf, 0, sizeof(buf));
  strncpy(buf, "A!", 36);
  uint8_t c[77];
  memset(c, 0, sizeof(c));
  UpstreamPack77::upstream_pack77(buf, c);
  // Independent Fortran packtext77 reference: invalid char maps to code 0
  // (blank), so "A!" packs as "A " plus 11 blanks.
  static const uint8_t expected[] = {
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 1, 1, 1, 0, 0, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0
  };
  for (int i = 0; i < 77; i++) if (c[i] != expected[i]) return 1;
  return 0;
#endif
}

static int test_ft4_type12_type2_bit_exact()
{
#ifndef JTENCODE_FULL_PACKMSG
  return 0; // skip
#else
  JTEncode enc;
  uint8_t symbols[FT4_SYMBOL_COUNT];
  enc.ft4_encode("PA3XYZ/P GM4ABC/P R JO22", symbols);
  static const uint8_t expected[] = {
    0, 0, 1, 3, 2, 2, 2, 2, 1, 2, 0, 0, 2, 1, 2, 3, 1, 3, 1, 2, 2, 1, 1, 3,
    0, 2, 3, 1, 3, 2, 1, 0, 0, 0, 1, 0, 2, 3, 3, 1, 0, 3, 0, 3, 2, 3, 2, 3,
    3, 2, 2, 3, 0, 3, 1, 0, 3, 2, 3, 1, 3, 3, 2, 2, 2, 2, 0, 2, 3, 1, 0, 3,
    1, 1, 0, 2, 0, 1, 0, 3, 1, 3, 0, 1, 1, 3, 2, 0, 3, 1, 1, 2, 3, 3, 1, 3,
    0, 3, 0, 2, 3, 2, 0, 1, 0
  };
  for (int i = 0; i < FT4_SYMBOL_COUNT; i++)
    if (symbols[i] != expected[i]) return 1;
  return 0;
#endif
}

// FT4 CQ-prefixed messages — regression tests for the pack77_1 Fortran
// space-padding fix (CQ special case in split77, CQ/DE/QRZ ok1 override,
// is_grid4 first-4-char check). Payloads verified against an
// independent pack77; CRC/parity regenerated after the CRC fix.
static int test_ft4_cq_prefix_bit_exact()
{
#ifndef JTENCODE_FULL_PACKMSG
  return 0;
#else
  JTEncode enc;
  uint8_t symbols[FT4_SYMBOL_COUNT];
  enc.ft4_encode("CQ NT7S AA00", symbols);
  static const uint8_t expected[] = {
    0, 0, 1, 3, 2, 1, 0, 3, 3, 1, 1, 2, 3, 3, 0, 3, 1, 3, 1, 0, 1, 2, 1, 2,
    1, 1, 3, 0, 2, 3, 2, 1, 3, 1, 1, 0, 2, 3, 1, 1, 1, 3, 2, 2, 3, 0, 3, 0,
    2, 0, 1, 3, 1, 2, 3, 2, 2, 0, 3, 0, 1, 0, 3, 0, 2, 3, 3, 2, 3, 1, 0, 1,
    1, 3, 2, 0, 2, 1, 0, 3, 0, 0, 1, 3, 3, 2, 1, 3, 1, 0, 3, 0, 3, 1, 0, 0,
    0, 3, 2, 0, 3, 2, 0, 1, 0
  };
  for (int i = 0; i < FT4_SYMBOL_COUNT; i++)
    if (symbols[i] != expected[i]) return 1;
  return 0;
#endif
}

static int test_ft4_cq_grid_bit_exact()
{
#ifndef JTENCODE_FULL_PACKMSG
  return 0;
#else
  JTEncode enc;
  uint8_t symbols[FT4_SYMBOL_COUNT];
  enc.ft4_encode("CQ 001 K1ABC CN84", symbols);
  static const uint8_t expected[] = {
    0, 0, 1, 3, 2, 1, 0, 3, 3, 1, 1, 2, 3, 3, 0, 3, 1, 2, 2, 1, 0, 2, 2, 2,
    1, 1, 3, 1, 1, 1, 3, 0, 2, 2, 1, 0, 2, 3, 1, 0, 1, 1, 3, 0, 0, 0, 3, 1,
    3, 1, 2, 1, 1, 1, 0, 3, 3, 3, 0, 3, 2, 0, 0, 3, 1, 2, 1, 2, 3, 1, 0, 1,
    3, 0, 1, 2, 2, 1, 1, 1, 1, 1, 3, 3, 3, 1, 1, 0, 2, 1, 0, 3, 0, 0, 2, 2,
    2, 1, 3, 2, 3, 2, 0, 1, 0
  };
  for (int i = 0; i < FT4_SYMBOL_COUNT; i++)
    if (symbols[i] != expected[i]) return 1;
  return 0;
#endif
}

static int test_ft4_cq_type1_bit_exact()
{
#ifndef JTENCODE_FULL_PACKMSG
  return 0;
#else
  JTEncode enc;
  uint8_t symbols[FT4_SYMBOL_COUNT];
  enc.ft4_encode("CQ 001 WA9XYZ KA1ABC R FN42", symbols);
  static const uint8_t expected[] = {
    0, 0, 1, 3, 2, 1, 3, 1, 3, 2, 0, 2, 3, 1, 2, 1, 3, 2, 1, 3, 1, 1, 2, 2,
    1, 3, 3, 3, 3, 0, 3, 0, 3, 3, 1, 0, 2, 3, 3, 2, 0, 3, 3, 3, 3, 0, 3, 2,
    3, 0, 0, 3, 2, 1, 2, 3, 0, 3, 0, 3, 0, 0, 3, 0, 3, 0, 2, 2, 3, 1, 0, 2,
    1, 1, 3, 3, 1, 2, 2, 3, 3, 1, 2, 2, 0, 2, 3, 3, 2, 3, 2, 2, 3, 1, 1, 1,
    3, 3, 0, 1, 3, 2, 0, 1, 0
  };
  for (int i = 0; i < FT4_SYMBOL_COUNT; i++)
    if (symbols[i] != expected[i]) return 1;
  return 0;
#endif
}

// FT4 RRR/RR73/73 report — regression tests for the is_rrr/is_rr73/is_73
// exact-length guards (previously over-matched "R+"/"RR73"/"73" prefixes).
static int test_ft4_rrr_bit_exact()
{
#ifndef JTENCODE_FULL_PACKMSG
  return 0;
#else
  JTEncode enc;
  uint8_t symbols[FT4_SYMBOL_COUNT];
  enc.ft4_encode("WA9XYZ KA1ABC RRR", symbols);
  static const uint8_t expected[] = {
    0, 0, 1, 3, 2, 3, 3, 2, 1, 1, 1, 1, 3, 2, 3, 1, 0, 1, 2, 0, 0, 0, 1, 2,
    3, 3, 2, 3, 0, 2, 3, 3, 1, 2, 1, 0, 2, 3, 0, 3, 3, 0, 1, 3, 3, 3, 3, 0,
    0, 3, 0, 3, 2, 3, 2, 1, 0, 0, 2, 1, 1, 2, 2, 3, 1, 3, 1, 2, 3, 1, 0, 0,
    2, 0, 2, 3, 1, 3, 1, 3, 0, 1, 0, 3, 0, 1, 0, 3, 3, 0, 3, 3, 3, 2, 0, 0,
    0, 2, 3, 0, 3, 2, 0, 1, 0
  };
  for (int i = 0; i < FT4_SYMBOL_COUNT; i++)
    if (symbols[i] != expected[i]) return 1;
  return 0;
#endif
}

static int test_ft4_rrr_overlength_bit_exact()
{
#ifndef JTENCODE_FULL_PACKMSG
  return 0;
#else
  // "RRRM" is not a valid RRR report — the Fortran reference drops the
  // report and falls back to free text. The pre-fix code treated it as
  // RRR (strncmp over-match) and produced a Type 1 frame.
  JTEncode enc;
  uint8_t symbols[FT4_SYMBOL_COUNT];
  enc.ft4_encode("WA9XYZ KA1ABC RRRM", symbols);
  static const uint8_t expected[] = {
    0, 0, 1, 3, 2, 0, 3, 1, 3, 2, 2, 0, 3, 1, 0, 3, 2, 0, 3, 2, 1, 0, 3, 2,
    2, 3, 1, 2, 1, 2, 0, 1, 0, 0, 1, 0, 2, 3, 0, 1, 1, 1, 1, 2, 0, 0, 3, 2,
    3, 2, 0, 0, 0, 3, 0, 2, 1, 3, 0, 2, 3, 0, 0, 2, 1, 3, 0, 2, 3, 1, 0, 2,
    2, 3, 3, 2, 2, 1, 1, 2, 0, 1, 2, 3, 3, 3, 0, 2, 3, 2, 1, 0, 1, 3, 0, 1,
    3, 2, 0, 1, 3, 2, 0, 1, 0
  };
  for (int i = 0; i < FT4_SYMBOL_COUNT; i++)
    if (symbols[i] != expected[i]) return 1;
  return 0;
#endif
}

static int test_ft4_rr73_bit_exact()
{
#ifndef JTENCODE_FULL_PACKMSG
  return 0;
#else
  JTEncode enc;
  uint8_t symbols[FT4_SYMBOL_COUNT];
  enc.ft4_encode("WA9XYZ KA1ABC RR73", symbols);
  static const uint8_t expected[] = {
    0, 0, 1, 3, 2, 3, 3, 2, 1, 1, 1, 1, 3, 2, 3, 1, 0, 1, 2, 0, 0, 0, 1, 2,
    3, 3, 2, 3, 0, 2, 3, 3, 1, 2, 1, 0, 2, 3, 0, 3, 3, 0, 3, 0, 2, 1, 3, 0,
    2, 3, 3, 0, 1, 3, 1, 0, 0, 3, 3, 3, 2, 2, 2, 1, 1, 1, 2, 2, 3, 1, 0, 3,
    1, 1, 2, 3, 0, 1, 0, 0, 2, 3, 2, 2, 1, 3, 1, 2, 2, 3, 2, 0, 2, 2, 0, 2,
    1, 1, 2, 3, 3, 2, 0, 1, 0
  };
  for (int i = 0; i < FT4_SYMBOL_COUNT; i++)
    if (symbols[i] != expected[i]) return 1;
  return 0;
#endif
}

static int test_ft4_73_bit_exact()
{
#ifndef JTENCODE_FULL_PACKMSG
  return 0;
#else
  JTEncode enc;
  uint8_t symbols[FT4_SYMBOL_COUNT];
  enc.ft4_encode("WA9XYZ KA1ABC 73", symbols);
  static const uint8_t expected[] = {
    0, 0, 1, 3, 2, 3, 3, 2, 1, 1, 1, 1, 3, 2, 3, 1, 0, 1, 2, 0, 0, 0, 1, 2,
    3, 3, 2, 3, 0, 2, 3, 3, 1, 2, 1, 0, 2, 3, 0, 3, 3, 0, 1, 3, 2, 0, 3, 1,
    2, 0, 0, 3, 2, 2, 1, 1, 0, 2, 2, 1, 0, 1, 2, 2, 1, 3, 0, 2, 3, 1, 0, 1,
    0, 1, 0, 0, 3, 0, 2, 3, 1, 0, 1, 2, 0, 2, 0, 0, 1, 3, 1, 0, 1, 0, 0, 2,
    3, 0, 0, 3, 3, 2, 0, 1, 0
  };
  for (int i = 0; i < FT4_SYMBOL_COUNT; i++)
    if (symbols[i] != expected[i]) return 1;
  return 0;
#endif
}

// ---------------------------------------------------------------------------
// Independent CRC-14 check for FT8/FT4. This deliberately does NOT reuse the
// library's crc14.c: it is a straight port of ft8_lib's ftx_compute_crc()
// (poly 0x2757, init 0, over 77 payload bits + 5 zero bits = 82 bits), which
// is what WSJT-X's decoder checks. The bits are recovered from the generated
// TONES (inverse Gray map, FT4 de-whitening is not needed because the CRC is
// computed over the whitened payload), so this catches any CRC mistake that
// self-generated "expected" vectors would silently bake in.
// See docs/FT8_FT4_CRC_BUG.md.
// ---------------------------------------------------------------------------
static uint16_t ref_ft_crc14(const uint8_t *bits77)
{
  uint16_t r = 0;
  for (int i = 0; i < 82; i++) {
    uint8_t b = (i < 77) ? bits77[i] : 0;
    r ^= (uint16_t)b << 13;
    r = (r & 0x2000) ? (uint16_t)((r << 1) ^ 0x2757) : (uint16_t)(r << 1);
    r &= 0x3fff;
  }
  return r;
}

static int ft_crc_ok(const uint8_t *bits)
{
  uint16_t got = 0;
  for (int i = 77; i < 91; i++) got = (uint16_t)((got << 1) | bits[i]);
  return ref_ft_crc14(bits) == got;
}

static int test_ft_crc_independent()
{
  static const char *msgs[] = {
    "TNX 73 GL", "HELLO WORLD", "123456789ABCDEF012", "CQ NT7S AA00",
#ifdef JTENCODE_FULL_PACKMSG
    "WA9XYZ KA1ABC R FN42", "PA3XYZ/P GM4ABC/P R JO22", "K1ABC W9XYZ -10",
    "WA9XYZ KA1ABC RR73",
#endif
  };
  static const uint8_t inv8[8] = {0, 1, 3, 2, 6, 4, 5, 7};  // inverse of {0,1,3,2,5,6,4,7}
  static const uint8_t inv4[4] = {0, 1, 3, 2};              // inverse of {0,1,3,2}
  JTEncode enc;
  int bad = 0;
  for (unsigned k = 0; k < sizeof(msgs) / sizeof(msgs[0]); k++) {
    uint8_t sym[FT4_SYMBOL_COUNT];
    uint8_t bits[174];
    int n = 0;

    enc.ft8_encode(msgs[k], sym);
    for (int i = 0; i < FT8_SYMBOL_COUNT; i++) {
      if ((i >= 7 && i < 36) || (i >= 43 && i < 72)) {
        uint8_t v = inv8[sym[i] & 7];
        bits[n++] = (v >> 2) & 1; bits[n++] = (v >> 1) & 1; bits[n++] = v & 1;
      }
    }
    if (n != 174 || !ft_crc_ok(bits)) { printf("FT8 CRC wrong: %s\n", msgs[k]); bad = 1; }

    n = 0;
    enc.ft4_encode(msgs[k], sym);
    for (int i = 0; i < FT4_SYMBOL_COUNT; i++) {
      if ((i >= 5 && i < 34) || (i >= 38 && i < 67) || (i >= 71 && i < 100)) {
        uint8_t v = inv4[sym[i] & 3];
        bits[n++] = (v >> 1) & 1; bits[n++] = v & 1;
      }
    }
    if (n != 174 || !ft_crc_ok(bits)) { printf("FT4 CRC wrong: %s\n", msgs[k]); bad = 1; }
  }
  return bad;
}

static int test_wspr_callsign_strcpy_overflow()
{
  JTEncode enc;
  char call[20];
  memset(call, 'B', 19); call[19] = 0;
  uint8_t symbols[WSPR_SYMBOL_COUNT];
  enc.wspr_encode(call, "CN85", 30, symbols);
  return 0;
}

static int test_wspr_type3_missing_close_bracket()
{
  JTEncode enc;
  uint8_t symbols[WSPR_SYMBOL_COUNT];
  enc.wspr_encode("<NT7S", "CN85NM", 30, symbols);
  return 0;
}

static int test_wspr_type2_long_prefix()
{
  JTEncode enc;
  uint8_t symbols[WSPR_SYMBOL_COUNT];
  enc.wspr_encode("ABCDE/NT7S", "CN85", 30, symbols);
  return 0;
}

static int test_wspr_type2_long_base_call()
{
  JTEncode enc;
  uint8_t symbols[WSPR_SYMBOL_COUNT];
  enc.wspr_encode("ABCDEFGH/P", "CN85", 30, symbols);
  return 0;
}

static int test_latlon_not_terminated()
{
  JTEncode enc;
  char grid[7];
  memset(grid, 0xBB, 7);
  enc.latlon_to_grid(44.3, -123.1, grid);
  if (grid[6] != 0) {
    printf("grid[6] = 0x%02x (expected 0)\n", (unsigned char)grid[6]);
    return 1;
  }
  // Exact 6-character grid per the authoritative Maidenhead formula:
  // lat=44.3, lon=-123.1 -> adj_lon=56.9, adj_lat=134.3
  //   field='C','N'  square='8','4'  subsquare='k','h'
  if (strcmp(grid, "CN84kh") != 0) {
    printf("grid = '%s' (expected 'CN84kh')\n", grid);
    return 1;
  }
  return 0;
}

static int test_wspr_invalid_power_uninitialized()
{
  uint8_t symbols[WSPR_SYMBOL_COUNT];

  // Bug: dbm < -30 leaves power uninitialized (never overwritten from sentinel)
  JTEncode enc;
  enc.power = -1;  // sentinel - must be overwritten
  enc.wspr_encode("NT7S", "CN85", -100, symbols);
  if (enc.power == -1) {
    printf("power still at sentinel -1 for dbm=-100\n");
    return 1;
  }
  if (enc.power != 0) {
    printf("power = %d for dbm=-100 (expected 0 from WSJT-X clamping)\n", (int)enc.power);
    return 1;
  }

  // WSJT-X normalizes invalid powers with `nu`, not simple round-down.
  // dbm=55 mod10=5 -> nu[5]=2 -> 57.
  JTEncode enc2;
  enc2.power = -1;
  enc2.wspr_encode("NT7S", "CN85", 55, symbols);
  if (enc2.power != 57) {
    printf("power = %d for dbm=55 (expected 57)\n", (int)enc2.power);
    return 1;
  }

  // Exact match: dbm=60 must stay 60
  JTEncode enc3;
  enc3.power = -1;
  enc3.wspr_encode("NT7S", "CN85", 60, symbols);
  if (enc3.power != 60) {
    printf("power = %d for dbm=60 (expected 60)\n", (int)enc3.power);
    return 1;
  }

  // Other `nu` normalization cases that diverged from round-down table.
  static const struct { int dbm; int expected; } nu_cases[] = {
    {39, 40},
    {49, 50},
    {61, 60},
    {-1, 0},
    {-28, 0},
  };
  for (size_t i = 0; i < sizeof(nu_cases) / sizeof(nu_cases[0]); i++) {
    JTEncode e;
    e.power = -1;
    e.wspr_encode("NT7S", "CN85", (int8_t)nu_cases[i].dbm, symbols);
    if (e.power != nu_cases[i].expected) {
      printf("power = %d for dbm=%d (expected %d)\n",
             (int)e.power, nu_cases[i].dbm, nu_cases[i].expected);
      return 1;
    }
  }

  return 0;
}

static int test_wspr_callsign_not_terminated()
{
  JTEncode enc;
  uint8_t symbols[WSPR_SYMBOL_COUNT];
  enc.wspr_encode("NT7S", "CN85", 30, symbols);
  bool has_null = false;
  for (int i = 0; i < (int)sizeof(enc.callsign); i++)
    if (enc.callsign[i] == 0) has_null = true;
  if (!has_null) {
    printf("callsign has no null terminator\n");
    return 1;
  }
  return 0;
}

static int test_rs_inst_leak()
{
  JTEncode enc;
  (void)enc;
  return 0;  // LSan detects the leak at exit
}

static int test_fsq_dir_over_long_message()
{
  JTEncode enc;
  char call[21];
  memset(call, 'B', 20); call[20] = 0;
  char msg[151];
  memset(msg, 'A', 150); msg[150] = 0;
  uint8_t symbols[600];
  enc.fsq_dir_encode(call, call, '>', msg, symbols);
  return 0;
}

static int test_wspr_one_char_prefix()
{
  // Golden symbols for F/PE0FKO (1-char prefix) captured from the fixed code.
  // Reference-verified: m = 37*(37*36+36) + nc('F') = 50631 (not the buggy 49875).
  static const uint8_t golden[WSPR_SYMBOL_COUNT] = {
    3,1,2,2,2,2,2,0,3,0,2,2,3,3,3,0,0,2,1,0,0,1,0,3,1,3,1,2,0,2,2,0,2,0,1,0,0,3,0,3,2,0,0,0,2,0,1,0,1,1,2,0,1,1,2,3,0,2,2,3,1,2,1,0,0,0,0,1,1,0,3,0,3,2,3,2,1,0,2,1,0,0,1,0,3,1,2,0,2,1,3,0,3,0,1,0,0,0,1,0,0,0,0,2,1,0,2,1,2,2,3,1,1,0,3,3,2,2,3,3,2,3,2,2,0,1,3,1,2,0,2,2,2,3,2,3,2,0,3,1,0,2,0,0,2,2,2,1,1,0,3,0,1,3,0,2,0,3,3,0,2,0
  };
  JTEncode enc;
  uint8_t symbols[WSPR_SYMBOL_COUNT];
  enc.wspr_encode("F/PE0FKO", "CN85", 30, symbols);
  for (int i = 0; i < WSPR_SYMBOL_COUNT; i++) {
    if (symbols[i] != golden[i]) {
      printf("symbols[%d] = %d (expected %d)\n", i, (int)symbols[i], (int)golden[i]);
      return 1;
    }
  }
  return 0;
}

static int test_wspr_callsign_13_char()
{
  // 12-char callsign must fit the 13-byte member without truncation.
  JTEncode enc;
  uint8_t symbols[WSPR_SYMBOL_COUNT];
  enc.wspr_encode("ABCDEFGHIJKL", "CN85", 30, symbols);
  if (strcmp(enc.callsign, "ABCDEFGHIJKL") != 0) {
    printf("callsign = '%s' (expected 'ABCDEFGHIJKL')\n", enc.callsign);
    return 1;
  }
  return 0;
}

// ---------------------------------------------------------------------------
// Runner
// ---------------------------------------------------------------------------

struct Test {
  const char *name;
  const char *desc;
  std::function<int()> fn;
};

static int run_in_child(const Test &t, const char *err_file)
{
  fflush(stdout);
  fflush(stderr);
  pid_t pid = fork();
  if (pid == 0) {
    int fd = open(err_file, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd >= 0) {
      dup2(fd, 1);
      dup2(fd, 2);
      if (fd != 1 && fd != 2) close(fd);
    }
    int rc = t.fn();
    exit(rc);  // runs atexit handlers (incl. LSan)
  }
  int status = 0;
  waitpid(pid, &status, 0);
  if (WIFEXITED(status)) return WEXITSTATUS(status);
  return 1;  // crashed
}

// Print the first informative line from the child's captured stderr.
static void print_evidence(const char *err_file)
{
  FILE *f = fopen(err_file, "r");
  if (!f) return;
  char line[256];
  while (fgets(line, sizeof(line), f)) {
    // Skip empty lines and pure-'=' divider lines
    size_t n = strlen(line);
    if (n == 0 || line[0] == '\n') continue;
    bool pure_equals = true;
    for (size_t i = 0; i < n; i++)
      if (line[i] != '=' && line[i] != '\n' && line[i] != '\r') pure_equals = false;
    if (pure_equals) continue;
    // Keep the first informative line
    if (strstr(line, "ERROR:") || strstr(line, "LeakSanitizer:") ||
        strstr(line, "leaked") || strstr(line, "sentinel") ||
        strstr(line, "terminator") || strstr(line, "grid[6]") ||
        strstr(line, "grid =") || strstr(line, "expected 'CN84kh'") ||
        strstr(line, "callsign") || strstr(line, "power") ||
        strstr(line, "CRC wrong")) {
      if (n && line[n - 1] == '\n') line[n - 1] = 0;
      printf("       | %s\n", line);
      break;
    }
  }
  fclose(f);
}

int main()
{
  const Test tests[] = {
    {"jt9_oob",                      "jt9_packbits reads d[206] out of bounds",               test_jt9_oob},
    {"fsq_encode_overflow",          "fsq_encode sprintf overflows 155-byte buffer",          test_fsq_encode_overflow},
    {"jt65_strcpy_overflow",         "jt65_encode strcpy into 14-byte message buffer",        test_jt65_strcpy_overflow},
    {"jt4_strcpy_overflow",         "jt4_encode strcpy into 14-byte message buffer",         test_jt4_strcpy_overflow},
    {"jt4_frame_length",             "jt4_encode writes 206 tones, all in {0..3}",             test_jt4_frame_length},
    {"jt4_bit_exact",                "jt4_encode bit-exact vs WSJT-X reference (NT7S)",        test_jt4_bit_exact},
    {"jt4_inverted_sync",            "jt4_encode inverted sync for negative report",          test_jt4_inverted_sync},
    {"rs_inst_null_guard",          "rs_encode derefs NULL codec when init fails",             test_rs_inst_null_guard},
    {"ft8_strcpy_overflow",          "ft8_encode strcpy into 19-byte message buffer",         test_ft8_strcpy_overflow},
    {"ft8_bit_exact",                 "ft8_encode bit-exact vs WSJT-X reference (TNX 73 GL)",  test_ft8_bit_exact},
    {"ft8_type12_bit_exact",           "ft8_encode Type 1/2 bit-exact vs WSJT-X reference (WA9XYZ KA1ABC R FN42)", test_ft8_type12_bit_exact},
    {"ft4_type12_bit_exact",           "ft4_encode Type 1/2 bit-exact vs WSJT-X reference (WA9XYZ KA1ABC R FN42)", test_ft4_type12_bit_exact},
    {"ft4_de_prefix_not_telemetry",    "upstream_pack77: DE-prefixed message stays Type 1 (not telemetry)", test_de_prefix_not_telemetry},
    {"ft4_free_text_invalid_char",       "upstream_pack77: invalid free-text character maps to code 0 (Fortran packtext77 behavior)", test_ft4_free_text_invalid_char},
    {"ft4_type12_type2_bit_exact",     "ft4_encode Type 2 bit-exact vs WSJT-X reference (PA3XYZ/P GM4ABC/P R JO22)", test_ft4_type12_type2_bit_exact},
    {"ft4_cq_prefix_bit_exact",        "ft4_encode CQ-prefixed Type 1 bit-exact (CQ NT7S AA00)", test_ft4_cq_prefix_bit_exact},
    {"ft4_cq_grid_bit_exact",          "ft4_encode CQ + grid bit-exact (CQ 001 K1ABC CN84)", test_ft4_cq_grid_bit_exact},
    {"ft4_cq_type1_bit_exact",         "ft4_encode free-text message (CQ 001 … fails chkcall on the grid word → Type 0)", test_ft4_cq_type1_bit_exact},
    {"ft4_rrr_bit_exact",              "ft4_encode RRR report bit-exact (WA9XYZ KA1ABC RRR)", test_ft4_rrr_bit_exact},
    {"ft4_rrr_overlength_bit_exact",   "ft4_encode over-length RRRM falls back to free text", test_ft4_rrr_overlength_bit_exact},
    {"ft4_rr73_bit_exact",             "ft4_encode RR73 report bit-exact (WA9XYZ KA1ABC RR73)", test_ft4_rr73_bit_exact},
    {"ft4_73_bit_exact",               "ft4_encode 73 report bit-exact (WA9XYZ KA1ABC 73)", test_ft4_73_bit_exact},
    {"ft4_frame_structure",           "ft4_encode: 105 symbols, tones<=3, ramps+Costas placement", test_ft4_frame_structure},
    {"ft4_bit_exact",                 "ft4_encode bit-exact vs WSJT-X reference (TNX 73 GL)",  test_ft4_bit_exact},
    {"ft_crc_independent",            "FT8/FT4 CRC-14 matches independent ft8_lib CRC",        test_ft_crc_independent},
    {"wspr_callsign_strcpy_overflow", "wspr_encode strcpy into 13-byte call_ buffer",         test_wspr_callsign_strcpy_overflow},
    {"wspr_type3_missing_close_bracket", "WSPR Type 3 missing '>' - UB strncpy",               test_wspr_type3_missing_close_bracket},
    {"wspr_type2_long_prefix",       "WSPR Type 2 >3-char prefix overflows 4-byte prefix",    test_wspr_type2_long_prefix},
    {"wspr_type2_long_base_call",    "WSPR Type 2 >6-char base call overflows 7-byte base_call", test_wspr_type2_long_base_call},
    {"latlon_not_terminated",        "latlon_to_grid: unterminated + wrong grid",             test_latlon_not_terminated},
    {"wspr_invalid_power_uninitialized", "wspr_message_prep: power clamped and normalized by WSJT-X `nu` table", test_wspr_invalid_power_uninitialized},
    {"wspr_callsign_not_terminated", "wspr_encode leaves callsign member unterminated",       test_wspr_callsign_not_terminated},
    {"rs_inst_leak",                 "constructor allocates rs_inst; no destructor frees it", test_rs_inst_leak},
    {"wspr_one_char_prefix",  "WSPR 1-char prefix right-aligned into 3-char field",  test_wspr_one_char_prefix},
    {"wspr_callsign_13_char", "WSPR 12-char callsign truncated to 11-char member",  test_wspr_callsign_13_char},
    {"fsq_dir_over_long_message",    "fsq_dir_encode sprintf overflow (bonus, beyond max)",   test_fsq_dir_over_long_message},
  };

  const int total = sizeof(tests) / sizeof(tests[0]);
  int detected = 0;

  printf("=== JTEncode high-priority bug harness ===\n\n");

  for (int i = 0; i < total; i++) {
    char err_file[256];
    snprintf(err_file, sizeof(err_file), "%s/tests/build/evidence-%d.log", REPO_ROOT, i);

    printf("[%2d/%2d] %-36s %s ... ", i + 1, total, tests[i].name, tests[i].desc);
    int rc = run_in_child(tests[i], err_file);
    if (rc == 0) {
      printf("PASS\n");
    } else {
      printf("DETECTED\n");
      detected++;
      print_evidence(err_file);
    }
  }

  printf("\n=== %d/%d checks detected a bug ===\n", detected, total);
  return detected ? 1 : 0;
}
