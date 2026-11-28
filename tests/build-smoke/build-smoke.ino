/*
 * JTEncode build smoke test — no hardware required.
 *
 * Exercises every encode path so the library is compiled and linked
 * against whatever core the sketch is built for. Used by the build-matrix
 * CI workflow (.github/workflows/build-matrix.yml) to verify the library
 * builds on the major Arduino architectures (AVR, ATSAMD, ESP32, ESP8266,
 * Renesas).
 */
#include <JTEncode.h>

JTEncode enc;

void setup()
{
  Serial.begin(115200);
  // JT4 is the largest symbol buffer (207)
  uint8_t symbols[JT4_SYMBOL_COUNT];

  enc.jt65_encode("NT7S", symbols);
  enc.jt9_encode("NT7S", symbols);
  enc.jt4_encode("NT7S", symbols);
  enc.ft8_encode("NT7S", symbols);
  enc.wspr_encode("NT7S", "CN84", 10, symbols);
  enc.fsq_encode("NT7S", "HELLO", symbols);
  enc.fsq_dir_encode("NT7S", "CN84", ' ', "TEST", symbols);

  char grid[7];
  enc.latlon_to_grid(44.5, -122.5, grid);

  Serial.print("JTEncode built OK; symbols[0]=");
  Serial.println(symbols[0]);
}

void loop() {}
