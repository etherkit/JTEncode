#!/bin/sh
# Build and run the JTEncode high-priority bug harness.
# Usage: tests/run_tests.sh
# Override the Arduino stub location with: STUB=/path/to/stub tests/run_tests.sh
set -eu

REPO="$(cd "$(dirname "$0")/.." && pwd)"
STUB="${STUB:-/opt/data/profiles/sam-swe/cache/scratch/jt-stub}"
BUILD="$REPO/tests/build"

if [ ! -f "$STUB/Arduino.h" ]; then
  echo "ERROR: Arduino stub not found at $STUB" >&2
  echo "The stub must contain Arduino.h and avr/pgmspace.h." >&2
  echo "Point STUB at a valid stub, e.g.:" >&2
  echo "  STUB=/path/to/stub $0" >&2
  exit 2
fi

mkdir -p "$BUILD"

# Compile the C sources as C, then link the C++ harness with ASan.
gcc -std=c11 -O1 -I"$STUB" -I"$REPO/src" -c "$REPO/src/crc14.c" -o "$BUILD/crc14.o"
gcc -std=c11 -O1 -I"$STUB" -I"$REPO/src" -c "$REPO/src/nhash.c" -o "$BUILD/nhash.o"

g++ -std=c++11 -g -O1 -fsanitize=address \
    -I"$STUB" -I"$REPO/src" \
    -DREPO_ROOT="\"$REPO\"" \
    "$REPO/tests/harness.cpp" \
    "$REPO/src/JTEncode.cpp" \
    "$REPO/src/init_rs_int.cpp" \
    "$REPO/src/encode_rs_int.cpp" \
    "$BUILD/crc14.o" "$BUILD/nhash.o" \
    -o "$BUILD/harness"

"$BUILD/harness"
