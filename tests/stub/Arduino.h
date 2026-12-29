#ifndef ARDUINO_H
#define ARDUINO_H
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <math.h>
#include <ctype.h>
#include <stdlib.h>
#include <stdio.h>
#include <stdbool.h>
#include <iostream>
typedef uint8_t byte;
#define PROGMEM
#define PGM_P const char*
#define pgm_read_byte(x) (*(const uint8_t *)(x))
#define pgm_read_word(x) (*(const uint16_t *)(x))
#define pgm_read_dword(x) (*(const uint32_t *)(x))
#define LED_BUILTIN 13
#define HIGH 1
#define LOW 0
#define OUTPUT 1
#define INPUT_PULLUP 2
static inline unsigned int word(unsigned char a, unsigned char b) { return (a << 8) | b; }
class SerialStub {
public:
  operator bool() const { return true; }
  void begin(unsigned long) {}
  template<typename T> void print(const T& v, int = 2) { std::cout << v; }
  template<typename T> void println(const T& v) { std::cout << v << "\n"; }
  void println() { std::cout << "\n"; }
};
extern SerialStub Serial;
unsigned long millis();
void delay(unsigned long ms);
void digitalWrite(int pin, int val);
void pinMode(int pin, int mode);
// Hardware TRNG stand-in (deterministic LCG so the smoke test is reproducible)
inline long random(long howsmall, long howbig)
{
  static unsigned int state = 0x2F6E2B1;
  if (howsmall >= howbig) return howsmall;
  state = state * 1103515245UL + 12345UL;
  return howsmall + (long)(state % (unsigned long)(howbig - howsmall));
}
inline void randomSeed(unsigned long) {}
#endif
