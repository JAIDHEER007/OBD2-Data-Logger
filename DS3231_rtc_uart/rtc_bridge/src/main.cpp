// rtc_bridge: ESP32-C3 SuperMini + DS3231, the RTC side of the time link.
// Answers PING / GET / SET / TEMP from the logger over UART (HardwareSerial(1)).
// USB CDC is a debug console that also accepts the same commands without "*CK".
// Spec: DS3231_rtc_uart/docs/PROTOCOL.md section 1. Constants: timelink_protocol.h.
#include <Arduino.h>
#include <Wire.h>
#include <RTClib.h>
#include "timelink_protocol.h"

#ifndef BRIDGE_FW_VERSION
#define BRIDGE_FW_VERSION "0.0.0"
#endif

// ---- Configuration ----
static const uint32_t I2C_HZ            = 400000;
static const uint8_t  DS3231_ADDR       = 0x68;
static const uint32_t RTC_RETRY_MS      = 5000;   // re-probe interval while the DS3231 is absent
static const uint8_t  LED_PIN           = 8;      // SuperMini onboard LED, active LOW
static const uint32_t LED_BLINK_MS      = 30;     // valid request
static const uint32_t LED_GARBAGE_MS    = 300;    // bad checksum / format on TL (bytes arrive but garbled)
static const uint32_t HB_FAST_MS        = 250;    // heartbeat period during the boot burst
static const uint32_t HB_SLOW_MS        = 1000;   // heartbeat period afterwards (lets the logger find us when hot-plugged)
static const uint32_t HB_BURST_MS       = 30000;  // boot burst length (also the window for the USB HB echo)
static const uint32_t HB_IDLE_MS        = 60000;  // claimed bridge with no valid TL request this long becomes unclaimed
static const uint32_t HB_LED_PERIOD_MS  = 500;    // 2 Hz, 50% duty during the burst
static const uint32_t HB_LED_BLINK_MS   = 40;     // LED blink per HB in the slow phase
static const uint32_t RX_REPORT_MS      = 5000;   // "# tl rx_bytes" debug period
static const size_t   LINE_BUF          = TL_MAX_LINE + 3;  // line + '\r' + NUL (+1 spare)

// ---- Globals ----
HardwareSerial TL(1);
RTC_DS3231 rtc;
static bool     rtcOk = false;
static uint32_t lastRtcTry = 0;
static uint32_t ledOffAt = 0;
static bool     ledOn = false;
static bool     claimed = false;     // set by the first valid TL request (USB never claims)
static uint32_t lastValidTl = 0;     // millis() of the last valid TL request
static uint32_t lastHb = 0;
static uint32_t lastRxReport = 0;
static uint32_t lastRxReported = 0;

// ---- Line reader ----
// One per input. A completed line stays in buf (ready = true) until it is handled;
// while ready, the reader stops consuming bytes, so nothing is lost (they wait in
// the driver's RX buffer).
struct LineReader {
  char   buf[LINE_BUF];
  size_t len = 0;
  bool   overlong = false;   // discarding until '\n'
  bool   ready = false;
  bool   tooLong = false;    // the ready line was overlong (buf not valid)
  uint32_t rxBytes = 0;      // total bytes consumed (debug counter)

  void feed(Stream& s) {
    while (!ready && s.available()) {
      int c = s.read();
      if (c < 0) break;
      rxBytes++;
      if (c == '\n') {
        if (overlong) { tooLong = true; ready = true; }
        else if (len > 0 && !(len == 1 && buf[0] == '\r')) { buf[len] = '\0'; ready = true; }
        len = 0; overlong = false;
      } else if (!overlong) {
        if (len < LINE_BUF - 1 && len <= TL_MAX_LINE + 1) buf[len++] = (char)c;
        else overlong = true;
      }
    }
  }
  void done() { ready = false; tooLong = false; }
};
static LineReader tlRd, usbRd;

// ---- LED ----
// One-shot pulse (request = short, garbage = long). Takes precedence over the heartbeat blink.
static void ledBlink(uint32_t ms = LED_BLINK_MS) {
  digitalWrite(LED_PIN, LOW);
  ledOn = true;
  ledOffAt = millis() + ms;
}
static void ledService() {
  if (ledOn) {
    if ((int32_t)(millis() - ledOffAt) >= 0) { digitalWrite(LED_PIN, HIGH); ledOn = false; }
    return;
  }
  // Burst phase: steady 2 Hz blink shows "firmware is alive". (Slow phase blinks per HB.)
  if (!claimed && millis() < HB_BURST_MS) digitalWrite(LED_PIN, (millis() % HB_LED_PERIOD_MS) < HB_LED_PERIOD_MS / 2 ? LOW : HIGH);
}

// ---- Heartbeat ----
// Unclaimed: HB every 250 ms for the first 30 s after boot, then every 1 s forever.
// Claimed: silent. A claimed bridge idle for 60 s resumes at the 1 s rate.
static void hbClaim() {
  lastValidTl = millis();
  if (claimed) return;
  claimed = true;
  digitalWrite(LED_PIN, HIGH);
  Serial.println("# hb stop reason=tl_request");
}
static void hbService() {
  uint32_t now = millis();
  if (claimed) {
    if (now - lastValidTl < HB_IDLE_MS) return;
    claimed = false;
    Serial.println("# hb resume reason=idle");
  }
  bool burst = now < HB_BURST_MS;
  if (now - lastHb < (burst ? HB_FAST_MS : HB_SLOW_MS)) return;
  lastHb = now;
  char body[24], line[TL_MAX_LINE + 8];
  snprintf(body, sizeof(body), "%s,%lu", TL_RSP_HB, (unsigned long)now);
  size_t n = tl_build_line(body, line, sizeof(line));
  if (n == 0) return;
  TL.write((const uint8_t*)line, n);
  if (burst) Serial.write((const uint8_t*)line, n);   // keep the console readable afterwards
  else ledBlink(HB_LED_BLINK_MS);
}

// ---- DS3231 low-level ----
static bool rtcProbe() {
  Wire.beginTransmission(DS3231_ADDR);
  return Wire.endTransmission() == 0;
}

// Read n registers starting at reg. False on any I2C failure.
static bool rtcRead(uint8_t reg, uint8_t* out, uint8_t n) {
  Wire.beginTransmission(DS3231_ADDR);
  Wire.write(reg);
  if (Wire.endTransmission(false) != 0) return false;
  if (Wire.requestFrom((int)DS3231_ADDR, (int)n) != n) return false;
  for (uint8_t i = 0; i < n; i++) out[i] = Wire.read();
  return true;
}

static inline int bcd(uint8_t v) { return (v >> 4) * 10 + (v & 0x0F); }

struct RtcTime { int Y, M, D, h, m, s; bool osf; };

// One burst read of registers 0x00..0x0F: time (0..6) and status (0x0F, OSF = bit 7).
// Doing it in one transfer keeps the time and the flag consistent and fast.
static bool rtcReadAll(RtcTime& t) {
  uint8_t r[16];
  if (!rtcRead(0x00, r, 16)) return false;
  t.s = bcd(r[0] & 0x7F); t.m = bcd(r[1] & 0x7F); t.h = bcd(r[2] & 0x3F);   // 24 h mode (RTClib writes 24 h)
  t.D = bcd(r[4] & 0x3F); t.M = bcd(r[5] & 0x1F); t.Y = 2000 + bcd(r[6]);
  t.osf = (r[15] & 0x80) != 0;
  // Reject garbage (e.g. bus glitch reading 0xFF): the link must never carry an invalid date.
  if (t.s > 59 || t.m > 59 || t.h > 23 || t.D < 1 || t.D > 31 || t.M < 1 || t.M > 12) return false;
  return true;
}

// Temperature x100 in deg C (MSB is signed integer part, top 2 bits of LSB are 0.25 steps).
static bool rtcTemp100(int& out) {
  uint8_t r[2];
  if (!rtcRead(0x11, r, 2)) return false;
  out = (int)(int8_t)r[0] * 100 + (r[1] >> 6) * 25;
  return true;
}

// ---- Output ----
// Replies always go back on the link the request came from.
enum Src { SRC_TL, SRC_USB };
static const char* srcName(Src s) { return s == SRC_TL ? "tl" : "usb"; }

static void reply(Src src, const char* body) {
  char line[TL_MAX_LINE + 8];
  size_t n = tl_build_line(body, line, sizeof(line));
  if (n == 0) { Serial.printf("# tx %s BUILD_FAIL %s\n", srcName(src), body); return; }
  if (src == SRC_TL) TL.write((const uint8_t*)line, n);
  else Serial.write((const uint8_t*)line, n);
  Serial.printf("# tx %s %.*s\n", srcName(src), (int)n - 1, line);   // strip '\n'
}

static void replyErr(Src src, const char* reason) {
  char b[32];
  snprintf(b, sizeof(b), "%s,%s", TL_RSP_ERR, reason);
  reply(src, b);
}

// ---- RTC presence ----
static void rtcTryInit(bool printBoot) {
  lastRtcTry = millis();
  bool was = rtcOk;
  rtcOk = rtcProbe();
  if (rtcOk && !was) rtc.begin(&Wire);   // sets up RTClib's I2C device (used by adjust())
  if (!printBoot && rtcOk == was) return;
  if (!rtcOk) { Serial.println("# rtc NO_RTC"); return; }
  RtcTime t; int tc = 0;
  if (rtcReadAll(t) && rtcTemp100(tc)) {
    char iso[TL_ISO_S_LEN + 1];
    tl_format_iso_s(iso, sizeof(iso), t.Y, t.M, t.D, t.h, t.m, t.s);
    Serial.printf("# rtc RTC_OK time=%s osf=%d temp=%d.%02d\n", iso, t.osf ? 1 : 0, tc / 100, abs(tc) % 100);
  } else {
    Serial.println("# rtc RTC_OK time=unreadable");
  }
}

// ---- Edge wait (GET) ----
// Accepted exception to "loop never blocks": waits at most TL_EDGE_TIMEOUT_MS (1.1 s)
// for the DS3231 seconds register to change, so the reply marks a second boundary.
// The only way to do that with 1 s resolution is to poll tightly. Incoming bytes are
// still drained into the line readers meanwhile (a reader holding a ready line stops
// consuming, leaving bytes in the UART driver buffer, so nothing is lost).
static bool waitSecondsEdge() {
  uint8_t s0;
  if (!rtcRead(0x00, &s0, 1)) return false;
  uint32_t t0 = millis();
  uint32_t lastPoll = micros();
  while (millis() - t0 < TL_EDGE_TIMEOUT_MS) {
    tlRd.feed(TL);
    usbRd.feed(Serial);
    if ((uint32_t)(micros() - lastPoll) >= TL_EDGE_POLL_MS * 1000UL) {
      lastPoll = micros();
      uint8_t s;
      if (!rtcRead(0x00, &s, 1)) return false;
      if (s != s0) return true;
    }
  }
  return false;
}

// ---- Command handling ----
static void handleBody(Src src, const char* body) {
  char out[TL_MAX_LINE];
  if (strcmp(body, TL_CMD_PING) == 0) {
    snprintf(out, sizeof(out), "%s,%s,%s", TL_RSP_PONG, BRIDGE_FW_VERSION, rtcOk ? TL_RTC_OK : TL_NO_RTC);
    reply(src, out);
  } else if (strcmp(body, TL_CMD_GET) == 0) {
    if (!rtcOk) { replyErr(src, TL_NO_RTC); return; }
    RtcTime t;
    if (!waitSecondsEdge() || !rtcReadAll(t)) { replyErr(src, TL_ERR_I2C); return; }
    char iso[TL_ISO_S_LEN + 1];
    tl_format_iso_s(iso, sizeof(iso), t.Y, t.M, t.D, t.h, t.m, t.s);
    snprintf(out, sizeof(out), "%s,%s,%s", TL_RSP_TIME, iso, t.osf ? TL_TIME_OSF : TL_TIME_OK);
    reply(src, out);
  } else if (strncmp(body, TL_CMD_SET ",", strlen(TL_CMD_SET) + 1) == 0) {
    const char* arg = body + strlen(TL_CMD_SET) + 1;
    int Y, M, D, h, m, s;
    if (!tl_parse_iso_s(arg, &Y, &M, &D, &h, &m, &s)) { replyErr(src, TL_ERR_BADARG); return; }
    if (!rtcOk) { replyErr(src, TL_NO_RTC); return; }
    rtc.adjust(DateTime(Y, M, D, h, m, s));   // writes time, then clears OSF (verified in RTClib source)
    uint8_t st;
    if (!rtcRead(0x0F, &st, 1) || (st & 0x80)) { replyErr(src, TL_ERR_I2C); return; }   // adjust() has no error return
    char iso[TL_ISO_S_LEN + 1];   // echo the validated 20-char string
    memcpy(iso, arg, TL_ISO_S_LEN); iso[TL_ISO_S_LEN] = '\0';   // arg is exactly 20 chars after validation
    snprintf(out, sizeof(out), "%s,%s,%s", TL_RSP_ACK, TL_CMD_SET, iso);
    reply(src, out);
  } else if (strcmp(body, TL_CMD_TEMP) == 0) {
    if (!rtcOk) { replyErr(src, TL_NO_RTC); return; }
    int tc;
    if (!rtcTemp100(tc)) { replyErr(src, TL_ERR_I2C); return; }
    snprintf(out, sizeof(out), "%s,%d", TL_RSP_TEMP, tc);
    reply(src, out);
  } else {
    replyErr(src, TL_ERR_UNKNOWN);
  }
}

static void processLine(Src src, LineReader& rd) {
  if (rd.tooLong) {
    Serial.printf("# rx %s <overlong line discarded>\n", srcName(src));
    if (src == SRC_TL) ledBlink(LED_GARBAGE_MS);
    replyErr(src, TL_ERR_TOOLONG);
    rd.done();
    return;
  }
  Serial.printf("# rx %s %s\n", srcName(src), rd.buf);
  char body[TL_MAX_LINE];
  TlParse p = tl_parse_line(rd.buf, body, sizeof(body));
  rd.done();   // body is copied; free the reader before a possibly long GET
  if (src == SRC_TL) {
    if (p == TL_PARSE_OK) hbClaim();
    else ledBlink(LED_GARBAGE_MS);
  }
  switch (p) {
    case TL_PARSE_OK:      break;
    case TL_PARSE_NOCK:    if (src == SRC_TL) { replyErr(src, TL_ERR_CKSUM); return; } break;  // USB console: bench convenience
    case TL_PARSE_BADCK:   replyErr(src, TL_ERR_CKSUM); return;
    case TL_PARSE_TOOLONG: replyErr(src, TL_ERR_TOOLONG); return;
    default:               replyErr(src, TL_ERR_UNKNOWN); return;
  }
  ledBlink();
  handleBody(src, body);
}

// ---- Arduino entry points ----
void setup() {
  pinMode(LED_PIN, OUTPUT);
  digitalWrite(LED_PIN, HIGH);   // off
  Serial.begin(115200);
  Serial.setTxTimeoutMs(0);      // never block on debug output when no USB host is attached
  TL.begin(TL_BAUD, SERIAL_8N1, TL_BRIDGE_RX_PIN, TL_BRIDGE_TX_PIN);
  Wire.begin(TL_BRIDGE_SDA_PIN, TL_BRIDGE_SCL_PIN);
  Wire.setClock(I2C_HZ);
  Serial.println("# boot rtc_bridge " BRIDGE_FW_VERSION);
  rtcTryInit(true);
}

void loop() {
  tlRd.feed(TL);
  usbRd.feed(Serial);
  if (tlRd.ready)  processLine(SRC_TL, tlRd);
  if (usbRd.ready) processLine(SRC_USB, usbRd);

  if (!rtcOk && millis() - lastRtcTry >= RTC_RETRY_MS) rtcTryInit(false);   // hot-plug tolerant
  hbService();
  ledService();

  uint32_t now = millis();
  if (now - lastRxReport >= RX_REPORT_MS) {
    lastRxReport = now;
    if (tlRd.rxBytes != lastRxReported) {
      lastRxReported = tlRd.rxBytes;
      Serial.printf("# tl rx_bytes=%lu\n", (unsigned long)lastRxReported);
    }
  }
}
