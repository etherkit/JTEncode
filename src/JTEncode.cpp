/*
 * JTEncode.cpp - JT65/JT9/WSPR/FSQ encoder library for Arduino
 *
 * Copyright (C) 2015-2021 Jason Milldrum <milldrum@gmail.com>
 *
 * Based on the algorithms presented in the WSJT software suite.
 * Thanks to Andy Talbot G4JNT for the whitepaper on the WSPR encoding
 * process that helped me to understand all of this.
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */

#include <JTEncode.h>
#include <crc14.h>
#include <generator.h>
#include <nhash.h>
#include "upstream_packmsg.h"
#include "upstream_pack77.h"

#include <string.h>
#include <ctype.h>
#include <stdlib.h>
#include <stdint.h>
#include <stdio.h>

#include "JTEncode_pgmspace.h"

#include "Arduino.h"

// Define an upper bound on the number of glyphs.  Defining it this
// way allows adding characters without having to update a hard-coded
// upper bound.
#define NGLYPHS         (sizeof(fsq_code_table)/sizeof(fsq_code_table[0]))

/* Public Class Members */

JTEncode::JTEncode(void)
{
  // Initialize the Reed-Solomon encoder
  rs_inst = (struct rs *)(intptr_t)init_rs_int(6, 0x43, 3, 1, 51, 0);
  memset(callsign, 0, sizeof(callsign));
  memset(locator, 0, sizeof(locator));
  power = -1;
}

JTEncode::~JTEncode()
{
  if(rs_inst != NULL)
  {
    free_rs_int(rs_inst);
    rs_inst = NULL;
  }
}

/*
 * jt65_encode(const char * message, uint8_t * symbols)
 *
 * Takes an arbitrary message of up to 13 allowable characters and returns
 * a channel symbol table.
 *
 * message - Plaintext Type 6 message.
 * symbols - Array of channel symbols to transmit returned by the method.
 *  Ensure that you pass a uint8_t array of at least size JT65_SYMBOL_COUNT to the method.
 *
 */
void JTEncode::jt65_encode(const char * msg, uint8_t * symbols)
{
  char message[14];
  memset(message, 0, 14);
  strncpy(message, msg, 13);
  message[13] = 0;

  // Ensure that the message text conforms to standards
  // --------------------------------------------------
  jt_message_prep(message);

  // Bit packing
  // -----------
  uint8_t c[12];
  jt65_bit_packing(message, c);

  // Reed-Solomon encoding
  // ---------------------
  uint8_t s[JT65_ENCODE_COUNT];
  rs_encode(c, s);

  // Interleaving
  // ------------
  jt65_interleave(s);

  // Gray Code
  // ---------
  jt_gray_code(s, JT65_ENCODE_COUNT);

  // Merge with sync vector
  // ----------------------
  jt65_merge_sync_vector(s, symbols);
}

/*
 * jt9_encode(const char * message, uint8_t * symbols)
 *
 * Takes an arbitrary message of up to 13 allowable characters and returns
 * a channel symbol table.
 *
 * message - Plaintext Type 6 message.
 * symbols - Array of channel symbols to transmit returned by the method.
 *  Ensure that you pass a uint8_t array of at least size JT9_SYMBOL_COUNT to the method.
 *
 */
void JTEncode::jt9_encode(const char * msg, uint8_t * symbols)
{
  char message[14];
  memset(message, 0, 14);
  strncpy(message, msg, 13);
  message[13] = 0;

  // Ensure that the message text conforms to standards
  // --------------------------------------------------
  jt_message_prep(message);

  // Bit packing
  // -----------
  uint8_t c[13];
  jt9_bit_packing(message, c);

  // Convolutional Encoding
  // ---------------------
  uint8_t s[JT9_BIT_COUNT];
  convolve(c, s, 13, JT9_BIT_COUNT);

  // Interleaving
  // ------------
  jt9_interleave(s);

  // Pack into 3-bit symbols
  // -----------------------
  uint8_t a[JT9_ENCODE_COUNT];
  jt9_packbits(s, a);

  // Gray Code
  // ---------
  jt_gray_code(a, JT9_ENCODE_COUNT);

  // Merge with sync vector
  // ----------------------
  jt9_merge_sync_vector(a, symbols);
}

/*
 * jt4_encode(const char * message, uint8_t * symbols)
 *
 * Takes an arbitrary message of up to 13 allowable characters and returns
 * a channel symbol table.
 *
 * message - Plaintext Type 6 message.
 * symbols - Array of channel symbols to transmit returned by the method.
 *  Ensure that you pass a uint8_t array of at least size JT4_SYMBOL_COUNT to the method.
 *
 */
void JTEncode::jt4_encode(const char * msg, uint8_t * symbols)
{
  char message[14];
  memset(message, 0, 14);
  strncpy(message, msg, 13);
  message[13] = 0;

  // Ensure that the message text conforms to standards
  // --------------------------------------------------
  jt_message_prep(message);

  // Bit packing
  // -----------
  uint8_t c[13];
  jt9_bit_packing(message, c);

  // Convolutional Encoding
  // ---------------------
  uint8_t s[JT4_BIT_COUNT];
  convolve(c, s, 13, JT4_BIT_COUNT);

  // Interleaving
  // ------------
  jt9_interleave(s);

  // Merge with sync vector (with inverted sync for negative reports)
  // ---------------------------------------------------------------
  jt4_merge_sync_vector(message, s, symbols);
}

/*
 * wspr_encode(const char * call, const char * loc, const uint8_t dbm, uint8_t * symbols)
 *
 * Takes a callsign, grid locator, and power level and returns a WSPR symbol
 * table for a Type 1, 2, or 3 message.
 *
 * call - Callsign (12 characters maximum).
 * loc - Maidenhead grid locator (6 characters maximum).
 * dbm - Output power in dBm.
 * symbols - Array of channel symbols to transmit returned by the method.
 *  Ensure that you pass a uint8_t array of at least size WSPR_SYMBOL_COUNT to the method.
 *
 */
void JTEncode::wspr_encode(const char * call, const char * loc, const int8_t dbm, uint8_t * symbols)
{
  char call_[13];
  char loc_[7];
  uint8_t dbm_ = dbm;
  memset(call_, 0, sizeof(call_));
  memset(loc_, 0, sizeof(loc_));
  strncpy(call_, call, sizeof(call_) - 1);
  strncpy(loc_, loc, sizeof(loc_) - 1);

  // Ensure that the message text conforms to standards
  // --------------------------------------------------
  wspr_message_prep(call_, loc_, dbm_);

  // Bit packing
  // -----------
  uint8_t c[11];
  wspr_bit_packing(c);

  // Convolutional Encoding
  // ---------------------
  uint8_t s[WSPR_SYMBOL_COUNT];
  convolve(c, s, 11, WSPR_BIT_COUNT);

  // Interleaving
  // ------------
  wspr_interleave(s);

  // Merge with sync vector
  // ----------------------
  wspr_merge_sync_vector(s, symbols);
}

/*
 * fsq_encode(const char * from_call, const char * message, uint8_t * symbols)
 *
 * Takes an arbitrary message and returns a FSQ channel symbol table.
 *
 * from_call - Callsign of issuing station (maximum size: 20)
 * message - Null-terminated message string, no greater than 130 chars in length
 * symbols - Array of channel symbols to transmit returned by the method.
 *  Ensure that you pass a uint8_t array of at least 2x (call + message + 5) + 1
 *  characters to the method. Each transmitted character can produce up to two
 *  channel symbols, plus the 0xFF terminator.
 *
 * Note: characters with no entry in the FSQ table are silently dropped
 * (they produce no channel symbols).
 *
 */
void JTEncode::fsq_encode(const char * from_call, const char * message, uint8_t * symbols)
{
  char tx_buffer[160];
  char * tx_message;
  uint16_t symbol_pos = 0;
  uint8_t i, fch, vcode1, vcode2;
  uint8_t cur_tone = 0;

  // Clear out the transmit buffer
  // -----------------------------
  memset(tx_buffer, 0, sizeof(tx_buffer));

  // Create the message to be transmitted
  // ------------------------------------
  // Buffer sized for the documented maximum: 20-char call + 130-char message.
  snprintf(tx_buffer, sizeof(tx_buffer), "  \n%s: %s", from_call, message);

  tx_message = tx_buffer;

  // Iterate through the message and encode
  // --------------------------------------
  while(*tx_message != '\0')
  {
    for(i = 0; i < NGLYPHS; i++)
    {
      uint8_t ch = (uint8_t)*tx_message;

      // Check each element of the varicode table to see if we've found the
      // character we're trying to send.
      fch = pgm_read_byte(&fsq_code_table[i].ch);

      if(fch == ch)
      {
          // Found the character, now fetch the varicode chars
          vcode1 = pgm_read_byte(&(fsq_code_table[i].var[0]));
          vcode2 = pgm_read_byte(&(fsq_code_table[i].var[1]));

          // Transmit the appropriate tone per a varicode char
          if(vcode2 == 0)
          {
            // If the 2nd varicode char is a 0 in the table,
            // we are transmitting a lowercase character, and thus
            // only transmit one tone for this character.

            // Generate tone
            cur_tone = ((cur_tone + vcode1 + 1) % 33);
            symbols[symbol_pos++] = cur_tone;
          }
          else
          {
            // If the 2nd varicode char is anything other than 0 in
            // the table, then we need to transmit both

            // Generate 1st tone
            cur_tone = ((cur_tone + vcode1 + 1) % 33);
            symbols[symbol_pos++] = cur_tone;

            // Generate 2nd tone
            cur_tone = ((cur_tone + vcode2 + 1) % 33);
            symbols[symbol_pos++] = cur_tone;
          }
          break; // We've found and transmitted the char,
             // so exit the for loop
        }
    }

    tx_message++;
  }

  // Message termination
  // ----------------
  symbols[symbol_pos] = 0xff;
}

/*
 * fsq_dir_encode(const char * from_call, const char * to_call, const char cmd, const char * message, uint8_t * symbols)
 *
 * Takes an arbitrary message and returns a FSQ channel symbol table.
 *
 * from_call - Callsign from which message is directed (maximum size: 20)
 * to_call - Callsign to which message is directed (maximum size: 20)
 * cmd - Directed command
 * message - Null-terminated message string, no greater than 100 chars in length
 * symbols - Array of channel symbols to transmit returned by the method.
 *  Ensure that you pass a uint8_t array of at least 2x (from_call + to_call + message + 13) + 1
 *  characters to the method. Each transmitted character can produce up to two
 *  channel symbols, plus the 0xFF terminator.
 *
 * Note: characters with no entry in the FSQ table are silently dropped
 * (they produce no channel symbols).
 *
 */
void JTEncode::fsq_dir_encode(const char * from_call, const char * to_call, const char cmd, const char * message, uint8_t * symbols)
{
  char tx_buffer[160];
  char * tx_message;
  uint16_t symbol_pos = 0;
  uint8_t i, fch, vcode1, vcode2, from_call_crc;
  uint8_t cur_tone = 0;

  // Generate a CRC on from_call
  // ---------------------------
  from_call_crc = crc8(from_call);

  // Clear out the transmit buffer
  // -----------------------------
  memset(tx_buffer, 0, sizeof(tx_buffer));

  // Create the message to be transmitted
  // We are building a directed message here.
  // FSQ very specifically needs "  \b  " in
  // directed mode to indicate EOT. A single backspace won't do it.
  // Buffer sized for the documented maximum: 20-char calls + 100-char message.
  snprintf(tx_buffer, sizeof(tx_buffer), "  \n%s:%02x%s%c%s%s", from_call, from_call_crc, to_call, cmd, message, "  \b  ");

  tx_message = tx_buffer;

  // Iterate through the message and encode
  // --------------------------------------
  while(*tx_message != '\0')
  {
    for(i = 0; i < NGLYPHS; i++)
    {
      uint8_t ch = (uint8_t)*tx_message;

      // Check each element of the varicode table to see if we've found the
      // character we're trying to send.
      fch = pgm_read_byte(&fsq_code_table[i].ch);

      if(fch == ch)
      {
          // Found the character, now fetch the varicode chars
          vcode1 = pgm_read_byte(&(fsq_code_table[i].var[0]));
          vcode2 = pgm_read_byte(&(fsq_code_table[i].var[1]));

          // Transmit the appropriate tone per a varicode char
          if(vcode2 == 0)
          {
            // If the 2nd varicode char is a 0 in the table,
            // we are transmitting a lowercase character, and thus
            // only transmit one tone for this character.

            // Generate tone
            cur_tone = ((cur_tone + vcode1 + 1) % 33);
            symbols[symbol_pos++] = cur_tone;
          }
          else
          {
            // If the 2nd varicode char is anything other than 0 in
            // the table, then we need to transmit both

            // Generate 1st tone
            cur_tone = ((cur_tone + vcode1 + 1) % 33);
            symbols[symbol_pos++] = cur_tone;

            // Generate 2nd tone
            cur_tone = ((cur_tone + vcode2 + 1) % 33);
            symbols[symbol_pos++] = cur_tone;
          }
          break; // We've found and transmitted the char,
             // so exit the for loop
        }
    }

    tx_message++;
  }

  // Message termination
  // ----------------
  symbols[symbol_pos] = 0xff;
}

/*
 * ft8_encode(const char * message, uint8_t * symbols)
 *
 * Takes an arbitrary message of up to 13 allowable characters or a telemetry message
 * of up to 18 hexadecimal digit (in string format) and returns a channel symbol table.
 * Encoded for the FT8 protocol used in WSJT-X v2.0 and beyond (79 channel symbols).
 *
 * message - Type 0.0 free text message or Type 0.5 telemetry message.
 * symbols - Array of channel symbols to transmit returned by the method.
 *  Ensure that you pass a uint8_t array of at least size FT8_SYMBOL_COUNT to the method.
 *
 */
void JTEncode::ft8_encode(const char * msg, uint8_t * symbols)
{
#ifdef JTENCODE_FULL_PACKMSG
  char message[37];
  memset(message, 0, 37);
  strncpy(message, msg, 36);
  message[36] = 0;
#else
  char message[19];
  memset(message, 0, 19);
  strncpy(message, msg, 18);
  message[18] = 0;
#endif

  // Bit packing
  // -----------
  uint8_t c[77];
  memset(c, 0, 77);
  ft8_bit_packing(message, c);

  // Message Encoding
  // ----------------
  uint8_t s[FT8_BIT_COUNT];
  ft8_encode(c, s);

  // Merge with sync vector
  // ----------------------
  ft8_merge_sync_vector(s, symbols);
}

void JTEncode::ft4_encode(const char * msg, uint8_t * symbols)
{
#ifdef JTENCODE_FULL_PACKMSG
  char message[37];
  memset(message, 0, 37);
  strncpy(message, msg, 36);
  message[36] = 0;
#else
  char message[19];
  memset(message, 0, 19);
  strncpy(message, msg, 18);
  message[18] = 0;
#endif

  // Bit packing (shared with FT8 — same 77-bit message format)
  // -----------------------------------------------------------
  uint8_t c[77];
  memset(c, 0, 77);
  ft8_bit_packing(message, c);

  // FT4 whitening — XOR the 77-bit payload with the rvec table
  // (WSJT-X lib/ft4/genft4.f90)
  // -----------------------------------------------------------
  static const uint8_t rvec[77] PROGMEM = {
    0,1,0,0,1,0,1,0,0,1,0,1,1,1,1,0,1,0,0,0,1,0,0,1,1,0,1,1,0, 1,0,0,1,0,1,1,0,0,0,0,1,0,0,0,1,0,1,0,0,1,1,1,1,0,0,1,0,1, 0,1,0,1,0,1,1,0,1,1,1,1,1,0,0,0,1,0,1
  };
  for (int i = 0; i < 77; ++i)
  {
    c[i] ^= pgm_read_byte(&rvec[i]);
  }

  // Message Encoding (shared with FT8 — same CRC-14 + LDPC(174,91))
  // -----------------------------------------------------------
  uint8_t s[FT4_BIT_COUNT];
  ft8_encode(c, s);

  // Merge with sync vector
  // ----------------------
  ft4_merge_sync_vector(s, symbols);
}

/*
 * ohfd_encode(const ohfd_frame_t * frame, uint8_t tier, uint8_t * symbols)
 *
 * Encodes an open-hf-2800 deep-SNR OHFD frame (schema 0..7) for the specified
 * duration tier (OHFD_TIER_30, OHFD_TIER_60, or OHFD_TIER_120) into 172
 * continuous-phase 8-FSK channel symbols in [0..7].
 *
 * frame - Pointer to populated ohfd_frame_t (use the ohfd_payload_* helpers to
 *   build frame->payload38 for schemas 0..7, including schema 7 sub-types
 *   ohfd_payload_page_ack, ohfd_payload_emcomm_sitrep, ohfd_payload_extended_call,
 *   and ohfd_payload_raw35).
 * tier - OHFD_TIER_30 (0), OHFD_TIER_60 (1), or OHFD_TIER_120 (2).
 * symbols - Array of channel symbols to transmit returned by the method.
 *   Ensure that you pass a uint8_t array of at least size OHFD_SYMBOL_COUNT (172).
 *
 * Returns OHFD_OK (0) on success, or a negative OHFD_ERR_* code on invalid input.
 */
int JTEncode::ohfd_encode(const ohfd_frame_t * frame, uint8_t tier, uint8_t * symbols)
{
  return ohfd_encode_symbols(frame, tier, symbols);
}

/*
 * ohfd30_encode / ohfd60_encode / ohfd120_encode (full frame overloads)
 *
 * Tier-specific wrappers around ohfd_encode() for OHFD30 (160 ms, 6.25 Hz, 27.52 s),
 * OHFD60 (320 ms, 3.125 Hz, 55.04 s), and OHFD120 (640 ms, 1.5625 Hz, 110.08 s).
 */
int JTEncode::ohfd30_encode(const ohfd_frame_t * frame, uint8_t * symbols)
{
  return ohfd_encode_symbols(frame, OHFD_TIER_30, symbols);
}

int JTEncode::ohfd60_encode(const ohfd_frame_t * frame, uint8_t * symbols)
{
  return ohfd_encode_symbols(frame, OHFD_TIER_60, symbols);
}

int JTEncode::ohfd120_encode(const ohfd_frame_t * frame, uint8_t * symbols)
{
  return ohfd_encode_symbols(frame, OHFD_TIER_120, symbols);
}

/*
 * ohfd30_encode / ohfd60_encode / ohfd120_encode (Schema 0 beacon overloads)
 *
 * Convenience WSPR-style beacon encoders for Schema 0 (Beacon).
 *
 * call - Station callsign (2..8 chars in [0-9A-Z/]).
 * loc - 4- or 6-character Maidenhead grid locator, or NULL/"" for NO_FIX.
 * dbm - Output power in dBm (-30..+60, quantized to extended WSPR 0/3/7 steps),
 *   or OHFD_POWER_NA (127) for N/A.
 * symbols - Array of at least OHFD_SYMBOL_COUNT (172) uint8_t tones in [0..7].
 * ssid - Optional SSID (0..15, default 0).
 * seq - Optional rolling 3-bit sequence counter (0..7, default 0).
 * caps - Optional 8-bit OHFD_CAP_* capability bitmask (default 0).
 * tag - Optional up to 5-character tag (e.g. "POTA!", "QRP", or NULL).
 *
 * Returns OHFD_OK (0) on success, or a negative OHFD_ERR_* code on invalid input.
 */
int JTEncode::ohfd_beacon_encode(const char * call, const char * loc, int8_t dbm,
                                 uint8_t tier, uint8_t * symbols,
                                 uint8_t ssid, uint8_t seq, uint8_t caps, const char * tag)
{
  uint64_t p38 = 0;
  int rc = ohfd_payload_beacon(caps, tag, &p38);
  if(rc != OHFD_OK)
  {
    return rc;
  }

  ohfd_frame_t frame;
  frame.callsign = call;
  frame.ssid = ssid;
  frame.grid6 = loc;
  frame.power_dbm = dbm;
  frame.seq = (uint8_t)(seq & 0x07u);
  frame.schema = OHFD_SCHEMA_BEACON;
  frame.payload38 = p38;

  return ohfd_encode_symbols(&frame, tier, symbols);
}

int JTEncode::ohfd30_encode(const char * call, const char * loc, int8_t dbm, uint8_t * symbols,
                            uint8_t ssid, uint8_t seq, uint8_t caps, const char * tag)
{
  return ohfd_beacon_encode(call, loc, dbm, OHFD_TIER_30, symbols, ssid, seq, caps, tag);
}

int JTEncode::ohfd60_encode(const char * call, const char * loc, int8_t dbm, uint8_t * symbols,
                            uint8_t ssid, uint8_t seq, uint8_t caps, const char * tag)
{
  return ohfd_beacon_encode(call, loc, dbm, OHFD_TIER_60, symbols, ssid, seq, caps, tag);
}

int JTEncode::ohfd120_encode(const char * call, const char * loc, int8_t dbm, uint8_t * symbols,
                             uint8_t ssid, uint8_t seq, uint8_t caps, const char * tag)
{
  return ohfd_beacon_encode(call, loc, dbm, OHFD_TIER_120, symbols, ssid, seq, caps, tag);
}

/*
 * latlon_to_grid(float lat, float lon, char* ret_grid)
 *
 * Takes a station latitude and longitude provided in decimal degrees format and
 * returns a string with the 6-digit Maidenhead grid designator.
 *
 * lat - Latitude in decimal degrees format.
 * lon - Longitude in decimal degrees format.
 * ret_grid - Derived Maidenhead grid square. A pointer to a character array of
 *   at least 7 bytes must be provided here for the function return value.
 *
 */
void JTEncode::latlon_to_grid(float lat, float lon, char* ret_grid)
{
  char grid[7];
  memset(grid, 0, 7);

  // Bounds checks
  if(lat < -90.0) {
    lat = -90.0;
  }
  if(lat > 90.0) {
    lat = 90.0;
  }
  if(lon < -180.0) {
    lon = -180.0;
  }
  if(lon > 180.0) {
    lon = 180.0;
  }

  // Normalize lat and lon
  lon += 180.0;
  lat += 90.0;

  // Derive first coordinate pair
  grid[0] = (char)((uint8_t)(lon / 20) + 'A');
  grid[1] = (char)((uint8_t)(lat / 10) + 'A');

  // Derive second coordinate pair
  lon = lon - ((uint8_t)(lon / 20) * 20);
  lat = lat - ((uint8_t)(lat / 10) * 10);
  grid[2] = (char)((uint8_t)(lon / 2) + '0');
  grid[3] = (char)((uint8_t)(lat) + '0');

  // Derive third coordinate pair
  lon = lon - ((uint8_t)(lon / 2) * 2);
  lat = lat - ((uint8_t)(lat));
  grid[4] = (char)((uint8_t)(lon * 12) + 'a');
  grid[5] = (char)((uint8_t)(lat * 24) + 'a');

  strncpy(ret_grid, grid, 6);
  ret_grid[6] = 0;
}

/* Private Class Members */

uint8_t JTEncode::jt_code(char c)
{
  // Validate the input then return the proper integer code.
  // Return 255 as an error code if the char is not allowed.

  if(isdigit(c))
  {
    return (uint8_t)(c - 48);
  }
  else if(c >= 'A' && c <= 'Z')
  {
    return (uint8_t)(c - 55);
  }
  else if(c == ' ')
  {
    return 36;
  }
  else if(c == '+')
  {
    return 37;
  }
  else if(c == '-')
  {
    return 38;
  }
  else if(c == '.')
  {
    return 39;
  }
  else if(c == '/')
  {
    return 40;
  }
  else if(c == '?')
  {
    return 41;
  }
  else
  {
    return 255;
  }
}

uint8_t JTEncode::ft_code(char c)
{
	/* Validate the input then return the proper integer code */
	// Return 255 as an error code if the char is not allowed

	if(isdigit(c))
	{
		return (uint8_t)(c) - 47;
	}
	else if(c >= 'A' && c <= 'Z')
	{
		return (uint8_t)(c) - 54;
	}
	else if(c == ' ')
	{
		return 0;
	}
  else if(c == '+')
	{
		return 37;
	}
	else if(c == '-')
	{
		return 38;
	}
	else if(c == '.')
	{
		return 39;
	}
	else if(c == '/')
	{
		return 40;
	}
	else if(c == '?')
	{
		return 41;
	}
	else
	{
		return 255;
	}
}

uint8_t JTEncode::wspr_code(char c)
{
  // Validate the input then return the proper integer code.
  // Change character to a space if the char is not allowed.

  if(isdigit(c))
	{
		return (uint8_t)(c - 48);
	}
	else if(c == ' ')
	{
		return 36;
	}
	else if(c >= 'A' && c <= 'Z')
	{
		return (uint8_t)(c - 55);
	}
	else
	{
		return 36;
	}
}

uint8_t JTEncode::gray_code(uint8_t c)
{
  return (c >> 1) ^ c;
}

int8_t JTEncode::hex2int(char ch)
{
    if (ch >= '0' && ch <= '9')
        return ch - '0';
    if (ch >= 'A' && ch <= 'F')
        return ch - 'A' + 10;
    if (ch >= 'a' && ch <= 'f')
        return ch - 'a' + 10;
    return -1;
}

void JTEncode::jt_message_prep(char * message)
{
  uint8_t i;

  // Pad the message with trailing spaces
  uint8_t len = strlen(message);
  
  for(i = len; i < 13; i++)
  {
    message[i] = ' ';
  }

  // Convert all chars to uppercase
  for(i = 0; i < 13; i++)
  {
    if(islower(message[i]))
    {
      message[i] = toupper(message[i]);
    }
  }
}

void JTEncode::ft_message_prep(char * message)
{
  uint8_t i;
  char temp_msg[14];

  snprintf(temp_msg, sizeof(temp_msg), "%13.13s", message);

  // Convert all chars to uppercase
  for(i = 0; i < 13; i++)
  {
    if(islower(temp_msg[i]))
    {
      temp_msg[i] = toupper(temp_msg[i]);
    }
  }

  strncpy(message, temp_msg, 18);
		message[18] = 0;
}

void JTEncode::wspr_message_prep(char * call, char * loc, int8_t dbm)
{
  // Work on local copies so the caller's buffers are never modified
  char call_[13];
  char loc_[7];
  memset(call_, 0, sizeof(call_));
  memset(loc_, 0, sizeof(loc_));
  strncpy(call_, call, sizeof(call_) - 1);
  strncpy(loc_, loc, sizeof(loc_) - 1);
  call = call_;
  loc = loc_;

  // Callsign validation and padding
  // -------------------------------
	
	// Ensure that the only allowed characters are digits, uppercase letters, slash, and angle brackets
	uint8_t i;
  for(i = 0; i < 12; i++)
	{
		if(call[i] != '/' && call[i] != '<' && call[i] != '>')
		{
			call[i] = toupper(call[i]);
			if(!(isdigit(call[i]) || isupper(call[i])))
			{
				call[i] = ' ';
			}
		}
	}
  call[12] = 0;

  memset(callsign, 0, sizeof(callsign));
  strncpy(callsign, call, sizeof(callsign) - 1);

	// Grid locator validation
  if(strlen(loc) == 4 || strlen(loc) == 6)
	{
		for(i = 0; i <= 1; i++)
		{
			loc[i] = toupper(loc[i]);
			if((loc[i] < 'A' || loc[i] > 'R'))
			{
				strncpy(loc, "AA00AA", 7);
			}
		}
		for(i = 2; i <= 3; i++)
		{
			if(!(isdigit(loc[i])))
			{
				strncpy(loc, "AA00AA", 7);
			}
		}
	}
	else
	{
		strncpy(loc, "AA00AA", 7);
	}

	if(strlen(loc) == 6)
	{
		for(i = 4; i <= 5; i++)
		{
			loc[i] = toupper(loc[i]);
			if((loc[i] < 'A' || loc[i] > 'X'))
			{
				strncpy(loc, "AA00AA", 7);
			}
		}
	}

  memset(locator, 0, sizeof(locator));
  strncpy(locator, loc, sizeof(locator) - 1);

	// Power level normalization
	// WSJT-X clamps to 0..60 and maps invalid powers with the `nu` table.
	if(dbm < 0)
	{
		dbm = 0;
	}
	if(dbm > 60)
	{
		dbm = 60;
	}
	static const int8_t nu[10] = {0, -1, 1, 0, -1, 2, 1, 0, -1, 1};
	power = dbm + nu[dbm % 10];
}

void JTEncode::jt65_bit_packing(char * message, uint8_t * c)
{
#ifdef JTENCODE_FULL_PACKMSG
  // Full path — faithful port of WSJT-X packmsg. JT65 uses the 12 6-bit
  // data bytes directly (no entail — RS encodes dat[0..11]).
  uint8_t dat[12];
  int itype = 6;
  UpstreamPackmsg::upstream_packmsg(message, dat, itype);
  memcpy(c, dat, 12);
#else
  uint32_t n1, n2, n3;

  // Find the N values
  n1 = jt_code(message[0]);
  n1 = n1 * 42 + jt_code(message[1]);
  n1 = n1 * 42 + jt_code(message[2]);
  n1 = n1 * 42 + jt_code(message[3]);
  n1 = n1 * 42 + jt_code(message[4]);

  n2 = jt_code(message[5]);
  n2 = n2 * 42 + jt_code(message[6]);
  n2 = n2 * 42 + jt_code(message[7]);
  n2 = n2 * 42 + jt_code(message[8]);
  n2 = n2 * 42 + jt_code(message[9]);

  n3 = jt_code(message[10]);
  n3 = n3 * 42 + jt_code(message[11]);
  n3 = n3 * 42 + jt_code(message[12]);

  // Pack bits 15 and 16 of N3 into N1 and N2,
  // then mask reset of N3 bits
  n1 = (n1 << 1) + ((n3 >> 15) & 1);
  n2 = (n2 << 1) + ((n3 >> 16) & 1);
  n3 = n3 & 0x7fff;

  // Set the freeform message flag
  n3 += 32768;

  c[0] = (n1 >> 22) & 0x003f;
  c[1] = (n1 >> 16) & 0x003f;
  c[2] = (n1 >> 10) & 0x003f;
  c[3] = (n1 >> 4) & 0x003f;
  c[4] = ((n1 & 0x000f) << 2) + ((n2 >> 26) & 0x0003);
  c[5] = (n2 >> 20) & 0x003f;
  c[6] = (n2 >> 14) & 0x003f;
  c[7] = (n2 >> 8) & 0x003f;
  c[8] = (n2 >> 2) & 0x003f;
  c[9] = ((n2 & 0x0003) << 4) + ((n3 >> 12) & 0x000f);
  c[10] = (n3 >> 6) & 0x003f;
  c[11] = n3 & 0x003f;
#endif
}

void JTEncode::jt9_bit_packing(char * message, uint8_t * c)
{
#ifdef JTENCODE_FULL_PACKMSG
  // Full path — faithful port of WSJT-X packmsg (type detection, callsign
  // packing, prefix/suffix handling, grid/report packing, freeform fallback).
  // Costs ~11 KB extra flash — only enable on devices with plenty of flash.
  uint8_t dat[12];
  int itype = 6;
  UpstreamPackmsg::upstream_packmsg(message, dat, itype);
  UpstreamPackmsg::upstream_entail(dat, c);
#else
  uint32_t n1, n2, n3;

  // Find the N values
  n1 = jt_code(message[0]);
  n1 = n1 * 42 + jt_code(message[1]);
  n1 = n1 * 42 + jt_code(message[2]);
  n1 = n1 * 42 + jt_code(message[3]);
  n1 = n1 * 42 + jt_code(message[4]);

  n2 = jt_code(message[5]);
  n2 = n2 * 42 + jt_code(message[6]);
  n2 = n2 * 42 + jt_code(message[7]);
  n2 = n2 * 42 + jt_code(message[8]);
  n2 = n2 * 42 + jt_code(message[9]);

  n3 = jt_code(message[10]);
  n3 = n3 * 42 + jt_code(message[11]);
  n3 = n3 * 42 + jt_code(message[12]);

  // Pack bits 15 and 16 of N3 into N1 and N2,
  // then mask reset of N3 bits
  n1 = (n1 << 1) + ((n3 >> 15) & 1);
  n2 = (n2 << 1) + ((n3 >> 16) & 1);
  n3 = n3 & 0x7fff;

  // Set the freeform message flag
  n3 += 32768;

  // 71 message bits to pack, plus 1 bit flag for freeform message.
  // 31 zero bits appended to end.
  // N1 and N2 are 28 bits each, N3 is 16 bits
  // A little less work to start with the least-significant bits
  c[3] = (uint8_t)((n1 & 0x0f) << 4);
  n1 = n1 >> 4;
  c[2] = (uint8_t)(n1 & 0xff);
  n1 = n1 >> 8;
  c[1] = (uint8_t)(n1 & 0xff);
  n1 = n1 >> 8;
  c[0] = (uint8_t)(n1 & 0xff);

  c[6] = (uint8_t)(n2 & 0xff);
  n2 = n2 >> 8;
  c[5] = (uint8_t)(n2 & 0xff);
  n2 = n2 >> 8;
  c[4] = (uint8_t)(n2 & 0xff);
  n2 = n2 >> 8;
  c[3] |= (uint8_t)(n2 & 0x0f);

  c[8] = (uint8_t)(n3 & 0xff);
  n3 = n3 >> 8;
  c[7] = (uint8_t)(n3 & 0xff);

  c[9] = 0;
  c[10] = 0;
  c[11] = 0;
  c[12] = 0;
#endif
}

void JTEncode::wspr_bit_packing(uint8_t * c)
{
  uint32_t n, m;

  // Determine if type 1, 2 or 3 message
	char* slash_avail = strchr(callsign, (int)'/');
	if(callsign[0] == '<')
	{
		// Type 3 message
		char base_call[13];
    memset(base_call, 0, 13);
		uint32_t init_val = 146;
		char* bracket_avail = strchr(callsign, (int)'>');
		int call_len;
		if(bracket_avail != NULL)
		{
			call_len = (int)(bracket_avail - callsign - 1);
		}
		else
		{
			// Missing '>' - treat everything after '<' as the base call.
			call_len = (int)strlen(callsign) - 1;
		}
		// Clamp to the base_call buffer and keep nhash_ in bounds
		if(call_len > 12) call_len = 12;
		if(call_len < 0) call_len = 0;
		strncpy(base_call, callsign + 1, call_len);
		uint32_t hash = nhash_(base_call, &call_len, &init_val);
		hash &= 32767;

		// Convert 6 char grid square to "callsign" format for transmission
		// by putting the first character at the end
		char temp_loc = locator[0];
		locator[0] = locator[1];
		locator[1] = locator[2];
		locator[2] = locator[3];
		locator[3] = locator[4];
		locator[4] = locator[5];
		locator[5] = temp_loc;

		n = wspr_code(locator[0]);
		n = n * 36 + wspr_code(locator[1]);
		n = n * 10 + wspr_code(locator[2]);
		n = n * 27 + (wspr_code(locator[3]) - 10);
		n = n * 27 + (wspr_code(locator[4]) - 10);
		n = n * 27 + (wspr_code(locator[5]) - 10);

		m = (hash * 128) - (power + 1) + 64;
	}
	else if(slash_avail == (void *)0)
	{
		// Type 1 message
		pad_callsign(callsign);
		n = wspr_code(callsign[0]);
		n = n * 36 + wspr_code(callsign[1]);
		n = n * 10 + wspr_code(callsign[2]);
		n = n * 27 + (wspr_code(callsign[3]) - 10);
		n = n * 27 + (wspr_code(callsign[4]) - 10);
		n = n * 27 + (wspr_code(callsign[5]) - 10);
		
		m = ((179 - 10 * (locator[0] - 'A') - (locator[2] - '0')) * 180) + 
			(10 * (locator[1] - 'A')) + (locator[3] - '0');
		m = (m * 128) + power + 64;
	}
	else if(slash_avail)
	{
		// Type 2 message
		int slash_pos = slash_avail - callsign;
    uint8_t i;

		// Determine prefix or suffix
		if((slash_pos + 2 < (int)sizeof(callsign)) && (callsign[slash_pos + 2] == ' ' || callsign[slash_pos + 2] == 0))
		{
			// Single character suffix
			char base_call[7];
      memset(base_call, 0, 7);
			int base_len = slash_pos < 6 ? slash_pos : 6;
			strncpy(base_call, callsign, base_len);
			for(i = 0; i < 7; i++)
			{
				base_call[i] = toupper(base_call[i]);
				if(!(isdigit(base_call[i]) || isupper(base_call[i])))
				{
					base_call[i] = ' ';
				}
			}
			pad_callsign(base_call);

			n = wspr_code(base_call[0]);
			n = n * 36 + wspr_code(base_call[1]);
			n = n * 10 + wspr_code(base_call[2]);
			n = n * 27 + (wspr_code(base_call[3]) - 10);
			n = n * 27 + (wspr_code(base_call[4]) - 10);
			n = n * 27 + (wspr_code(base_call[5]) - 10);

			char x = callsign[slash_pos + 1];
			if(x >= 48 && x <= 57)
			{
				x -= 48;
			}
			else if(x >= 65 && x <= 90)
			{
				x -= 55;
			}
			else
			{
				x = 38;
			}

			m = 60000 - 32768 + x;

			m = (m * 128) + power + 2 + 64;
		}
		else if((slash_pos + 3 < (int)sizeof(callsign)) && (callsign[slash_pos + 3] == ' ' || callsign[slash_pos + 3] == 0))
		{
			// Two-digit numerical suffix
			char base_call[7];
      memset(base_call, 0, 7);
			int base_len = slash_pos < 6 ? slash_pos : 6;
			strncpy(base_call, callsign, base_len);
			for(i = 0; i < 6; i++)
			{
				base_call[i] = toupper(base_call[i]);
				if(!(isdigit(base_call[i]) || isupper(base_call[i])))
				{
					base_call[i] = ' ';
				}
			}
			pad_callsign(base_call);

			n = wspr_code(base_call[0]);
			n = n * 36 + wspr_code(base_call[1]);
			n = n * 10 + wspr_code(base_call[2]);
			n = n * 27 + (wspr_code(base_call[3]) - 10);
			n = n * 27 + (wspr_code(base_call[4]) - 10);
			n = n * 27 + (wspr_code(base_call[5]) - 10);

			// TODO: needs validation of digit
			m = 10 * (callsign[slash_pos + 1] - 48) + callsign[slash_pos + 2] - 48;
			m = 60000 + 26 + m;
			m = (m * 128) + power + 2 + 64;
		}
		else
		{
			// Prefix
			char prefix[4];
			char base_call[7];
      memset(base_call, 0, 7);
			int prefix_len = slash_pos < 3 ? slash_pos : 3;
      // Right align the prefix into the 3-character field (pad with spaces)
      memset(prefix, ' ', 3);
      for(int k = 0; k < prefix_len; k++)
      {
        prefix[3 - prefix_len + k] = callsign[k];
      }
      prefix[3] = 0;
			strncpy(base_call, callsign + slash_pos + 1, 6);

			for(uint8_t i = 0; i < 6; i++)
			{
				base_call[i] = toupper(base_call[i]);
				if(!(isdigit(base_call[i]) || isupper(base_call[i])))
				{
					base_call[i] = ' ';
				}
			}
			pad_callsign(base_call);

			n = wspr_code(base_call[0]);
			n = n * 36 + wspr_code(base_call[1]);
			n = n * 10 + wspr_code(base_call[2]);
			n = n * 27 + (wspr_code(base_call[3]) - 10);
			n = n * 27 + (wspr_code(base_call[4]) - 10);
			n = n * 27 + (wspr_code(base_call[5]) - 10);

			m = 0;
			for(uint8_t i = 0; i < 3; ++i)
			{
				m = 37 * m + wspr_code(prefix[i]);
			}

			if(m >= 32768)
			{
				m -= 32768;
				m = (m * 128) + power + 2 + 64;
			}
			else
			{
				m = (m * 128) + power + 1 + 64;
			}
		}
	}

  // Callsign is 28 bits, locator/power is 22 bits.
	// A little less work to start with the least-significant bits
	c[3] = (uint8_t)((n & 0x0f) << 4);
	n = n >> 4;
	c[2] = (uint8_t)(n & 0xff);
	n = n >> 8;
	c[1] = (uint8_t)(n & 0xff);
	n = n >> 8;
	c[0] = (uint8_t)(n & 0xff);

	c[6] = (uint8_t)((m & 0x03) << 6);
	m = m >> 2;
	c[5] = (uint8_t)(m & 0xff);
	m = m >> 8;
	c[4] = (uint8_t)(m & 0xff);
	m = m >> 8;
	c[3] |= (uint8_t)(m & 0x0f);
	c[7] = 0;
	c[8] = 0;
	c[9] = 0;
	c[10] = 0;
}

void JTEncode::ft8_bit_packing(char* message, uint8_t* codeword)
{
#ifdef JTENCODE_FULL_PACKMSG
    // Full path — faithful port of WSJT-X pack77 (Type 1/2 standard messages,
    // 0.5 telemetry, 0.0 free text). Costs ~8 KB extra flash.
    UpstreamPack77::upstream_pack77(message, codeword);
    return;
#endif

    // Just encoding type 0 free text and type 0.5 telemetry for now

	// The bit packing algorithm is:
	// sum(message(pos) * 42^pos)

	uint8_t i3 = 0;
	uint8_t n3 = 0;
	uint8_t qa[10];
	uint8_t qb[10];
	char c18[19];
	char temp_msg[19];
	memset(qa, 0, 10);
	memset(qb, 0, 10);

	uint8_t i, j, x, i0 = 0;
	uint32_t ireg = 0;

	// See if this is a telemetry message.
	// Per WSJT-X pack77: telemetry is only considered for a single-word
	// message that does not begin with CQ/DE/QRZ and has at least 18
	// characters (18 hex digits — no more than 18 are used).
	bool telem = false;
	{
		const char *space = strchr(message, ' ');
		bool cq_prefix = (strncmp(message, "CQ ", 3) == 0) ||
		                (strncmp(message, "DE ", 3) == 0) ||
		                (strncmp(message, "QRZ ", 4) == 0);
		int len = (int)strlen(message);
		if (!space && !cq_prefix && len >= 18) {
			bool all_hex = true;
			for (int i2 = 0; i2 < 18; i2++) {
				if (hex2int(message[i2]) == -1) { all_hex = false; break; }
			}
			if (all_hex) {
				// First 6-char group must be < 2**23 (WSJT-X rejects larger)
				int ntel1 = 0;
				for (int i2 = 0; i2 < 6; i2++) ntel1 = ntel1 * 16 + hex2int(message[i2]);
				if (ntel1 < (1 << 23)) telem = true;
			}
		}
	}

	// If telemetry
	if(telem)
	{
		// Get the first 18 hex digits
		for(i = 0; i < strlen(message); ++i)
		{
			i0 = i;
			if(message[i] == ' ')
			{
				--i0;
				break;
			}
		}

		memset(c18, 0, 19);
		memmove(c18, message, i0 + 1);
		snprintf(temp_msg, sizeof(temp_msg), "%18.18s", c18);

		// Convert all chars to uppercase
	    for(i = 0; i < strlen(temp_msg); i++)
	    {
	      if(islower(temp_msg[i]))
	      {
	        temp_msg[i] = toupper(temp_msg[i]);
	      }
	    }
		strncpy(message, temp_msg, 18);
		message[18] = 0;


		uint8_t temp_int;
		temp_int = message[0] == ' ' ? 0 : hex2int(message[0]);
		for(i = 1; i < 4; ++i)
		{
			codeword[i - 1] = (((temp_int << i) & 0x8) >> 3) & 1;
		}
		temp_int = message[1] == ' ' ? 0 : hex2int(message[1]);
		for(i = 0; i < 4; ++i)
		{
			codeword[i + 3] = (((temp_int << i) & 0x8) >> 3) & 1;
		}
		for(i = 0; i < 8; ++i)
		{
			if(message[2 * i + 2] == ' ')
			{
				temp_int = 0;
			}
			else
			{
				temp_int = hex2int(message[2 * i + 2]);
			}
			for(j = 0; j < 4; ++j)
			{
				codeword[(i + 1) * 8 + j - 1] = (((temp_int << j) & 0x8) >> 3) & 1;
			}
			if(message[2 * i + 3] == ' ')
			{
				temp_int = 0;
			}
			else
			{
				temp_int = hex2int(message[2 * i + 3]);
			}
			for(j = 0; j < 4; ++j)
			{
				codeword[(i + 1) * 8 + j + 3] = (((temp_int << j) & 0x8) >> 3) & 1;
			}
		}

		i3 = 0;
		n3 = 5;
	}
	else
	{
		ft_message_prep(message);

		for(i = 0; i < 13; ++i)
		{
			x = ft_code(message[i]);
			if (x == 255) x = 0;  // match packtext77: unknown character -> blank

			// mult
			ireg = 0;
			for(j = 0; j < 9; ++j)
			{
				ireg = (uint8_t)qa[j] * 42 + (uint8_t)((ireg >> 8) & 0xff);
				qb[j] = (uint8_t)(ireg & 0xff);
			}
			qb[9] = (uint8_t)((ireg >> 8) & 0xff);

			// add
			ireg = x << 8;
			for(j = 0; j < 9; ++j)
			{
				ireg = (uint8_t)qb[j] + (uint8_t)((ireg >> 8) & 0xff);
				qa[j] = (uint8_t)(ireg & 0xff);
			}
			qa[9] = (uint8_t)((ireg >> 8) & 0xff);
		}

		// Format bits to output array
		for(i = 1; i < 8; ++i)
		{
			codeword[i - 1] = (((qa[8] << i) & 0x80) >> 7) & 1;
		}
		for(i = 0; i < 8; ++i)
		{
			for(j = 0; j < 8; ++j)
			{
				codeword[(i + 1) * 8 + j - 1] = (((qa[7 - i] << j) & 0x80) >> 7) & 1;
			}
		}
	}

	// Write the message type bits at the end of the array
	for(i = 0; i < 3; ++i)
	{
		codeword[i + 71] = (n3 >> i) & 1;
	}
	for(i = 0; i < 3; ++i)
	{
		codeword[i + 74] = (i3 >> i) & 1;
	}
}

void JTEncode::jt65_interleave(uint8_t * s)
{
  uint8_t i, j;
  uint8_t d[JT65_ENCODE_COUNT];

  // Interleave
  for(i = 0; i < 9; i++)
  {
    for(j = 0; j < 7; j++)
    {
      d[(j * 9) + i] = s[(i * 7) + j];
    }
  }

  memcpy(s, d, JT65_ENCODE_COUNT);
}

void JTEncode::jt9_interleave(uint8_t * s)
{
  uint8_t i, j;
  uint8_t d[JT9_BIT_COUNT];

  // Do the interleave
  for(i = 0; i < JT9_BIT_COUNT; i++)
  {
    //#if defined(__AVR_ATmega328P__) || defined(__AVR_ATmega168__) || defined(__AVR_ATmega32U4__) || defined(__AVR_ATmega16U4__)
    #if defined(__arm__)
    d[jt9i[i]] = s[i];
    #else
    j = pgm_read_byte(&jt9i[i]);
    d[j] = s[i];
    #endif
  }

  memcpy(s, d, JT9_BIT_COUNT);
}

void JTEncode::wspr_interleave(uint8_t * s)
{
  uint8_t d[WSPR_BIT_COUNT];
	uint8_t rev, index_temp, i, j, k;

	i = 0;

	for(j = 0; j < 255; j++)
	{
		// Bit reverse the index
		index_temp = j;
		rev = 0;

		for(k = 0; k < 8; k++)
		{
			if(index_temp & 0x01)
			{
				rev = rev | (1 << (7 - k));
			}
			index_temp = index_temp >> 1;
		}

		if(rev < WSPR_BIT_COUNT)
		{
			d[rev] = s[i];
			i++;
		}

		if(i >= WSPR_BIT_COUNT)
		{
			break;
		}
	}

  memcpy(s, d, WSPR_BIT_COUNT);
}

void JTEncode::jt9_packbits(uint8_t * d, uint8_t * a)
{
  uint8_t i, k;
  k = 0;
  memset(a, 0, JT9_ENCODE_COUNT);

  for(i = 0; i < JT9_ENCODE_COUNT; i++)
  {
    // 69 symbols x 3 bits = 207 bits, but only JT9_BIT_COUNT (206)
    // bits are available; the final symbol's MSB is zero-padded.
    if(k < JT9_BIT_COUNT) a[i] = (d[k] & 1) << 2;
    k++;

    if(k < JT9_BIT_COUNT) a[i] |= ((d[k] & 1) << 1);
    k++;

    if(k < JT9_BIT_COUNT) a[i] |= (d[k] & 1);
    k++;
  }
}

void JTEncode::jt_gray_code(uint8_t * g, uint8_t symbol_count)
{
  uint8_t i;

  for(i = 0; i < symbol_count; i++)
  {
    g[i] = gray_code(g[i]);
  }
}

void JTEncode::ft8_encode(uint8_t* codeword, uint8_t* symbols)
{
	const uint8_t FT8_N = 174;
	const uint8_t FT8_K = 91;
	const uint8_t FT8_M = FT8_N - FT8_K;

	uint8_t tempchar[FT8_K];
	uint8_t message91[FT8_K];
	uint8_t pchecks[FT8_M];
	uint8_t i1_msg_bytes[12];
	uint8_t i, j;
	uint16_t ncrc14;

	crc_t crc;
	crc_cfg_t crc_cfg;
	crc_cfg.reflect_in = 0;
	crc_cfg.xor_in = 0;
	crc_cfg.reflect_out = 0;
	crc_cfg.xor_out = 0;
	crc = crc_init(&crc_cfg);

	// Add 14-bit CRC to form 91-bit message
	memset(tempchar, 0, 91);
	memcpy(tempchar, codeword, 77);
	tempchar[77] = 0;
	tempchar[78] = 0;
	tempchar[79] = 0;
	memset(i1_msg_bytes, 0, 12);
	for(i = 0; i < 10; ++i)
	{
		for(j = 0; j < 8; ++j)
		{
			i1_msg_bytes[i] <<= 1;
			i1_msg_bytes[i] |= tempchar[i * 8 + j];
		}
	}

	// CRC-14 (poly 0x2757) as WSJT-X computes it: boost::augmented_crc over
	// the 96-bit buffer (77 payload bits + 19 zero bits), which equals a
	// plain CRC of the first 82 bits (ft8_lib ftx_compute_crc(msg, 82)).
	//
	// crc_update() is the pycrc bit-by-bit algorithm: it shifts the data
	// bits straight into the register with no implicit zero augmentation,
	// so running it over the zero-padded buffer already IS the augmented
	// CRC. Do NOT call crc_finalize() here: it shifts 14 more zero bits
	// through the register and yields a CRC that WSJT-X rejects, so every
	// FT8/FT4 frame fails to decode.
	ncrc14 = crc_update(&crc_cfg, crc, (unsigned char *)i1_msg_bytes, 12);

	for(i = 0; i < 14; ++i)
	{
		if((((ncrc14 << (i + 2)) & 0x8000) >> 15) & 1)
		{
			tempchar[i + 77] = 1;
		}
		else
		{
			tempchar[i + 77] = 0;
		}
	}
	memcpy(message91, tempchar, 91);

	for(i = 0; i < FT8_M; ++i)
	{
		uint32_t nsum = 0;
		for(j = 0; j < FT8_K; ++j)
		{
      #if defined(__arm__)
      uint8_t bits = generator_bits[i][j / 8];
      #else
      uint8_t bits = pgm_read_byte(&(generator_bits[i][j / 8]));
      #endif
			bits <<= (j % 8);
			bits &= 0x80;
			bits >>= 7;
			bits &= 1;
			nsum += (message91[j] * bits);
		}
		pchecks[i] = nsum % 2;
	}

	memcpy(symbols, message91, FT8_K);
	memcpy(symbols + FT8_K, pchecks, FT8_M);
}

void JTEncode::jt65_merge_sync_vector(uint8_t * g, uint8_t * symbols)
{
  uint8_t i, j = 0;
  static const uint8_t sync_vector[JT65_SYMBOL_COUNT] PROGMEM =
  {1, 0, 0, 1, 1, 0, 0, 0, 1, 1, 1, 1, 1, 1, 0, 1, 0, 1, 0, 0,
   0, 1, 0, 1, 1, 0, 0, 1, 0, 0, 0, 1, 1, 1, 0, 0, 1, 1, 1, 1,
   0, 1, 1, 0, 1, 1, 1, 1, 0, 0, 0, 1, 1, 0, 1, 0, 1, 0, 1, 1,
   0, 0, 1, 1, 0, 1, 0, 1, 0, 1, 0, 0, 1, 0, 0, 0, 0, 0, 0, 1,
   1, 0, 0, 0, 0, 0, 0, 0, 1, 1, 0, 1, 0, 0, 1, 0, 1, 1, 0, 1,
   0, 1, 0, 1, 0, 0, 1, 1, 0, 0, 1, 0, 0, 1, 0, 0, 0, 0, 1, 1,
   1, 1, 1, 1, 1, 1};

  for(i = 0; i < JT65_SYMBOL_COUNT; i++)
  {
    if(pgm_read_byte(&sync_vector[i]))
    {
      symbols[i] = 0;
    }
    else
    {
      symbols[i] = g[j] + 2;
      j++;
    }
  }
}

void JTEncode::jt9_merge_sync_vector(uint8_t * g, uint8_t * symbols)
{
  uint8_t i, j = 0;
  static const uint8_t sync_vector[JT9_SYMBOL_COUNT] PROGMEM =
  {1, 1, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0,
   0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 1, 0, 0, 0, 0, 0,
   0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 0, 0, 1, 0, 0, 0, 0, 1,
   0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0,
   0, 0, 1, 0, 1};

  for(i = 0; i < JT9_SYMBOL_COUNT; i++)
  {
    if(pgm_read_byte(&sync_vector[i]))
    {
      symbols[i] = 0;
    }
    else
    {
      symbols[i] = g[j] + 1;
      j++;
    }
  }
}

void JTEncode::jt4_merge_sync_vector(const char * message, uint8_t * g, uint8_t * symbols)
{
  // 207-entry sync vector (WSJT-X gen4: npr(2:) is the 206-bit stream used
  // for symbols 0..205; npr(1) is inert and kept as a leading element).
  static const uint8_t sync_vector[JT4_SYMBOL_COUNT + 1] PROGMEM =
	{	0, 0, 0, 0, 1, 1, 0, 0,
	0, 1, 1, 0, 1, 1, 0, 0,
	1, 0, 1, 0, 0, 0, 0, 0,
	0, 0, 1, 1, 0, 0, 0, 0,
	0, 0, 0, 0, 0, 0, 0, 0,
	1, 0, 1, 1, 0, 1, 1, 0,
	1, 0, 1, 1, 1, 1, 1, 0,
	1, 0, 0, 0, 1, 0, 0, 1,
	0, 0, 1, 1, 1, 1, 1, 0,
	0, 0, 1, 0, 1, 0, 0, 0,
	1, 1, 1, 1, 0, 1, 1, 0,
	0, 1, 0, 0, 0, 1, 1, 0,
	1, 0, 1, 0, 1, 0, 1, 0,
	1, 1, 1, 1, 1, 0, 1, 0,
	1, 0, 1, 1, 0, 1, 0, 1,
	0, 1, 1, 1, 0, 0, 1, 0,
	1, 1, 0, 1, 1, 1, 1, 0,
	0, 0, 0, 1, 1, 0, 1, 1,
	0, 0, 0, 1, 1, 1, 0, 1,
	1, 1, 0, 1, 1, 1, 0, 0,
	1, 0, 0, 0, 1, 1, 0, 1,
	1, 0, 0, 1, 0, 0, 0, 1,
	1, 1, 1, 1, 1, 0, 0, 1,
	1, 0, 0, 0, 0, 1, 1, 0,
	0, 0, 1, 0, 1, 1, 0, 1,
	1, 1, 1, 0, 1, 0, 1,};

  // Inverted sync for negative-report messages (WSJT-X gen4): a '-' at
  // 0-indexed position >= 8 (1-indexed >= 9, i.e. in the report field)
  // followed by one of '0'..'3' (the first digit of reports -01..-30).
  const char * dash = strchr(message, '-');
  int i1 = (dash == NULL) ? -1 : (int)(dash - message);
  bool invert = (i1 >= 8) && (i1 + 1 < 13) && (message[i1 + 1] >= '0' && message[i1 + 1] <= '3');

  uint8_t i;
  for(i = 0; i < JT4_BIT_COUNT; i++)
  {
    uint8_t sync = pgm_read_byte(&sync_vector[i + 1]);
    if(invert) sync = (uint8_t)(1 - sync);
    symbols[i] = (uint8_t)(sync + 2 * g[i]);
  }
}

void JTEncode::wspr_merge_sync_vector(uint8_t * g, uint8_t * symbols)
{
  uint8_t i;
  static const uint8_t sync_vector[WSPR_SYMBOL_COUNT] PROGMEM =
	{1, 1, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 1, 1, 1, 0, 0, 0, 1, 0, 0,
	 1, 0, 1, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 1, 0, 1, 0, 0,
	 0, 0, 0, 0, 1, 0, 1, 1, 0, 0, 1, 1, 0, 1, 0, 0, 0, 1, 1, 0, 1,
	 0, 0, 0, 0, 1, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 0, 1, 0, 0, 1, 0,
	 1, 1, 0, 0, 0, 1, 1, 0, 1, 0, 1, 0, 0, 0, 1, 0, 0, 0, 0, 0, 1,
	 0, 0, 1, 0, 0, 1, 1, 1, 0, 1, 1, 0, 0, 1, 1, 0, 1, 0, 0, 0, 1,
	 1, 1, 0, 0, 0, 0, 0, 1, 0, 1, 0, 0, 1, 1, 0, 0, 0, 0, 0, 0, 0,
	 1, 1, 0, 1, 0, 1, 1, 0, 0, 0, 1, 1, 0, 0, 0};

	for(i = 0; i < WSPR_SYMBOL_COUNT; i++)
	{
		symbols[i] = pgm_read_byte(&sync_vector[i]) + (2 * g[i]);
	}
}

void JTEncode::ft8_merge_sync_vector(uint8_t* symbols, uint8_t* output)
{
	static const uint8_t costas7x7[7] PROGMEM = {3, 1, 4, 0, 6, 5, 2};
	static const uint8_t graymap[8] PROGMEM = {0, 1, 3, 2, 5, 6, 4, 7};
	uint8_t i, j, k, idx;

	// Insert Costas sync arrays
	for(i = 0; i < 7; i++)
	{
		output[i] = pgm_read_byte(&costas7x7[i]);
		output[36 + i] = pgm_read_byte(&costas7x7[i]);
		output[FT8_SYMBOL_COUNT - 7 + i] = pgm_read_byte(&costas7x7[i]);
	}

	k = 6;
	for(j = 0; j < 58; ++j) // 58 data symbols
	{
		i = 3 * j;
		++k;
		if(j == 29)
		{
			k += 7;
		}
		idx = symbols[i] * 4 + symbols[i + 1] * 2 + symbols[i + 2];
		output[k] = pgm_read_byte(&graymap[idx]);
	}
}

void JTEncode::ft4_merge_sync_vector(uint8_t* symbols, uint8_t* output)
{
	// FT4 frame: r1 + s4 + d29 + s4 + d29 + s4 + d29 + s4 + r1 (105 symbols)
	// Ramp symbols (tone 0) at the start and end of the frame.
	static const uint8_t costasA[4] PROGMEM = {0, 1, 3, 2};
	static const uint8_t costasB[4] PROGMEM = {1, 0, 2, 3};
	static const uint8_t costasC[4] PROGMEM = {2, 3, 1, 0};
	static const uint8_t costasD[4] PROGMEM = {3, 2, 0, 1};
	static const uint8_t graymap[4] PROGMEM = {0, 1, 3, 2};
	uint8_t i, j, idx;

	// Ramp symbols (tone 0)
	output[0] = 0;
	output[FT4_SYMBOL_COUNT - 1] = 0;

	// Costas sync arrays (4 symbols each)
	for (i = 0; i < 4; ++i)
	{
		output[1 + i] = pgm_read_byte(&costasA[i]);
		output[34 + i] = pgm_read_byte(&costasB[i]);
		output[67 + i] = pgm_read_byte(&costasC[i]);
		output[100 + i] = pgm_read_byte(&costasD[i]);
	}

	// 87 data symbols: 2 bits each, Gray-mapped to tones {0,1,2,3}
	// bits 00->tone 0, 01->tone 1, 11->tone 2, 10->tone 3
	for (j = 0; j < 87; ++j)
	{
		idx = symbols[2 * j + 1] + 2 * symbols[2 * j];
		int pos;
		if (j < 29)
			pos = 5 + j;
		else if (j < 58)
			pos = 38 + (j - 29);
		else
			pos = 71 + (j - 58);
		output[pos] = pgm_read_byte(&graymap[idx]);
	}
}

void JTEncode::convolve(uint8_t * c, uint8_t * s, uint8_t message_size, uint8_t bit_size)
{
  uint32_t reg_0 = 0;
  uint32_t reg_1 = 0;
  uint32_t reg_temp = 0;
  uint8_t input_bit, parity_bit;
  uint8_t bit_count = 0;
  uint8_t i, j, k;

  for(i = 0; i < message_size; i++)
  {
    for(j = 0; j < 8; j++)
    {
      // Set input bit according the MSB of current element
      input_bit = (((c[i] << j) & 0x80) == 0x80) ? 1 : 0;

      // Shift both registers and put in the new input bit
      reg_0 = reg_0 << 1;
      reg_1 = reg_1 << 1;
      reg_0 |= (uint32_t)input_bit;
      reg_1 |= (uint32_t)input_bit;

      // AND Register 0 with feedback taps, calculate parity
      reg_temp = reg_0 & 0xf2d05351;
      parity_bit = 0;
      for(k = 0; k < 32; k++)
      {
        parity_bit = parity_bit ^ (reg_temp & 0x01);
        reg_temp = reg_temp >> 1;
      }
      s[bit_count] = parity_bit;
      bit_count++;

      // AND Register 1 with feedback taps, calculate parity
      reg_temp = reg_1 & 0xe4613c47;
      parity_bit = 0;
      for(k = 0; k < 32; k++)
      {
        parity_bit = parity_bit ^ (reg_temp & 0x01);
        reg_temp = reg_temp >> 1;
      }
      s[bit_count] = parity_bit;
      bit_count++;
      if(bit_count >= bit_size)
      {
        break;
      }
    }
  }
}

void JTEncode::rs_encode(uint8_t * data, uint8_t * symbols)
{
  // Adapted from wrapkarn.c in the WSJT-X source code
  uint8_t dat1[12];
  uint8_t b[51];
  uint8_t sym[JT65_ENCODE_COUNT];
  uint8_t i;

  // The RS codec failed to initialize (e.g. allocation failure). Do not
  // dereference the null codec; emit a deterministic zero table instead.
  if(rs_inst == NULL)
  {
    memset(symbols, 0, JT65_ENCODE_COUNT);
    return;
  }

  // Reverse data order for the Karn codec.
  for(i = 0; i < 12; i++)
  {
    dat1[i] = data[11 - i];
  }

  // Compute the parity symbols
  encode_rs_int(rs_inst, dat1, b);

  // Move parity symbols and data into symbols array, in reverse order.
  for (i = 0; i < 51; i++)
  {
    sym[50 - i] = b[i];
  }

  for (i = 0; i < 12; i++)
  {
    sym[i + 51] = dat1[11 - i];
  }

  memcpy(symbols, sym, JT65_ENCODE_COUNT);
}

uint8_t JTEncode::crc8(const char * text)
{
  uint8_t crc = '\0';
  uint8_t ch;

  size_t i;
  for(i = 0; i < strlen(text); i++)
  {
    ch = text[i];
    //#if defined(__AVR_ATmega328P__) || defined(__AVR_ATmega168__) || defined(__AVR_ATmega32U4__) || defined(__AVR_ATmega16U4__)
    #if defined(__arm__)
    crc = crc8_table[(crc) ^ ch];
    #else
    crc = pgm_read_byte(&(crc8_table[(crc) ^ ch]));
    #endif
    crc &= 0xFF;
  }

  return crc;
}

void JTEncode::pad_callsign(char * call)
{
	// If only the 2nd character is a digit, then pad with a space.
	// If this happens, then the callsign will be truncated if it is
	// longer than 6 characters.
	if(isdigit(call[1]) && isupper(call[2]))
	{
		// memmove(call + 1, call, 6);
    call[5] = call[4];
    call[4] = call[3];
    call[3] = call[2];
    call[2] = call[1];
    call[1] = call[0];
		call[0] = ' ';
	}

	// Now the 3rd charcter in the callsign must be a digit
	// if(call[2] < '0' || call[2] > '9')
	// {
	// 	// return 1;
	// }
}