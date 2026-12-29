/*
 * JTEncode_pgmspace.h - portable PROGMEM / pgm_read_{byte,word,dword} shim
 *
 * The tables in this library (fsq_code_table, crc8_table, jt9i, generator_bits,
 * and the OHFD lookup/frequency tables) are kept in flash on AVR so they do not
 * consume RAM. On every other architecture, keeping them in flash is not required
 * (most 32-bit boards have far more RAM than the ~3.5 KB of tables), so we fall
 * back to plain memory.
 *
 * Selection logic:
 *   1. Any AVR chip          -> <avr/pgmspace.h> (real flash path)
 *   2. Core provides         -> <pgmspace.h> (ESP8266, ESP32, etc. — real flash
 *      pgmspace.h             path with their own PROGMEM/pgm_read_* helpers)
 *   3. Otherwise             -> plain-RAM fallback (host builds, unknown cores)
 *
 * This makes the library build on all architectures listed in
 * library.properties (architectures=*), not just the AVR chips that were
 * originally hard-coded in the include guards.
 */

#ifndef JTENCODE_PGMSPACE_H
#define JTENCODE_PGMSPACE_H

#if defined(__AVR__)
  #include <avr/pgmspace.h>
#elif defined(__has_include)
  #if __has_include(<pgmspace.h>)
    #include <pgmspace.h>
  #else
    #ifndef PROGMEM
      #define PROGMEM
    #endif
    #ifndef pgm_read_byte
      #define pgm_read_byte(x) (*(const uint8_t *)(x))
    #endif
    #ifndef pgm_read_word
      #define pgm_read_word(x) (*(const uint16_t *)(x))
    #endif
    #ifndef pgm_read_dword
      #define pgm_read_dword(x) (*(const uint32_t *)(x))
    #endif
  #endif
#else
  #ifndef PROGMEM
    #define PROGMEM
  #endif
  #ifndef pgm_read_byte
    #define pgm_read_byte(x) (*(const uint8_t *)(x))
  #endif
  #ifndef pgm_read_word
    #define pgm_read_word(x) (*(const uint16_t *)(x))
  #endif
  #ifndef pgm_read_dword
    #define pgm_read_dword(x) (*(const uint32_t *)(x))
  #endif
#endif

#endif /* JTENCODE_PGMSPACE_H */
