#!/bin/sh
# Build and run the JTEncode high-priority bug harness.
# Usage: tests/run_tests.sh
# Override the Arduino stub location with: STUB=/path/to/stub tests/run_tests.sh
# Select the full packmsg encoder: JTENCODE_FULL_PACKMSG=1 tests/run_tests.sh
set -eu

REPO="$(cd "$(dirname "$0")/.." && pwd)"
STUB="${STUB:-$REPO/tests/stub}"
BUILD="$REPO/tests/build"

if [ ! -f "$STUB/Arduino.h" ]; then
  echo "ERROR: Arduino stub not found at $STUB" >&2
  echo "The stub must contain Arduino.h (see tests/stub/Arduino.h)." >&2
  echo "Point STUB at a valid stub, e.g.:" >&2
  echo "  STUB=/path/to/stub $0" >&2
  exit 2
fi

mkdir -p "$BUILD"

EXTRA_FLAGS=""
EXTRA_SRCS=""
if [ "${JTENCODE_FULL_PACKMSG:-0}" = "1" ]; then
  EXTRA_FLAGS="-DJTENCODE_FULL_PACKMSG"
  EXTRA_SRCS="$REPO/src/upstream_packmsg.cpp $REPO/src/upstream_pack77.cpp"
fi

# Compile the C sources as C, then link the C++ harness with ASan.
gcc -std=c11 -O1 -I"$STUB" -I"$REPO/src" -c "$REPO/src/crc14.c" -o "$BUILD/crc14.o"
gcc -std=c11 -O1 -I"$STUB" -I"$REPO/src" -c "$REPO/src/nhash.c" -o "$BUILD/nhash.o"
gcc -std=c11 -O1 -Wall -Wextra -Werror -I"$STUB" -I"$REPO/src" -c "$REPO/src/ohf_deep_encode.c" -o "$BUILD/ohf_deep_encode.o"

g++ -std=c++11 -g -O1 -fsanitize=address \
    -I"$STUB" -I"$REPO/src" \
    $EXTRA_FLAGS \
    -DREPO_ROOT="\"$REPO\"" \
    "$REPO/tests/harness.cpp" \
    "$REPO/src/JTEncode.cpp" \
    "$REPO/src/init_rs_int.cpp" \
    "$REPO/src/encode_rs_int.cpp" \
    $EXTRA_SRCS \
    "$BUILD/crc14.o" "$BUILD/nhash.o" "$BUILD/ohf_deep_encode.o" \
    -o "$BUILD/harness"

"$BUILD/harness"

# Full-path regression test (type detection + dat layout).
if [ "${JTENCODE_FULL_PACKMSG:-0}" = "1" ]; then
  echo
  echo "=== Full packmsg regression test ==="
  g++ -std=c++11 -O2 -DJTENCODE_FULL_PACKMSG \
      -I"$STUB" -I"$REPO/src" \
      "$REPO/tests/test_full_packmsg.cpp" \
      "$REPO/src/upstream_packmsg.cpp" \
      -o "$BUILD/test_full_packmsg"
  "$BUILD/test_full_packmsg"
fi
