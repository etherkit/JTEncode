// upstream_pack77.h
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
// Declarations only — the implementation is compiled only when
// JTENCODE_FULL_PACKMSG is defined (see upstream_pack77.cpp).
#pragma once
#include <stdint.h>

namespace UpstreamPack77 {

// Pack msg into a 77-bit codeword (bits 0..76). The message is modified
// in place (case-folded and truncated as the Fortran reference does).
int upstream_pack77(char *msg, uint8_t c[77]);

}  // namespace UpstreamPack77
