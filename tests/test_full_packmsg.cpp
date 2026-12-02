// Regression test for the full packmsg encoder (JTENCODE_FULL_PACKMSG).
//
// Verifies the type detection (itype) and the dat byte layout for a
// representative set of messages.  Compiled only when
// JTENCODE_FULL_PACKMSG is defined — the port is not compiled otherwise.

#include <cstdio>
#include <cstdint>
#include "upstream_packmsg.h"

static int failures = 0;

static void check(const char *msg, int expected_itype)
{
  uint8_t dat[12] = {0};
  int itype = -99;
  UpstreamPackmsg::upstream_packmsg(msg, dat, itype);
  bool ok = (itype == expected_itype);
  printf("%-32s -> itype=%2d (expect %2d) %s\n", msg, itype, expected_itype, ok ? "OK" : "FAIL");
  if (!ok) failures++;
}

static void check_standard_dat(const char *msg, const uint8_t expected[12])
{
  uint8_t dat[12] = {0};
  int itype = -99;
  UpstreamPackmsg::upstream_packmsg(msg, dat, itype);
  bool ok = (itype == 1);
  for (int i = 0; i < 12; i++) if (dat[i] != expected[i]) ok = false;
  printf("%-32s dat %s (itype=%d)\n", msg, ok ? "MATCH" : "MISMATCH", itype);
  if (!ok) {
    printf("   dat:");
    for (int i = 0; i < 12; i++) printf(" %u", dat[i]);
    printf("\n");
    printf("   exp:");
    for (int i = 0; i < 12; i++) printf(" %u", expected[i]);
    printf("\n");
    failures++;
  }
}

int main()
{
  check("NT7S K1ABC CN84", 1);     // standard
  check("CQ 001 K1ABC CN84", 1);   // CQ with digit frequency
  check("CQ K1ABC CN84", 1);       // CQ without frequency
  check("CQ DX", 6);               // CQ DX -> free text
  check("HELLO WORLD", 6);         // free text
  check("NT7S K1ABC -05", 1);      // standard with report
  check("CQ K1ABC/1P CN84", 5);    // CQ with callsign suffix
  check("NT7S K1ABC/1P CN84", 6);  // plain callsign + suffix -> free text
  check("NT7S K1ABC -45", 1);      // extended report (-45)
  check("NT7S K1ABC/X CN84", 6);   // unparseable suffix -> free text
  check("ABCDE/FGHIJ CN84", 6); // >4-char prefix stays free text / no buffer overflow
  check("ABCDEF/GHIJK CN84", 6); // >4-char prefix and >3-char suffix -> free text
  check("NT7S K1ABC", 1);          // standard message without grid

  // dat-byte regression check: standard message must match the
  // upstream reference output (verified against the WSJT-X Fortran
  // reference driver — 28/28 messages pass, see README).
  static const uint8_t expected_dat[12] = {40, 16, 13, 55, 55, 55, 3, 2, 14, 6, 42, 50};
  check_standard_dat("NT7S K1ABC CN84", expected_dat);

  if (failures == 0) {
    printf("ALL OK\n");
    return 0;
  }
  printf("%d FAILURES\n", failures);
  return 1;
}
