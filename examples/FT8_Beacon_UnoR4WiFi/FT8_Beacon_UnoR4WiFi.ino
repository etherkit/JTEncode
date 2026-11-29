// ============================================================================
// FT8 Beacon for Arduino Uno R4 WiFi
// ----------------------------------------------------------------------------
// Sanitized example: transmits a fixed FT8 message on a scheduled UTC
// interval using the Uno R4 WiFi's ESP32-S3 module for NTP time sync (no
// GPS needed). Edit the configuration block below with your own callsign,
// grid, and transmit schedule, and create "arduino_secrets.h" for WiFi
// credentials (see the note in that block).
//
// Hardware:
//   - Arduino Uno R4 WiFi (Renesas RA4M1 + ESP32-S3 WiFi)
//   - Si5351A clock generator (Etherkit Si5351A Breakout) wired over I2C
//   - A 25 MHz crystal (or 27 MHz) on the Si5351
//
// Libraries (install via Arduino Library Manager):
//   - Etherkit Si5351Arduino (si5351.h)
//   - Etherkit JTEncode (JTEncode.h)
//
// Wiring:
//   Si5351  -> Uno R4 WiFi
//   VIN     -> 5V (or 3.3V per your Si5351 breakout)
//   GND     -> GND
//   SDA     -> A4 (Qwiic SDA)
//   SCL     -> A5 (Qwiic SCL)
//   The Si5351 output is fed to your transmitter (e.g. via a buffer/driver).
//
// Timing (FT8, per the WSJT-X FT8 specification):
//   FT8 uses 15-second T/R cycles synchronized to UTC. Each transmission
//   lasts 79 symbols x 160 ms = 12.64 s and starts half a second into the
//   slot (slots start at :00, :15, :30, :45). This sketch transmits once
//   every TX_INTERVAL seconds, aligned to the slot grid (TX_INTERVAL must
//   be a multiple of 15). Keep the clock within ~1 s of UTC — NTP re-syncs
//   every 60 s and after any WiFi drop.
//
// Message format:
//   The sketch transmits a different message on each pass through the schedule,
//   cycling through the table in the configuration block. This lets you
//   verify decoding of every encoding type in turn.
//
//   Compact path (default): Type 0 free text (max 13 chars) and Type 0.5
//   telemetry (max 18 hex chars).
//   Full path (JTENCODE_FULL_PACKMSG — see the README's "Message Encoding
//   Path" section): additionally Type 1 (standard callsign/grid/report) and
//   Type 2 (/P-style suffixes) messages.
//
//   To use the full path, define JTENCODE_FULL_PACKMSG in the sketch's build
//   flags (e.g. arduino-cli: --build-property
//   "build.extra_flags=-DJTENCODE_FULL_PACKMSG"). The sketch automatically
//   includes the Type 1/2 rows in the table when the macro is defined.
//
// Credentials:
//   Create a file "arduino_secrets.h" (next to this sketch) with:
//     #define SECRET_SSID "your-network-ssid"
//     #define SECRET_PASS "your-network-password"
//   See arduino_secrets.h.example in this directory. The file is git-ignored
//   by default; never commit it.
//
// Notes:
//   - The 20 m FT8 dial frequency is 14.074 MHz; the example defaults to
//     14.075 MHz (adjust BASE_FREQ_HZ to taste — FT8 is usually used in the
//     14.070-14.100 MHz region).
//   - FT8 uses 8 tones at 6.25 baud (tones separated by the symbol rate,
//     12000/1920 Hz). The Si5351 output is stepped per symbol.
//   - The carrier frequency (fc) is the lowest tone frequency, i.e. the
//     frequency transmitted during an interval with bn = 0. The tones
//     increase by 6.25 Hz per symbol index.
//   - The message is encoded once per slot (each message is different in the
//     rotation), so encoding cost is paid once per transmit, not once per run.
//
// Permission is hereby granted, free of charge, to any person obtaining a
// copy of this software and associated documentation files (the Software)
// to deal in the Software without restriction, including without limitation
// the rights to use, copy, modify, merge, publish, distribute, sublicense,
// and/or sell copies of the Software, and to permit persons to whom the
// Software is furnished to do so, subject to the following conditions:
//
// The above copyright notice and this permission notice shall be included
// in all copies or substantial portions of the Software.
//
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
// IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
// FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
// AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
// LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
// OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
// SOFTWARE.
// ============================================================================

#include <WiFiS3.h>
#include <si5351.h>
#include <JTEncode.h>
#include "Wire.h"

// Credentials — create "arduino_secrets.h" next to this sketch (see the
// arduino_secrets.h.example template in this directory). If the file is
// missing, placeholder credentials are used (the beacon will not connect,
// but the sketch still compiles).
#if __has_include("arduino_secrets.h")
  #include "arduino_secrets.h"
#else
  #warning "arduino_secrets.h not found; using placeholder credentials (see arduino_secrets.h.example)"
  #define SECRET_SSID "your-ssid"
  #define SECRET_PASS "your-password"
#endif

// ---- Configuration ------------------------------------------------------------
// Message rotation: the sketch transmits one entry per slot, cycling through
// the table. All messages are verified bit-exact against the WSJT-X Fortran
// reference (see the README's "Message Encoding Path" section).
#if defined(JTENCODE_FULL_PACKMSG)
// Full path: Type 0 free text, Type 0.5 telemetry, Type 1, Type 2.
#define MSG_COUNT 4
static const char *MSG_NAMES[MSG_COUNT] = {
  "Type 0 free text",
  "Type 0.5 telemetry",
  "Type 1 standard",
  "Type 2 /P suffix"
};
static const char *MSG_STRINGS[MSG_COUNT] = {
  "HELLO WORLD",               // free text (max 13 chars)
  "123456789ABCDEF012",        // telemetry (18 hex chars)
  "WA9XYZ KA1ABC R FN42",      // Type 1: standard callsign/grid/report
  "PA3XYZ/P GM4ABC/P R JO22"   // Type 2: /P-style suffixes
};
#else
// Compact path: Type 0 free text and Type 0.5 telemetry only.
#define MSG_COUNT 2
static const char *MSG_NAMES[MSG_COUNT] = {
  "Type 0 free text",
  "Type 0.5 telemetry"
};
static const char *MSG_STRINGS[MSG_COUNT] = {
  "HELLO WORLD",
  "123456789ABCDEF012"
};
#endif
// 20 m FT8 dial frequency (adjust as needed).
#define BASE_FREQ_HZ    14075000UL
// FT8 tone spacing: tones separated by the symbol rate (12000/1920 = 6.25 Hz).
#define TONE_SPACING    625        // 6.25 Hz per symbol (in 0.01 Hz units)
#define SYMBOL_DELAY    160        // ms per symbol (1920 samples @ 12000 S/s)
// FT8_SYMBOL_COUNT (79) comes from JTEncode.h
// Seconds between transmissions. Must be a multiple of 15 (the FT8 slot
// size) so the transmit instant lands on a slot boundary. 60 = once a minute.
#define TX_INTERVAL     60
#define LED_PIN         LED_BUILTIN

// NTP / time sync
#define NTP_PACKET_SIZE 48
#define NTP_PORT        123
#define SEVENTY_YEARS   2208988800UL  // seconds between 1900-01-01 and 1970-01-01
#define TIME_REFRESH    60000UL       // re-sync NTP every 60 seconds

// ---- Objects ------------------------------------------------------------------
Si5351 si5351;
JTEncode jtencode;

uint8_t tx_buffer[FT8_SYMBOL_COUNT];
// Index of the message currently being transmitted (rotates each slot)
uint8_t current_msg = 0;

// Last good NTP sync (epoch seconds) and the millis() at that moment
unsigned long last_sync_epoch = 0;
unsigned long last_sync_millis = 0;
bool time_valid = false;
bool si5351_ok = false;

// WiFiUDP is declared here and begun in setup()
WiFiUDP Udp;

// ---- NTP ----------------------------------------------------------------------
// Sends an NTP request to pool.ntp.org and waits up to 5 s for a reply.
// Returns the current epoch seconds, or 0 if the query failed.
unsigned long getNTPTime()
{
  byte packet[NTP_PACKET_SIZE];
  memset(packet, 0, NTP_PACKET_SIZE);
  // LI=0, version=3, mode=3 (client)
  packet[0] = 0b11100011;
  packet[1] = 0;      // Stratum / type of clock
  packet[2] = 6;      // Polling interval
  packet[3] = 0xEC;   // Peer clock precision
  packet[12] = 49;    // NTP ID: 'P'
  packet[13] = 0x4E;  // 'N'
  packet[14] = 49;    // 'P'
  packet[15] = 52;    // 'R'

  Udp.beginPacket("pool.ntp.org", NTP_PORT);
  Udp.write(packet, NTP_PACKET_SIZE);
  Udp.endPacket();

  // Wait for a reply (bounded, so a network hiccup can't hang the beacon)
  unsigned long deadline = millis() + 5000UL;
  while (millis() < deadline)
  {
    if (Udp.parsePacket())
    {
      Udp.read(packet, NTP_PACKET_SIZE);
      // Timestamp starts at byte 40: highWord << 16 | lowWord
      unsigned long highWord = word(packet[40], packet[41]);
      unsigned long lowWord = word(packet[42], packet[43]);
      unsigned long secsSince1900 = highWord << 16 | lowWord;
      unsigned long epoch = secsSince1900 - SEVENTY_YEARS;
      if (epoch > 0)
      {
        return epoch;
      }
    }
    delay(100);
  }
  return 0;
}

// Re-sync the local clock from NTP. On failure, leaves the previous
// (still ticking) clock in place.
void syncTime()
{
  unsigned long t = getNTPTime();
  if (t > 0)
  {
    last_sync_epoch = t;
    last_sync_millis = millis();
    time_valid = true;
  }
  else
  {
    time_valid = false;
  }
}

// Current time in epoch seconds (derived from the last good NTP sync).
unsigned long now()
{
  if (!time_valid)
  {
    return 0;
  }
  return last_sync_epoch + (millis() - last_sync_millis) / 1000UL;
}

// ---- WiFi ----------------------------------------------------------------------
bool connectWiFi()
{
  Serial.print("Connecting to WiFi: ");
  Serial.println(SECRET_SSID);

  if (WiFi.status() == WL_NO_MODULE)
  {
    Serial.println("WiFi module not detected!");
    return false;
  }

  WiFi.begin(SECRET_SSID, SECRET_PASS);

  unsigned long start = millis();
  while (WiFi.status() != WL_CONNECTED && (millis() - start) < 60000UL)
  {
    delay(500);
  }

  if (WiFi.status() == WL_CONNECTED)
  {
    Serial.print("Connected, IP: ");
    Serial.println(WiFi.localIP());
    Serial.print("WiFi signal strength: ");
    Serial.print(WiFi.RSSI());
    Serial.println(" dBm");
    return true;
  }

  Serial.println("WiFi connection failed");
  return false;
}

// ---- Time formatting ------------------------------------------------------------
// Prints "HH:MM:SS" (UTC) for an epoch time.
void printTime(unsigned long epoch)
{
  if (epoch == 0)
  {
    Serial.print("--:--:--");
    return;
  }
  unsigned long hh = (epoch % 86400UL) / 3600UL;
  unsigned long mm = (epoch % 3600UL) / 60UL;
  unsigned long ss = epoch % 60UL;
  if (hh < 10) Serial.print('0');
  Serial.print(hh);
  Serial.print(':');
  if (mm < 10) Serial.print('0');
  Serial.print(mm);
  Serial.print(':');
  if (ss < 10) Serial.print('0');
  Serial.print(ss);
}

// ---- Transmission ---------------------------------------------------------------
void transmit()
{
  Serial.print("Transmitting FT8 (");
  Serial.print(MSG_NAMES[current_msg]);
  Serial.print("): ");
  Serial.print(MSG_STRINGS[current_msg]);
  Serial.print(" at ");
  printTime(now());
  Serial.print(" (");
  Serial.print(BASE_FREQ_HZ / 1000000.0, 6);
  Serial.println(" MHz)");

  digitalWrite(LED_PIN, HIGH);
  si5351.output_enable(SI5351_CLK0, 1);

  for (uint8_t i = 0; i < FT8_SYMBOL_COUNT; i++)
  {
    si5351.set_freq((uint64_t)BASE_FREQ_HZ * 100ULL + (uint64_t)tx_buffer[i] * TONE_SPACING, SI5351_CLK0);
    delay(SYMBOL_DELAY);
  }

  si5351.output_enable(SI5351_CLK0, 0);
  digitalWrite(LED_PIN, LOW);

  Serial.print("Done. Packet took ");
  Serial.print((FT8_SYMBOL_COUNT * SYMBOL_DELAY) / 1000.0, 1);
  Serial.println(" s");
}

// ---- Setup -----------------------------------------------------------------------
void setup()
{
  Serial.begin(115200);
  unsigned long start = millis();
  while (!Serial && (millis() - start) < 5000UL)
  {
    delay(100);
  }

  Serial.println();
  Serial.println("=== FT8 Beacon for Uno R4 WiFi ===");
  Serial.println("Message rotation (one entry per slot):");
  for (uint8_t i = 0; i < MSG_COUNT; i++)
  {
    Serial.print("  [");
    Serial.print(i);
    Serial.print("] ");
    Serial.print(MSG_NAMES[i]);
    Serial.print(": ");
    Serial.println(MSG_STRINGS[i]);
  }
  Serial.print("Frequency: ");
  Serial.print(BASE_FREQ_HZ / 1000000.0, 6);
  Serial.println(" MHz");
  Serial.print("Interval: ");
  Serial.print(TX_INTERVAL);
  Serial.println(" s (aligned to 15 s FT8 slots)");

  pinMode(LED_PIN, OUTPUT);
  digitalWrite(LED_PIN, LOW);

  // Initialize the Si5351 (25 MHz reference crystal, no frequency correction)
  si5351_ok = si5351.init(SI5351_CRYSTAL_LOAD_8PF, 0, 0);
  if (!si5351_ok)
  {
    Serial.println("WARNING: Si5351 not found on the I2C bus!");
    Serial.println("Check the Si5351 wiring (SDA/SCL) and that the Si5351 is powered.");
  }
  else
  {
    si5351.drive_strength(SI5351_CLK0, SI5351_DRIVE_8MA);
    si5351.output_enable(SI5351_CLK0, 0);
    Serial.println("Si5351 initialized.");
  }

  // Encode the first message in the rotation
  jtencode.ft8_encode(MSG_STRINGS[current_msg], tx_buffer);
  Serial.print("FT8 message encoded (");
  Serial.print(MSG_NAMES[current_msg]);
  Serial.println(").");

  // Begin the UDP socket (once) for the NTP queries
  Udp.begin(2390);

  // Connect to WiFi (retried in loop() if it drops)
  connectWiFi();
}

// ---- Loop -----------------------------------------------------------------------
void loop()
{
  // 0. Ensure the Si5351 is available (retry init every 60 s)
  if (!si5351_ok)
  {
    static unsigned long last_retry = 0;
    if (millis() - last_retry >= 60000UL)
    {
      last_retry = millis();
      si5351_ok = si5351.init(SI5351_CRYSTAL_LOAD_8PF, 0, 0);
      if (si5351_ok)
      {
        si5351.drive_strength(SI5351_CLK0, SI5351_DRIVE_8MA);
        si5351.output_enable(SI5351_CLK0, 0);
        Serial.println("Si5351 initialized on retry.");
      }
    }
  }

  // 1. Ensure WiFi is connected
  if (WiFi.status() != WL_CONNECTED)
  {
    if (!connectWiFi())
    {
      Serial.println("Retrying in 30 s...");
      delay(30000);
      return;
    }
  }

  // 2. Sync the clock (and keep it fresh in the wait loop)
  syncTime();
  if (!time_valid)
  {
    Serial.println("NTP time sync failed; retrying in 30 s...");
    delay(30000);
    return;
  }

  // 3. Compute the next transmit instant. FT8 starts the transmission half
  //    a second into the slot, so the actual transmit time is the top of the
  //    next slot plus 0.5 s. TX_INTERVAL is a multiple of 15, so this lands
  //    on a slot boundary.
  unsigned long slot_top = (last_sync_epoch / TX_INTERVAL + 1) * TX_INTERVAL;
  unsigned long next_transmit = slot_top + 0;  // start at the top of the slot

  Serial.print("Next FT8 slot: ");
  printTime(slot_top);
  Serial.print(" UTC (in ");
  unsigned long wait = (next_transmit > now()) ? (next_transmit - now()) : 0;
  if (wait > 3600)
  {
    Serial.print(wait / 3600);
    Serial.print(" h ");
    Serial.print((wait % 3600) / 60);
    Serial.print(" min");
  }
  else if (wait > 60)
  {
    Serial.print(wait / 60);
    Serial.print(" min");
  }
  else
  {
    Serial.print(wait);
    Serial.print(" s");
  }
  Serial.println(")");

  // 4. Wait for the slot, re-syncing time every TIME_REFRESH ms
  for (;;)
  {
    if (now() >= next_transmit)
    {
      break;
    }
    if (millis() - last_sync_millis >= TIME_REFRESH)
    {
      syncTime();
    }
    if (WiFi.status() != WL_CONNECTED)
    {
      // WiFi dropped: reconnect, re-sync, and recompute the slot
      connectWiFi();
      syncTime();
      if (!time_valid)
      {
        Serial.println("Time sync lost; retrying in 30 s...");
        delay(30000);
        return;
      }
      slot_top = (last_sync_epoch / TX_INTERVAL + 1) * TX_INTERVAL;
      next_transmit = slot_top;
      continue;
    }
    delay(100);
  }

  // 5. Transmit the packet
  transmit();

  // 6. Advance to the next message in the rotation and re-encode
  current_msg = (current_msg + 1) % MSG_COUNT;
  jtencode.ft8_encode(MSG_STRINGS[current_msg], tx_buffer);
  Serial.print("Next message: [");
  Serial.print(current_msg);
  Serial.print("] ");
  Serial.print(MSG_NAMES[current_msg]);
  Serial.print(": ");
  Serial.println(MSG_STRINGS[current_msg]);
}
