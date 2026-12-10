// Logger firmware, stage 1 (DS3231_rtc_uart): time sources + SD key test over USB serial.
// Freematics ONE+ Model A (ESP32). Contracts: docs/PROTOCOL.md, docs/SD_FORMAT.md.
// WiFi credentials come from include/secrets.h (git-ignored), through timesync.cpp.
#include <Arduino.h>
#include <WiFi.h>
#include "bridge.h"
#include "clock.h"
#include "console.h"
#include "keytest.h"
#include "sdfs.h"
#include "timesync.h"

#ifndef LOGGER_FW_VERSION
#define LOGGER_FW_VERSION "0.0.0"
#endif

// ---- Configuration ----
#define WIFI_TIMEOUT_MS     20000
#define NTP_TIMEOUT_MS      15000
#define NTP_RESYNC_MS       5000     // SYNC command: longer than the ~2 s RTC work, but bounded

// ---- Status helpers ----
static void print_status(const char* word) {
  char iso[25]; clock_now_iso_ms(iso);
  Serial.printf("STATUS %s fw=%s source=%s time=%s sd=%s bridge=%s\n", word, LOGGER_FW_VERSION,
                clock_source_name(), iso, sdfs_ok() ? "OK" : "FAIL", bridge_state_name(bridge_state()));
}

// ---- Commands ----
static void cmd_hello(const char*, char*) {
  char iso[25]; clock_now_iso_ms(iso);
  Serial.printf("OK HELLO fw=%s source=%s time=%s sd=%s bridge=%s\n", LOGGER_FW_VERSION,
                clock_source_name(), iso, sdfs_ok() ? "OK" : "FAIL", bridge_state_name(bridge_state()));
}

static void cmd_time(const char*, char*) {
  char iso[25]; clock_now_iso_ms(iso);
  Serial.printf("OK TIME %s source=%s\n", iso, clock_source_name());
}

static void cmd_rtc(const char*, char*) {
  if (bridge_state() != BRIDGE_RTC_OK) { Serial.printf("ERR RTC %s\n", bridge_state() == BRIDGE_NO_RTC ? "nortc" : "nobridge"); return; }
  RtcReading r;
  if (!ts_read_rtc(&r)) { Serial.printf("ERR RTC %s\n", bridge_last_error()); return; }
  Serial.printf("OK RTC %s status=%s sys_minus_rtc_ms=%d\n", r.t.iso, r.t.osf ? "OSF" : "OK", (int)r.sys_minus_rtc_ms);
}

static void cmd_sync(const char*, char*) {
  bool ntp = ts_wifi_connected() && ts_ntp_resync(NTP_RESYNC_MS);
  const char* rtc_set = "SKIP";
  if (ntp && bridge_state() == BRIDGE_RTC_OK) rtc_set = bridge_set_next_second() ? "OK" : "FAIL";
  char diff[16] = "NA";                       // NA: no bridge/RTC to compare with
  RtcReading r;
  if (bridge_state() == BRIDGE_RTC_OK && ts_read_rtc(&r)) snprintf(diff, sizeof(diff), "%d", (int)r.sys_minus_rtc_ms);
  Serial.printf("OK SYNC source=%s ntp=%s rtc_set=%s sys_minus_rtc_ms=%s\n", clock_source_name(),
                ntp ? "OK" : "FAIL", rtc_set, diff);
  ts_take_sync_event();                        // this sync is already reported
  print_status("sync");
}

static int s_devtype = 0;

static void cmd_bridge(const char*, char*) {
  BridgeState b = bridge_detect(s_devtype);
  if (b != BRIDGE_NO_BRIDGE) {
    BridgeTime t;
    if (!bridge_get(&t)) console_debugf("bridge get failed: %s", bridge_last_error());
  }
  int rx, tx; bridge_pins(&rx, &tx);
  Serial.printf("OK BRIDGE state=%s rx=%d tx=%d rx_bytes=%u\n", bridge_state_name(bridge_state()), rx, tx, (unsigned)bridge_rx_bytes());
}

static bool tlraw_pin_ok(int p, bool is_rx) {
  if (is_rx) return p == 34 || p == 32 || p == 33 || p == 26;
  return p == 26 || p == 33 || p == 32;
}

static void cmd_tlraw(const char*, char* args) {
  int rx = -1, tx = -1;
  if (sscanf(args, "%d %d", &rx, &tx) != 2 || !tlraw_pin_ok(rx, true) || !tlraw_pin_ok(tx, false) || rx == tx) {
    Serial.println("ERR TLRAW badarg"); return;
  }
  char hex[2 * 32 + 1], ascii[40];
  bridge_probe_raw(rx, tx, hex, sizeof(hex), ascii, sizeof(ascii));
  Serial.printf("OK TLRAW rx=%d tx=%d rx_bytes=%u first=%s ascii=\"%s\"\n", rx, tx, (unsigned)bridge_rx_bytes(), hex, ascii);
}

// ---- Boot ----
static void boot_time_sources() {
  // 4. Bridge: wait for it to boot, then PING (detecting the pin map first).
  delay(TL_POWERUP_WAIT_MS);
  BridgeState b = bridge_detect(s_devtype);
  console_debugf("bridge %s fw=%s", bridge_state_name(b), bridge_fw());

  bool rtc_applied = false;
  if (b == BRIDGE_RTC_OK) {
    RtcReading r;
    if (!ts_read_rtc(&r)) console_debugf("rtc read failed: %s", bridge_last_error());
    else if (r.t.osf) console_debugf("rtc OSF (not trusted)");
    else { ts_apply_rtc(r); ts_mark_rtc_offset(); rtc_applied = true; console_debugf("rtc time=%s applied", r.t.iso); }
  }

  // 5. WiFi + NTP
  if (!ts_wifi_connect(WIFI_TIMEOUT_MS)) { console_debugf("wifi FAIL"); return; }
  console_debugf("wifi connected ip=%s", WiFi.localIP().toString().c_str());
  ts_ntp_start();
  if (!ts_ntp_wait(NTP_TIMEOUT_MS)) { console_debugf("ntp FAIL (SNTP keeps retrying)"); return; }
  int64_t drift;
  if (rtc_applied && ts_ntp_have_drift(&drift)) console_debugf("ntp ok rtc_minus_ntp_ms=%d", (int)drift);
  else console_debugf("ntp ok");

  // 6. NTP good + DS3231 present: rewrite the DS3231 on the second edge, then verify.
  if (b == BRIDGE_RTC_OK) {
    if (!bridge_set_next_second()) { console_debugf("rtc set FAIL: %s", bridge_last_error()); return; }
    RtcReading v;
    if (ts_read_rtc(&v)) console_debugf("rtc set ok sys_minus_rtc_ms=%d", (int)v.sys_minus_rtc_ms);
    else console_debugf("rtc set sent, verify failed: %s", bridge_last_error());
  }
}

void setup() {
  console_begin();                                     // 1. USB serial, 8 KB RX buffer
  Serial.println();
  console_debugf("boot logger %s", LOGGER_FW_VERSION);
  pinMode(TL_LOGGER_PWR_PIN, OUTPUT);
  digitalWrite(TL_LOGGER_PWR_PIN, HIGH);               // 2. Molex 5 V on early (bridge boots while we do the SD)
  if (sdfs_begin()) sdfs_ensure_dir("/keytest");       // 3.
  {
    char ati[48] = "";
    s_devtype = bridge_coproc_ati(ati, sizeof(ati));
    Serial.printf("# coproc ati=\"%s\" devtype=%d\n", ati, s_devtype);
  }
  sdfs_register_commands();
  keytest_register();
  static const ConsoleCmd cmds[] = {
    {"HELLO", cmd_hello, true}, {"TIME", cmd_time, true}, {"RTC", cmd_rtc, false}, {"SYNC", cmd_sync, false},
    {"BRIDGE", cmd_bridge, false}, {"TLRAW", cmd_tlraw, false},
  };
  console_add(cmds, sizeof(cmds) / sizeof(cmds[0]));

  boot_time_sources();                                 // 4-7 (bounded blocking is fine in setup)
  ts_take_sync_event();
  print_status("ready");                               // 8.
}

void loop() {
  console_poll();       // drain USB serial first: key-test bytes must never wait behind SD work
  keytest_poll();
  if (!keytest_active() && ts_take_sync_event()) print_status("sync");   // hourly SNTP re-sync
}
