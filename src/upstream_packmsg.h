// upstream_packmsg.h
// Faithful C++ port of WSJT-X lib/packjt.f90 (packmsg and helpers).
// Returns 12 6-bit symbols (dat[0..11]) — the 72-bit data block that
// upstream entail() packs into data0(1..9) and encode232 encodes.
//
// Message types (itype):
//   1 standard, 2 prefix (CQ/QRZ/DE), 3 suffix (CQ/QRZ/DE),
//   4 callsign prefix, 5 callsign suffix, 6 free text, -1 undeliverable
//
// Declarations only — the implementation is compiled only when
// JTENCODE_FULL_PACKMSG is defined (see upstream_packmsg.cpp).
#pragma once
#include <stdint.h>

namespace UpstreamPackmsg {

int upstream_packmsg(const char *msg, uint8_t dat[12], int &itype);
void upstream_entail(const uint8_t dat[12], uint8_t c[13]);

}  // namespace UpstreamPackmsg
