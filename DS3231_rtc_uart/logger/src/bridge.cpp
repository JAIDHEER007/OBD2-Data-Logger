#include "bridge.h"
#include <Arduino.h>
#include "clock.h"
#include "timeutil.h"
#include "esp_timer.h"

// ---- Configuration ----
#define SET_MIN_LEAD_US   8000     // if the next second is closer than line time + this, use the one after
#define SET_COARSE_US     5000     // sleep with delay(1) until this close to the start instant, then spin

// ---- State ----
static HardwareSerial TL(1);
static BridgeState s_state = BRIDGE_NO_BRIDGE;
static char s_fw[16] = "";
static char s_err[24] = "";

const char* bridge_state_name(BridgeState s) {
  switch (s) { case BRIDGE_RTC_OK: return "RTC_OK"; case BRIDGE_NO_RTC: return "NO_RTC"; default: return "NO_BRIDGE"; }
}
BridgeState bridge_state() { return s_state; }
const char* bridge_fw() { return s_fw; }
const char* bridge_last_error() { return s_err; }

static void set_err(const char* e) { strncpy(s_err, e, sizeof(s_err) - 1); s_err[sizeof(s_err) - 1] = '\0'; }

#define COPROC_RX_PIN   13
#define COPROC_TX_PIN   14
#define COPROC_LINK_RESET_PIN 15   // also GPS power on devtype 1..13: HIGH is right for both
#define COPROC_WAIT_MS  1000
#define RX_KEEP         32

static int s_rx = TL_LOGGER_RX_PIN, s_tx = TL_LOGGER_TX_PIN;
static uint32_t s_rx_bytes = 0;
static uint8_t s_first[RX_KEEP];
static size_t s_nfirst = 0;

static void rx_note(int c) {
  s_rx_bytes++;
  if (s_nfirst < RX_KEEP) s_first[s_nfirst++] = (uint8_t)c;
}
static void rx_reset() { s_rx_bytes = 0; s_nfirst = 0; }
uint32_t bridge_rx_bytes() { return s_rx_bytes; }
void bridge_pins(int* rx, int* tx) { *rx = s_rx; *tx = s_tx; }
size_t bridge_rx_first(char* hex, size_t sz) {
  size_t o = 0;
  for (size_t i = 0; i < s_nfirst && o + 3 < sz; i++) o += snprintf(hex + o, sz - o, "%02X", s_first[i]);
  if (sz) hex[o] = '\0';
  return o;
}

void bridge_begin(int rx, int tx, int pwr) {
  pinMode(TL_LOGGER_PWR_PIN, OUTPUT);
  digitalWrite(TL_LOGGER_PWR_PIN, HIGH);                       // Molex 5 V on (GPIO12 is a strapping pin: only after boot)
  if (pwr != TL_LOGGER_PWR_PIN) { pinMode(pwr, OUTPUT); digitalWrite(pwr, HIGH); }   // both power pins on is harmless
  TL.end();                                                    // no-op on first call; needed to remap
  s_rx = rx; s_tx = tx;
  TL.setRxBufferSize(256);
  TL.begin(TL_BAUD, SERIAL_8N1, rx, tx);                       // GPIO34 is input-only: fine as RX
  TL.setRxFIFOFull(1);   // move each byte to the buffer at once, so the '$' arrival time is not delayed by FIFO batching
}

// ---- Co-processor ATI (device type) ----
int bridge_coproc_ati(char* reply, size_t sz) {
  pinMode(COPROC_LINK_RESET_PIN, OUTPUT);
  digitalWrite(COPROC_LINK_RESET_PIN, HIGH);
  HardwareSerial co(2);
  co.begin(115200, SERIAL_8N1, COPROC_RX_PIN, COPROC_TX_PIN);
  while (co.available()) co.read();
  co.print("ATI\r");
  size_t n = 0;
  uint32_t start = millis();
  while (millis() - start < COPROC_WAIT_MS) {
    if (!co.available()) { yield(); continue; }
    int c = co.read();
    if (n + 1 < sz) reply[n++] = (c >= 32 && c < 127) ? (char)c : ' ';   // printable only
  }
  co.end();
  reply[n] = '\0';
  while (n && reply[n - 1] == ' ') reply[--n] = '\0';
  char* lead = reply; while (*lead == ' ') lead++;
  if (lead != reply) memmove(reply, lead, strlen(lead) + 1);
  int dev = 0;
  char* p = strstr(reply, "OBD");
  if (p && (p = strchr(p, ' '))) {
    p++;
    if (*p == 'v' || *p == 'V') p++;
    if (isdigit((unsigned char)p[0]) && p[1] == '.' && isdigit((unsigned char)p[2])) dev = (p[0] - '0') * 10 + (p[2] - '0');
  }
  return dev;
}

// ---- Line transport ----
static void drop_stale() { while (TL.available()) rx_note(TL.read()); }

// Waits up to timeout_ms for a valid reply whose body starts with `expect` (or is an ERR reply).
// *dollar_us = esp_timer time at which the '$' was read. Noise and bad-checksum lines are skipped.
static bool read_reply(const char* expect, uint32_t timeout_ms, char* body, size_t bodysz, int64_t* dollar_us) {
  char buf[TL_MAX_LINE + 4];
  size_t n = 0; bool in = false; int64_t dus = 0;
  size_t elen = strlen(expect);
  uint32_t start = millis();
  while (millis() - start < timeout_ms) {
    if (!TL.available()) { yield(); continue; }
    int c = TL.read();
    rx_note(c);
    int64_t t = esp_timer_get_time();
    if (c == TL_START) { n = 0; in = true; dus = t; buf[n++] = '$'; continue; }
    if (!in) continue;
    if (c == '\n') {
      in = false; buf[n] = '\0';
      if (tl_parse_line(buf, body, bodysz) != TL_PARSE_OK) continue;      // the logger requires a valid checksum
      if (strncmp(body, TL_RSP_ERR ",", 4) == 0) { set_err(body + 4); return false; }
      if (strncmp(body, expect, elen) == 0) { *dollar_us = dus; return true; }
    } else if (n < sizeof(buf) - 1) {
      buf[n++] = (char)c;
    } else {
      in = false;                                                       // overlong: discard
    }
  }
  set_err("timeout");
  return false;
}

// ---- PING ----
BridgeState bridge_ping() {
  s_state = BRIDGE_NO_BRIDGE;
  char line[TL_MAX_LINE + 8], body[TL_MAX_LINE + 1];
  size_t n = tl_build_line(TL_CMD_PING, line, sizeof(line));
  for (int i = 0; i < TL_PING_RETRIES; i++) {
    drop_stale();
    TL.write((const uint8_t*)line, n);
    int64_t t;
    if (!read_reply(TL_RSP_PONG ",", TL_PING_TIMEOUT_MS, body, sizeof(body), &t)) continue;
    // body = "PONG,<fw>,<rtc>"
    char* fw = body + 5;
    char* comma = strchr(fw, ',');
    if (!comma) continue;
    *comma = '\0';
    strncpy(s_fw, fw, sizeof(s_fw) - 1); s_fw[sizeof(s_fw) - 1] = '\0';
    s_state = strcmp(comma + 1, TL_RTC_OK) == 0 ? BRIDGE_RTC_OK : BRIDGE_NO_RTC;
    return s_state;
  }
  set_err("no_bridge");
  return s_state;
}

// ---- GET ----
bool bridge_get(BridgeTime* out) {
  char line[TL_MAX_LINE + 8], body[TL_MAX_LINE + 1];
  size_t n = tl_build_line(TL_CMD_GET, line, sizeof(line));
  for (int attempt = 0; attempt <= TL_GET_RETRIES; attempt++) {
    drop_stale();
    TL.write((const uint8_t*)line, n);
    int64_t dollar_us;
    if (!read_reply(TL_RSP_TIME ",", TL_GET_TIMEOUT_MS, body, sizeof(body), &dollar_us)) continue;
    // body = "TIME,<iso_s>,<status>"
    char* iso = body + 5;
    char* comma = strchr(iso, ',');
    int Y, M, D, h, m, s;
    if (!comma) { set_err("format"); continue; }
    *comma = '\0';
    if (!tl_parse_iso_s(iso, &Y, &M, &D, &h, &m, &s)) { set_err("format"); continue; }
    strcpy(out->iso, iso);
    out->osf = strcmp(comma + 1, TL_TIME_OSF) == 0;
    out->epoch = tu_epoch_from_civil(Y, M, D, h, m, s);
    // The bridge sends the reply the instant it sees the second change, so the '$' starts being
    // sent at the edge and has fully arrived one byte-time later.
    out->edge_us = dollar_us - (int64_t)tl_tx_time_us(1);
    return true;
  }
  return false;
}

// ---- SET ----
bool bridge_set_next_second() {
  char line[TL_MAX_LINE + 8], body[TL_MAX_LINE + 1], iso[TL_ISO_S_LEN + 1];
  for (int attempt = 0; attempt <= TL_SET_RETRIES; attempt++) {
    int64_t now_sys = clock_now_us();
    int64_t now_et = esp_timer_get_time();
    int64_t next = (now_sys / 1000000LL + 1) * 1000000LL;      // the next second edge on the system clock
    char sbody[48];
    tu_format_iso_s(next / 1000000LL, iso);
    snprintf(sbody, sizeof(sbody), TL_CMD_SET ",%s", iso);
    size_t n = tl_build_line(sbody, line, sizeof(line));
    int64_t txus = tl_tx_time_us(n);
    if (next - now_sys < txus + SET_MIN_LEAD_US) {             // too close to make it: aim one second later
      next += 1000000LL;
      tu_format_iso_s(next / 1000000LL, iso);
      snprintf(sbody, sizeof(sbody), TL_CMD_SET ",%s", iso);
      n = tl_build_line(sbody, line, sizeof(line));
    }
    // The line must END on the edge, so it starts one line-time earlier.
    int64_t start_et = now_et + (next - txus - now_sys);
    drop_stale();
    int64_t rem;
    while ((rem = start_et - esp_timer_get_time()) > SET_COARSE_US) delay(1);
    while (esp_timer_get_time() < start_et) { /* spin the last few ms */ }
    TL.write((const uint8_t*)line, n);

    int64_t t;
    if (!read_reply(TL_RSP_ACK ",", TL_SET_TIMEOUT_MS, body, sizeof(body), &t)) continue;
    // body = "ACK,SET,<iso>"
    char expect[48];
    snprintf(expect, sizeof(expect), TL_RSP_ACK "," TL_CMD_SET ",%s", iso);
    if (strcmp(body, expect) == 0) return true;
    set_err("ack_mismatch");
  }
  return false;
}

// ---- Detection ----
// devtype 1..13 uses RX=32 TX=33 power=15; otherwise RX=34 TX=26 power=12 (FreematicsPlus gpsBeginExt).
BridgeState bridge_detect(int devtype) {
  bool alt = devtype >= 1 && devtype <= 13;
  int rx[2] = { alt ? 32 : TL_LOGGER_RX_PIN, alt ? TL_LOGGER_RX_PIN : 32 };
  int tx[2] = { alt ? 33 : TL_LOGGER_TX_PIN, alt ? TL_LOGGER_TX_PIN : 33 };
  int pw[2] = { alt ? 15 : TL_LOGGER_PWR_PIN, alt ? TL_LOGGER_PWR_PIN : 15 };
  rx_reset();
  for (int i = 0; i < 2; i++) {
    bridge_begin(rx[i], tx[i], pw[i]);
    Serial.printf("# bridge pins rx=%d tx=%d pwr=%d\n", rx[i], tx[i], pw[i]);
    delay(300);
    BridgeState b = bridge_ping();
    if (b != BRIDGE_NO_BRIDGE) { Serial.printf("# bridge answered on %s map\n", i == 0 ? "chosen" : "other"); return b; }
    char hex[2 * RX_KEEP + 1]; bridge_rx_first(hex, sizeof(hex));
    Serial.printf("# bridge rx_bytes=%u first=%s\n", (unsigned)s_rx_bytes, hex);
  }
  return BRIDGE_NO_BRIDGE;
}

// ---- Raw probe ----
void bridge_probe_raw(int rx, int tx, char* hex, size_t hexsz, char* ascii, size_t asciisz) {
  bridge_begin(rx, tx, TL_LOGGER_PWR_PIN);
  rx_reset();
  char line[TL_MAX_LINE + 8];
  size_t n = tl_build_line(TL_CMD_PING, line, sizeof(line));
  for (int i = 0; i < 3; i++) {
    drop_stale();
    TL.write((const uint8_t*)line, n);
    uint32_t t0 = millis();
    while (millis() - t0 < 300) { if (TL.available()) rx_note(TL.read()); else yield(); }
  }
  bridge_rx_first(hex, hexsz);
  size_t o = 0;
  for (size_t i = 0; i < s_nfirst && o + 1 < asciisz; i++) ascii[o++] = (s_first[i] >= 32 && s_first[i] < 127 && s_first[i] != '"') ? (char)s_first[i] : '.';
  if (asciisz) ascii[o] = '\0';
}
