// upstream_pack77.cpp
// Faithful C++ port of WSJT-X lib/packjt77.f90 (pack77 pipeline).
// Returns a 77-bit codeword (c[0..76], 0/1) — the payload that ft8_encode /
// ft4_encode CRC-14 + LDPC-encode.
//
// Supported message types (same scope as the JT-mode upstream_packmsg port):
//   Type 1/2  standard callsign + optional grid4/report (pack77_1)
//   Type 0.5  telemetry (hex-digit message, max 18 chars)
//   Type 0.0  free text (packtext77)
// Nonstandard callsigns fall back to free text (no hash table).
//
// Compile cost: ~8 KB flash (no big tables).
// Devices with tight flash (e.g. Arduino Uno) should leave
// JTENCODE_FULL_PACKMSG undefined to use the built-in compact encoder.

#ifdef JTENCODE_FULL_PACKMSG

#include "upstream_pack77.h"
#include <string.h>
#include <ctype.h>
#include <cstdio>

#if defined(__AVR__)
#include <avr/pgmspace.h>
#define UP7_PROGMEM PROGMEM
#else
#define UP7_PROGMEM
#endif

namespace UpstreamPack77 {

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------
static char to_upper(char c) {
  if (c >= 'a' && c <= 'z') return (char)(c - 32);
  return c;
}

static int len_trim(const char *s, int max = 37) {
  int n = 0;
  while (n < max && s[n]) n++;
  while (n > 0 && (s[n-1] == ' ' || s[n-1] == 0)) n--;
  return n;
}

static bool is_grid4(const char *grid4) {
  // Fortran: is_grid4(w(nwords)(1:4)) — the first 4 chars must be exactly
  // 4 chars (no trailing spaces) and valid grid4. The library word is
  // NUL-terminated, so check the first 4 chars directly.
  if (grid4[0] < 'A' || grid4[0] > 'R') return false;
  if (grid4[1] < 'A' || grid4[1] > 'R') return false;
  if (grid4[2] < '0' || grid4[2] > '9') return false;
  if (grid4[3] < '0' || grid4[3] > '9') return false;
  return true;
}

// 1-based index of needle in haystack (0 if not found) — Fortran index().
// The Fortran code does index(w//' ', needle) — the word is space-padded to
// 13 chars and a trailing space is appended before the search. Mirror that
// exactly: build a 14-char space-padded haystack with a trailing space.
static int index_1based(const char *haystack, const char *needle) {
  char h[15];
  memset(h, ' ', sizeof(h));
  int len = len_trim(haystack, 13);
  if (len > 13) len = 13;
  memcpy(h, haystack, len);
  h[len] = ' ';          // appended space, like w//' '
  h[14] = 0;
  const char *p = strstr(h, needle);
  if (p == NULL) return 0;
  return (int)(p - h) + 1;
}

// chkcall — validate a putative callsign
// Faithful port of chkcall.f90. Returns true if valid, writes base call to bc.
static bool chkcall_impl(const char *w, char *bc) {
  char c[13];
  memset(c, ' ', sizeof(c));
  strncpy(c, w, 12);
  c[12] = 0;

  bool cok = true;
  int n1 = len_trim(c);
  if (n1 > 11) cok = false;
  if (strchr(c, '.')) cok = false;
  if (strchr(c, '+')) cok = false;
  if (strchr(c, '-')) cok = false;
  if (strchr(c, '?')) cok = false;
  if (n1 > 6 && !strchr(c, '/')) cok = false;

  char *slash = strchr(c, '/');
  int i0 = slash ? (int)(slash - c) : 0;   // 0-based position of '/'
  int base_left = 0, base_right = 0;
  if (slash) {
    base_left = i0;                        // chars before '/'
    base_right = n1 - i0 - 1;              // chars after '/'
    if (base_left > 6 || base_right > 6) cok = false;
  }

  // Base call extraction
  memset(bc, ' ', 6);
  bc[6] = 0;
  if (i0 >= 1 && i0 <= n1 - 2 && cok) {
    // Fortran: i0.ge.2 (1-based) and i0.le.n1-1 (1-based)
    //          = my i0 >= 1 and my i0 <= n1-2
    if (base_left <= base_right) {
      // Base call is the suffix after '/'
      int len = base_right;
      if (len > 6) len = 6;
      memcpy(bc, c + i0 + 1, len);
    } else {
      // Base call is the prefix before '/'
      int len = base_left;
      if (len > 6) len = 6;
      memcpy(bc, c, len);
    }
  } else {
    int len = n1;
    if (len > 6) len = 6;
    memcpy(bc, c, len);
  }

  if (!cok) return false;

  int nbc = len_trim(bc);
  if (nbc > 6) return false;

  // One of first two characters (c1 or c2) must be a letter
  bool is_letter = (bc[0] >= 'A' && bc[0] <= 'Z');
  bool is_letter2 = (bc[1] >= 'A' && bc[1] <= 'Z');
  if (!is_letter && !is_letter2) return false;

  // Real calls don't start with Q, but we allow QU1RK
  if (bc[0] == 'Q' && strncmp(bc, "QU1RK", 5) != 0) return false;

  // Must have a digit in 2nd or 3rd position
  int i1 = 0;
  if (bc[1] >= '0' && bc[1] <= '9') i1 = 2;
  if (bc[2] >= '0' && bc[2] <= '9') i1 = 3;
  if (i1 == 0) return false;

  // Callsign must have a suffix of 1-3 letters
  if (i1 == nbc) return false;
  int n = 0;
  for (int i = i1; i < nbc; i++) {
    if (bc[i] < 'A' || bc[i] > 'Z') return false;
    n++;
  }
  if (n < 1 || n > 3) return false;

  return true;
}

// ---------------------------------------------------------------------------
// split77 — parse the message into words
// Faithful port of packjt77.f90::split77
// ---------------------------------------------------------------------------
static void split77(const char *msg_in, int &nwords, int nw[19], char w[19][13]) {
  char msg[37];
  memset(msg, 0, sizeof(msg));
  strncpy(msg, msg_in, 36);

  int j = 0, k = 0, n = 0;
  char c0 = ' ';
  memset(w, ' ', sizeof(char[19][13]));

  int iz = len_trim(msg);
  for (int i = 0; i < iz; i++) {
    char c = msg[i];
    if (c == 0) c = ' ';
    if (c == ' ' && c0 == ' ') continue;
    if (c != ' ' && c0 == ' ') { k++; n = 0; }
    j++;
    n++;
    c = to_upper(c);
    msg[j-1] = c;
    if (n <= 13) w[k-1][n-1] = c;
    c0 = c;
  }
  iz = j;
  nwords = k;

  // Pad msg(iz+1:) with blanks (unused for the encode path)
  for (int i = iz; i < 37; i++) msg[i] = ' ';

  for (int i = 0; i < nwords; i++) nw[i] = len_trim(w[i], 13);
  if (nwords <= 0) return;
  // NUL-terminate each word so strstr/len_trim stay within the 13-byte buffer
  for (int i = 0; i < nwords; i++) {
    int n = nw[i];
    if (n >= 13) n = 12;
    w[i][n] = 0;
  }

  // CQ special case: "CQ <freq/call> <callsign> ..." -> "CQ_<freq/call> ..."
  if (nwords >= 3) {
    char bcall_1[7];
    bool ok1 = chkcall_impl(w[2], bcall_1);  // w(3) in Fortran 1-based indexing
    // Fortran: w(1)(1:3).eq.'CQ ' — the word is "CQ" (2 chars) and the
    // first 3 chars are "CQ " (padding). The library word is
    // NUL-terminated, so check the first 2 chars and the trimmed length.
    if (ok1 && nw[0] == 2 && w[0][0] == 'C' && w[0][1] == 'Q') {
      // w(1) = "CQ_" + w(2)(1:10)
      char cq[13];
      memset(cq, ' ', sizeof(cq));
      cq[0] = 'C'; cq[1] = 'Q'; cq[2] = '_';
      int m = len_trim(w[1], 13);
      if (m > 10) m = 10;
      for (int i = 0; i < m; i++) cq[3 + i] = w[1][i];
      cq[3 + m] = 0;
      memcpy(w[0], cq, 13);
      for (int i = 1; i < nwords - 1; i++) {
        memcpy(w[i], w[i + 1], 13);
      }
      nwords = nwords - 1;
      nw[0] = len_trim(w[0], 13);
      for (int i = 1; i < nwords; i++) nw[i] = len_trim(w[i], 13);
      for (int i = 0; i < nwords; i++) {
        int n = nw[i];
        if (n >= 13) n = 12;
        w[i][n] = 0;
      }
    }
  }
}

// ---------------------------------------------------------------------------
// pack28 — callsign packing (no hash support)
// Faithful port of packjt77.f90::pack28 (special tokens + standard callsigns)
// Returns -1 for nonstandard callsigns (caller falls back to free text).
// ---------------------------------------------------------------------------
static int pack28(const char *c13_in) {
  const uint32_t NTOKENS = 2063592u;
  const uint32_t MAX22 = 4194304u;

  char c13[13];
  memset(c13, ' ', sizeof(c13));
  strncpy(c13, c13_in, 12);
  c13[12] = 0;

  // Check for special tokens first
  if (strncmp(c13, "DE ", 3) == 0) return 0;
  if (strncmp(c13, "QRZ ", 4) == 0) return 1;
  if (strncmp(c13, "CQ ", 3) == 0) return 2;

  if (strncmp(c13, "CQ_", 3) == 0) {
    int n = len_trim(c13);
    if (n >= 4 && n <= 7) {
      int nlet = 0, nnum = 0;
      for (int i = 3; i < n; i++) {
        if (c13[i] >= 'A' && c13[i] <= 'Z') nlet++;
        if (c13[i] >= '0' && c13[i] <= '9') nnum++;
      }
      if (nnum == 3 && nlet == 0) {
        int nqsy = (c13[3] - '0') * 100 + (c13[4] - '0') * 10 + (c13[5] - '0');
        return 3 + nqsy;
      }
      if (nlet >= 1 && nlet <= 4 && nnum == 0) {
        int m = 0;
        char c4[5];
        memset(c4, ' ', sizeof(c4));
        int len = n - 3;
        if (len > 4) len = 4;
        for (int i = 0; i < len; i++) c4[i] = c13[3 + i];
        for (int i = 0; i < 4; i++) {
          int j = 0;
          char cc = c4[i];
          if (cc >= 'A' && cc <= 'Z') j = cc - 'A' + 1;
          m = 27 * m + j;
        }
        return 3 + 1000 + m;
      }
    }
    // Fall through to standard path (CQ_ with a non-numeric prefix is
    // treated as nonstandard -> caller falls back to free text)
  }

  // Check for <...> callsign — no hash support -> fall back to free text
  if (c13[0] == '<') return -1;

  // Standard callsign path
  int n = len_trim(c13);
  int i = n;
  while (i >= 2) {
    if (c13[i-1] >= '0' && c13[i-1] <= '9') break;
    i--;
  }
  int iarea = i;  // Call-area digit position (1-based)

  int npdig = 0, nplet = 0;
  for (int i2 = 0; i2 < iarea - 1; i2++) {
    if (c13[i2] >= '0' && c13[i2] <= '9') npdig++;
    if (c13[i2] >= 'A' && c13[i2] <= 'Z') nplet++;
  }
  int nslet = 0;
  for (int i2 = iarea; i2 < n; i2++) {
    if (c13[i2] >= 'A' && c13[i2] <= 'Z') nslet++;
  }

  if (iarea < 2 || iarea > 3 || nplet == 0 || npdig >= iarea - 1 || nslet > 3) {
    return -1;  // Nonstandard callsign
  }

  // Callsign (base call, 6 chars)
  char callsign[6];
  memset(callsign, ' ', 6);
  if (iarea == 2) {
    callsign[0] = ' ';
    for (int i2 = 0; i2 < 5; i2++) callsign[1 + i2] = c13[i2];
  } else if (iarea == 3) {
    for (int i2 = 0; i2 < 6; i2++) callsign[i2] = c13[i2];
  } else {
    return -1;
  }

  // Index tables
  static const char a1[] = " 0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ";
  static const char a2[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ";
  static const char a3[] = "0123456789";
  static const char a4[] = " ABCDEFGHIJKLMNOPQRSTUVWXYZ";

  const char *p1 = strchr(a1, callsign[0]);
  const char *p2 = strchr(a2, callsign[1]);
  const char *p3 = strchr(a3, callsign[2]);
  const char *p4 = strchr(a4, callsign[3]);
  const char *p5 = strchr(a4, callsign[4]);
  const char *p6 = strchr(a4, callsign[5]);
  if (!p1 || !p2 || !p3 || !p4 || !p5 || !p6) return -1;

  int i1 = (int)(p1 - a1);
  int i2 = (int)(p2 - a2);
  int i3 = (int)(p3 - a3);
  int i4 = (int)(p4 - a4);
  int i5 = (int)(p5 - a4);
  int i6 = (int)(p6 - a4);

  uint32_t n28 = (uint32_t)i1 * 36u * 10u * 27u * 27u * 27u +
                 (uint32_t)i2 * 10u * 27u * 27u * 27u +
                 (uint32_t)i3 * 27u * 27u * 27u +
                 (uint32_t)i4 * 27u * 27u +
                 (uint32_t)i5 * 27u +
                 (uint32_t)i6;
  n28 += NTOKENS + MAX22;

  return (int)(n28 & 0xFFFFFFFu);  // 28-bit mask
}

// ---------------------------------------------------------------------------
// pack77_1 — Type 1/2 standard message
// Faithful port of packjt77.f90::pack77_1
// Returns 0 on success (i3 set), -1 on failure (caller falls back).
// ---------------------------------------------------------------------------
static int pack77_1(int nwords, int nw[19], char w[19][13], int &i3, int &n3, uint8_t c[77]) {
  const int MAXGRID4 = 32400;

  if (nwords < 2 || nwords > 4) return -1;

  char bcall_1[7], bcall_2[7];
  bool ok1 = chkcall_impl(w[0], bcall_1);
  bool ok2 = chkcall_impl(w[1], bcall_2);

  // CQ/DE/QRZ prefixes are forced to ok1
  // (Fortran pads w(1) with spaces, so w(1)(1:3).eq.'CQ ' matches a
  // bare "CQ". The library word is NUL-terminated, so compare the
  // trimmed word: "DE" (2 chars), "CQ" (2 chars), "CQ_" + ... (3+ chars),
  // or "QRZ" (3 chars).)
  int nw0 = nw[0];
  if (nw0 == 2 && strncmp(w[0], "DE", 2) == 0) ok1 = true;
  if (nw0 == 2 && strncmp(w[0], "CQ", 2) == 0) ok1 = true;
  if (nw0 >= 3 && strncmp(w[0], "CQ_", 3) == 0) ok1 = true;
  if (nw0 == 3 && strncmp(w[0], "QRZ", 3) == 0) ok1 = true;
  if (w[0][0] == '<' && (int)(strchr(w[0], '>') - w[0]) >= 5) ok1 = true;
  if (w[1][0] == '<' && (int)(strchr(w[1], '>') - w[1]) >= 5) ok2 = true;

  if (!ok1 || !ok2) return -1;
  if (w[0][0] == '<' && strchr(w[1], '/')) return -1;
  if (w[1][0] == '<' && strchr(w[0], '/')) return -1;
  if (nwords == 2) {
    char *slash = strchr(w[1], '/');
    if (!ok2 || (slash && (int)(slash - w[1]) >= 1)) return -1;
  }

  int ir = 0;
  int irpt = 1;  // default; overwritten below for grid4/report cases

  // Grid4/report parsing (skipped for nwords==2)
  if (nwords != 2) {
    const char *wlast = w[nwords - 1];
    char c1 = wlast[0];
    bool is_grid4_last = is_grid4(wlast);
    bool is_report_plus = (c1 == '+' || c1 == '-');
    bool is_report_rplus = (strncmp(wlast, "R+", 2) == 0 || strncmp(wlast, "R-", 2) == 0);
    int wlast_n = len_trim(wlast, 13);
    bool is_rrr = (wlast_n == 3 && strncmp(wlast, "RRR", 3) == 0);
    bool is_rr73 = (wlast_n == 4 && strncmp(wlast, "RR73", 4) == 0);
    bool is_73 = (wlast_n == 2 && strncmp(wlast, "73", 2) == 0);

    if (!is_grid4_last && !is_report_plus && !is_report_rplus &&
        !is_rrr && !is_rr73 && !is_73) {
      return -1;
    }

    if (is_report_plus) {
      ir = 0;
      // Skip the sign, parse the integer
      const char *p = wlast + 1;
      while (*p == ' ' || *p == 0) p++;
      int sign = 1;
      if (wlast[0] == '-') sign = -1;
      int val = 0;
      bool any = false;
      while (*p >= '0' && *p <= '9') { val = val * 10 + (*p - '0'); p++; any = true; }
      if (!any) return -1;
      val *= sign;
      irpt = val;
      if (irpt >= -50 && irpt <= -31) irpt = irpt + 101;
      irpt = irpt + 35;
    } else if (is_report_rplus) {
      ir = 1;
      // Skip "R+"/"R-", parse the integer
      const char *p = wlast + 2;
      while (*p == ' ' || *p == 0) p++;
      int sign = 1;
      if (wlast[1] == '-') sign = -1;
      int val = 0;
      bool any = false;
      while (*p >= '0' && *p <= '9') { val = val * 10 + (*p - '0'); p++; any = true; }
      if (!any) return -1;
      val *= sign;
      irpt = val;
      if (irpt >= -50 && irpt <= -31) irpt = irpt + 101;
      irpt = irpt + 35;
    } else if (is_rrr) {
      ir = 0; irpt = 2;
    } else if (is_rr73) {
      ir = 0; irpt = 3;
    } else if (is_73) {
      ir = 0; irpt = 4;
    }
  }

  // Type 1 or 2 detection
  int i1psuffix = index_1based(w[0], "/P ");
  int i2psuffix = index_1based(w[1], "/P ");

  if (nwords == 2 || nwords == 3 || (nwords == 4 && strncmp(w[2], "R", 1) == 0 && len_trim(w[2], 13) == 1)) {
    n3 = 0;
    i3 = 1;
    if (i1psuffix >= 4 || i2psuffix >= 4) i3 = 2;
  } else {
    return -1;
  }

  // Pack callsigns
  char c13[13];
  memset(c13, ' ', sizeof(c13));
  if (strncmp(bcall_1, "CQ_", 3) == 0 || w[0][0] == '<') {
    memset(c13, ' ', sizeof(c13));
    strncpy(c13, w[0], 12);
  } else {
    memset(c13, ' ', sizeof(c13));
    strncpy(c13, bcall_1, 12);
  }
  int n28a = pack28(c13);
  if (n28a < 0) return -1;

  memset(c13, ' ', sizeof(c13));
  if (w[1][0] == '<') {
    strncpy(c13, w[1], 12);
  } else {
    strncpy(c13, bcall_2, 12);
  }
  int n28b = pack28(c13);
  if (n28b < 0) return -1;

  // Report flags
  int ipa = 0, ipb = 0;
  if (i1psuffix >= 4 || index_1based(w[0], "/R ") >= 4) ipa = 1;
  if (i2psuffix >= 4 || index_1based(w[1], "/R ") >= 4) ipb = 1;

  // Grid4 / report packing
  const char *grid4 = w[nwords - 1];
  int igrid4 = 0;
  if (is_grid4(grid4)) {
    ir = 0;
    if (nwords == 4 && w[2][0] == 'R' && len_trim(w[2], 13) == 1) ir = 1;
    int j1 = (grid4[0] - 'A') * 18 * 10 * 10;
    int j2 = (grid4[1] - 'A') * 10 * 10;
    int j3 = (grid4[2] - '0') * 10;
    int j4 = (grid4[3] - '0');
    igrid4 = j1 + j2 + j3 + j4;
  } else {
    igrid4 = MAXGRID4 + irpt;
  }

  if (nwords == 2) {
    ir = 0;
    irpt = 1;
    igrid4 = MAXGRID4 + irpt;
  }

  // Write 77-bit codeword
  memset(c, 0, 77);
  int bit = 0;
  auto write_bits = [&](uint32_t val, int n) {
    for (int i = n - 1; i >= 0; i--) {
      c[bit++] = (val >> i) & 1;
    }
  };
  write_bits((uint32_t)n28a, 28);   // bits 0-27
  c[bit++] = ipa & 1;                 // bit 28
  write_bits((uint32_t)n28b, 28);   // bits 29-56
  c[bit++] = ipb & 1;                 // bit 57
  c[bit++] = ir & 1;                  // bit 58
  write_bits((uint32_t)igrid4, 15);   // bits 59-73
  write_bits((uint32_t)i3, 3);        // bits 74-76

  return 0;
}

// ---------------------------------------------------------------------------
// Telemetry — verified-equivalent port of the compact path's telemetry logic
// ---------------------------------------------------------------------------
static int hex2int_impl(char ch) {
  if (ch >= '0' && ch <= '9') return ch - '0';
  if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
  if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
  return -1;
}

static void ft_message_prep_impl(char *message) {
  char temp_msg[14];
  snprintf(temp_msg, sizeof(temp_msg), "%13.13s", message);
  for (int i = 0; i < 13; i++) {
    if (temp_msg[i] >= 'a' && temp_msg[i] <= 'z') temp_msg[i] = to_upper(temp_msg[i]);
  }
  strncpy(message, temp_msg, 18);
  message[18] = 0;
}

static uint8_t ft_code_impl(char c) {
  if (c >= '0' && c <= '9') return (uint8_t)(c - 47);
  if (c >= 'A' && c <= 'Z') return (uint8_t)(c - 54);
  if (c == ' ') return 0;
  if (c == '+') return 37;
  if (c == '-') return 38;
  if (c == '.') return 39;
  if (c == '/') return 40;
  if (c == '?') return 41;
  return 255;
}

static int telemetry_pack(char *message, uint8_t c[77], int &i3, int &n3) {
  // WSJT-X pack77, 0.5 (telemetry): c18 = the first word of the message,
  // truncated to 18 chars, interpreted as three 6-char hex fields (3z6).
  // Reject if the first word is shorter than 18 chars, contains a
  // non-hex character, or the first 6-char group is >= 2**23.
  int i0 = 0;
  while (i0 < (int)strlen(message) && message[i0] != ' ' && message[i0] != 0) i0++;
  if (i0 < 18) return -1;

  char c18[19];
  memcpy(c18, message, 18);
  c18[18] = 0;
  int i;
  for (i = 0; i < 18; i++) {
    if (hex2int_impl(c18[i]) == -1) return -1;
  }

  // First 6-char group — ntel(1) — must be < 2**23 (b23 output field)
  int ntel1 = 0;
  for (i = 0; i < 6; i++) ntel1 = ntel1 * 16 + hex2int_impl(c18[i]);
  if (ntel1 >= (1 << 23)) return -1;

  char temp_msg[19];
  snprintf(temp_msg, sizeof(temp_msg), "%18.18s", c18);
  for (i = 0; i < 18; i++) temp_msg[i] = to_upper(temp_msg[i]);
  strncpy(message, temp_msg, 18);
  message[18] = 0;

  int j;
  int temp_int;
  temp_int = (message[0] == ' ') ? 0 : hex2int_impl(message[0]);
  for (i = 1; i < 4; ++i) {
    c[i - 1] = ((temp_int << i) & 0x8) >> 3 & 1;
  }
  temp_int = (message[1] == ' ') ? 0 : hex2int_impl(message[1]);
  for (i = 0; i < 4; ++i) {
    c[i + 3] = ((temp_int << i) & 0x8) >> 3 & 1;
  }
  for (i = 0; i < 8; ++i) {
    temp_int = (message[2 * i + 2] == ' ') ? 0 : hex2int_impl(message[2 * i + 2]);
    for (j = 0; j < 4; ++j) {
      c[(i + 1) * 8 + j - 1] = ((temp_int << j) & 0x8) >> 3 & 1;
    }
    temp_int = (message[2 * i + 3] == ' ') ? 0 : hex2int_impl(message[2 * i + 3]);
    for (j = 0; j < 4; ++j) {
      c[(i + 1) * 8 + j + 3] = ((temp_int << j) & 0x8) >> 3 & 1;
    }
  }

  i3 = 0;
  n3 = 5;
  // Type bits at the end
  for (i = 0; i < 3; ++i) c[i + 71] = (n3 >> i) & 1;
  for (i = 0; i < 3; ++i) c[i + 74] = (i3 >> i) & 1;

  return 0;
}

// ---------------------------------------------------------------------------
// Free text — verified-equivalent port of packjt77.f90::packtext77
// ---------------------------------------------------------------------------
static void free_text_pack(char *message, uint8_t c[77], int &i3, int &n3) {
  ft_message_prep_impl(message);

  uint8_t qa[10] = {0}, qb[10] = {0};
  uint8_t x;
  int i, j;
  uint32_t ireg = 0;

  for (i = 0; i < 13; ++i) {
    x = ft_code_impl(message[i]);
    if (x == 255) x = 0;  // match packtext77: unknown character -> blank
    // mult: ireg = 42 * qa + carry
    ireg = 0;
    for (j = 0; j < 9; ++j) {
      ireg = (uint8_t)qa[j] * 42 + (uint8_t)((ireg >> 8) & 0xff);
      qb[j] = (uint8_t)(ireg & 0xff);
    }
    qb[9] = (uint8_t)((ireg >> 8) & 0xff);
    // add: ireg = x << 8; ireg = qb + carry
    ireg = (uint32_t)x << 8;
    for (j = 0; j < 9; ++j) {
      ireg = (uint8_t)qb[j] + (uint8_t)((ireg >> 8) & 0xff);
      qa[j] = (uint8_t)(ireg & 0xff);
    }
    qa[9] = (uint8_t)((ireg >> 8) & 0xff);
  }

  // Format bits to output array (71 bits)
  for (i = 1; i < 8; ++i) {
    c[i - 1] = ((qa[8] << i) & 0x80) >> 7 & 1;
  }
  for (i = 0; i < 8; ++i) {
    for (j = 0; j < 8; ++j) {
      c[(i + 1) * 8 + j - 1] = ((qa[7 - i] << j) & 0x80) >> 7 & 1;
    }
  }

  // Type bits
  i3 = 0;
  n3 = 0;
  for (i = 0; i < 3; ++i) c[i + 71] = (n3 >> i) & 1;
  for (i = 0; i < 3; ++i) c[i + 74] = (i3 >> i) & 1;
}

// ---------------------------------------------------------------------------
// upstream_pack77 — top-level dispatcher
// Faithful port of packjt77.f90::pack77 (Type 1/2 + 0.5 + 0.0 scope)
// ---------------------------------------------------------------------------
int upstream_pack77(char *msg, uint8_t c[77]) {
  char msg_buf[37];
  memset(msg_buf, 0, sizeof(msg_buf));
  strncpy(msg_buf, msg, 36);
  msg_buf[36] = 0;

  int i3 = -1, n3 = -1;

  // Upper-case in place (split77 does this in the Fortran reference; do it
  // here so the CQ/DE/QRZ prefix check below sees the same message).
  for (int i = 0; i < 36 && msg_buf[i]; i++) msg_buf[i] = to_upper(msg_buf[i]);

  // Split into words (also upper-cases internally and runs the CQ special case)
  int nwords = 0;
  int nw[19] = {0};
  char w[19][13];
  split77(msg_buf, nwords, nw, w);

  // WSJT-X pack77 (lib/77bit/packjt77.f90): telemetry (0.5) is only considered
  // when the message does not begin with CQ/DE/QRZ and holds fewer than two
  // words — Fortran: if msg(1:3).eq.'CQ ' .or. msg(1:3).eq.'DE ' .or.
  // msg(1:4).eq.'QRZ ' go to 100, then if(nwords.ge.2) go to 100.
  // The Fortran reads the prefix on the 37-char space-padded message, so
  // pad a copy the same way before comparing.
  char prefix_buf[37];
  memcpy(prefix_buf, msg_buf, 36);
  prefix_buf[36] = 0;
  for (int i = (int)strlen(prefix_buf); i < 37; i++) prefix_buf[i] = ' ';
  bool skip_telemetry = (strncmp(prefix_buf, "CQ ", 3) == 0) ||
                        (strncmp(prefix_buf, "DE ", 3) == 0) ||
                        (strncmp(prefix_buf, "QRZ ", 4) == 0) ||
                        (nwords >= 2);
  if (!skip_telemetry && telemetry_pack(msg_buf, c, i3, n3) == 0) {
    strncpy(msg, msg_buf, 36);
    return 0;
  }

  // Type 1/2 (standard message)
  if (pack77_1(nwords, nw, w, i3, n3, c) == 0) {
    strncpy(msg, msg_buf, 36);
    return 0;
  }

  // Free text fallback
  free_text_pack(msg_buf, c, i3, n3);
  strncpy(msg, msg_buf, 36);
  return 0;
}

}  // namespace UpstreamPack77

#endif  // JTENCODE_FULL_PACKMSG
