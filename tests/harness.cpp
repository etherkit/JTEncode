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

  // Rounding: dbm=55 must round down to 53 (nearest valid power below)
  JTEncode enc2;
  enc2.power = -1;
  enc2.wspr_encode("NT7S", "CN85", 55, symbols);
  if (enc2.power != 53) {
    printf("power = %d for dbm=55 (expected 53)\n", (int)enc2.power);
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
        strstr(line, "callsign") || strstr(line, "power")) {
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
    {"wspr_callsign_strcpy_overflow", "wspr_encode strcpy into 13-byte call_ buffer",         test_wspr_callsign_strcpy_overflow},
    {"wspr_type3_missing_close_bracket", "WSPR Type 3 missing '>' - UB strncpy",               test_wspr_type3_missing_close_bracket},
    {"wspr_type2_long_prefix",       "WSPR Type 2 >3-char prefix overflows 4-byte prefix",    test_wspr_type2_long_prefix},
    {"wspr_type2_long_base_call",    "WSPR Type 2 >6-char base call overflows 7-byte base_call", test_wspr_type2_long_base_call},
    {"latlon_not_terminated",        "latlon_to_grid: unterminated + wrong grid",             test_latlon_not_terminated},
    {"wspr_invalid_power_uninitialized", "wspr_message_prep: uninit for dbm<-30 + wrong rounding", test_wspr_invalid_power_uninitialized},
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
