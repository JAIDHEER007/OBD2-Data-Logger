// timelink_protocol.h: the time link between the logger (Freematics ONE+) and the
// RTC bridge (ESP32-C3 SuperMini + DS3231). Shared by both firmwares through
// build_flags = -I../common/include. Single source of truth: change it, rebuild BOTH.
// Spec: DS3231_rtc_uart/docs/PROTOCOL.md, section 1.
//
// Pure C/C++ (no Arduino headers), so it can be unit-tested on the PC with g++.
#pragma once

#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <stdio.h>

// ---- Link parameters ----
#define TL_BAUD               115200
#define TL_MAX_LINE           80     // bytes, including '$' '*CK', excluding '\n'
#define TL_START              '$'
#define TL_CK_SEP             '*'

// ---- Pins ----
#define TL_LOGGER_RX_PIN      34     // ONE+ Molex pin 4 (green on this cable), input-only
#define TL_LOGGER_TX_PIN      26     // ONE+ Molex pin 2 (white on this cable)
#define TL_LOGGER_PWR_PIN     12     // ONE+ Molex VCC switch (HIGH = 5 V on)
#define TL_BRIDGE_RX_PIN      3      // SuperMini, from logger TX
#define TL_BRIDGE_TX_PIN      4      // SuperMini, to logger RX
#define TL_BRIDGE_SDA_PIN     6      // DS3231 SDA
#define TL_BRIDGE_SCL_PIN     7      // DS3231 SCL

// ---- Commands (request bodies / first field) ----
#define TL_CMD_PING           "PING"
#define TL_CMD_GET            "GET"
#define TL_CMD_SET            "SET"
#define TL_CMD_TEMP           "TEMP"

// ---- Replies (first field) ----
#define TL_RSP_PONG           "PONG"
#define TL_RSP_TIME           "TIME"
#define TL_RSP_ACK            "ACK"
#define TL_RSP_TEMP           "TEMP"
#define TL_RSP_ERR            "ERR"
#define TL_RSP_HB             "HB"     // unsolicited heartbeat while unclaimed (hot-plug detection)

// ---- Status / reason words ----
#define TL_RTC_OK             "RTC_OK"
#define TL_NO_RTC             "NO_RTC"
#define TL_TIME_OK            "OK"
#define TL_TIME_OSF           "OSF"    // oscillator-stop flag set: time NOT trustworthy
#define TL_ERR_CKSUM          "CKSUM"
#define TL_ERR_UNKNOWN        "UNKNOWN"
#define TL_ERR_BADARG         "BADARG"
#define TL_ERR_I2C            "I2C"
#define TL_ERR_TOOLONG        "TOOLONG"

// ---- Timing (ms) ----
#define TL_POWERUP_WAIT_MS    1000   // after GPIO12 HIGH, before first PING
#define TL_PING_TIMEOUT_MS    300
#define TL_PING_RETRIES       10
#define TL_GET_TIMEOUT_MS     1500   // bridge waits up to TL_EDGE_TIMEOUT_MS for the seconds edge
#define TL_GET_RETRIES        2
#define TL_SET_TIMEOUT_MS     300
#define TL_SET_RETRIES        2
#define TL_EDGE_TIMEOUT_MS    1100   // bridge: max wait for the DS3231 seconds to change
#define TL_EDGE_POLL_MS       1      // bridge: seconds-register poll period

// ---- Time format ----
// Seconds form used on the link: "YYYY-MM-DDTHH:MM:SSZ" (20 chars)
#define TL_ISO_S_LEN          20

// Microseconds needed to transmit n bytes at TL_BAUD, 8N1 (10 bits per byte).
static inline uint32_t tl_tx_time_us(size_t nbytes) {
  return (uint32_t)((nbytes * 10ULL * 1000000ULL) / TL_BAUD);
}

// XOR of every byte of body (the text between '$' and '*').
static inline uint8_t tl_checksum(const char* body, size_t len) {
  uint8_t ck = 0;
  for (size_t i = 0; i < len; i++) ck ^= (uint8_t)body[i];
  return ck;
}

// Build "$<body>*CK\n" into out. Returns the length written (without NUL), or 0
// if it doesn't fit or the body is too long.
static inline size_t tl_build_line(const char* body, char* out, size_t outsz) {
  size_t blen = strlen(body);
  if (blen + 4 > TL_MAX_LINE) return 0;            // '$' + body + '*' + 2 hex
  if (outsz < blen + 6) return 0;                  // + '\n' + NUL
  uint8_t ck = tl_checksum(body, blen);
  int n = snprintf(out, outsz, "$%s*%02X\n", body, ck);
  return (n > 0 && (size_t)n < outsz) ? (size_t)n : 0;
}

// Parse result for tl_parse_line.
enum TlParse {
  TL_PARSE_OK = 0,      // checksum present and valid
  TL_PARSE_NOCK,        // no "*CK" (accepted only on the bridge USB console)
  TL_PARSE_BADCK,       // checksum present but wrong
  TL_PARSE_FORMAT,      // no leading '$', empty body, or bad hex
  TL_PARSE_TOOLONG
};

static inline int tl_hexval(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  return -1;
}

// Parse one received line (without '\n'; a trailing '\r' is ignored).
// On OK/NOCK copies the body (NUL-terminated) into body_out.
static inline TlParse tl_parse_line(const char* line, char* body_out, size_t bodysz) {
  size_t len = strlen(line);
  if (len > 0 && line[len - 1] == '\r') len--;
  if (len > TL_MAX_LINE) return TL_PARSE_TOOLONG;
  if (len < 2 || line[0] != TL_START) return TL_PARSE_FORMAT;
  const char* star = (const char*)memchr(line, TL_CK_SEP, len);
  size_t blen = star ? (size_t)(star - line - 1) : len - 1;
  if (blen == 0 || blen + 1 > bodysz) return TL_PARSE_FORMAT;
  memcpy(body_out, line + 1, blen);
  body_out[blen] = '\0';
  if (!star) return TL_PARSE_NOCK;
  if ((size_t)(star - line) + 3 != len) return TL_PARSE_FORMAT;   // exactly 2 hex after '*'
  int h = tl_hexval(star[1]), l = tl_hexval(star[2]);
  if (h < 0 || l < 0) return TL_PARSE_FORMAT;
  return (tl_checksum(line + 1, blen) == (uint8_t)((h << 4) | l)) ? TL_PARSE_OK : TL_PARSE_BADCK;
}

// Validate "YYYY-MM-DDTHH:MM:SSZ" and split it into fields. Returns true if well-formed
// and in range (year 2000..2099, so it fits the DS3231).
static inline bool tl_parse_iso_s(const char* s, int* Y, int* M, int* D, int* h, int* m, int* sec) {
  if (strlen(s) != TL_ISO_S_LEN) return false;
  static const char pat[] = "dddd-dd-ddTdd:dd:ddZ";
  for (int i = 0; i < TL_ISO_S_LEN; i++) {
    if (pat[i] == 'd') { if (s[i] < '0' || s[i] > '9') return false; }
    else if (s[i] != pat[i]) return false;
  }
  int v[6]; const int off[6] = {0, 5, 8, 11, 14, 17}; const int w[6] = {4, 2, 2, 2, 2, 2};
  for (int k = 0; k < 6; k++) { int x = 0; for (int j = 0; j < w[k]; j++) x = x * 10 + (s[off[k] + j] - '0'); v[k] = x; }
  if (v[0] < 2000 || v[0] > 2099 || v[1] < 1 || v[1] > 12 || v[2] < 1 || v[2] > 31 ||
      v[3] > 23 || v[4] > 59 || v[5] > 59) return false;
  *Y = v[0]; *M = v[1]; *D = v[2]; *h = v[3]; *m = v[4]; *sec = v[5];
  return true;
}

// Format fields as "YYYY-MM-DDTHH:MM:SSZ". out must hold at least TL_ISO_S_LEN + 1 bytes.
static inline void tl_format_iso_s(char* out, size_t outsz, int Y, int M, int D, int h, int m, int s) {
  snprintf(out, outsz, "%04d-%02d-%02dT%02d:%02d:%02dZ", Y, M, D, h, m, s);
}
