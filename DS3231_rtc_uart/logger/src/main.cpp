// Logger firmware, stage 1 (DS3231_rtc_uart): time sources + SD key test over USB serial.
// Freematics ONE+ Model A (ESP32). Contracts: docs/PROTOCOL.md, docs/SD_FORMAT.md.
// WiFi credentials come from include/secrets.h (git-ignored), through timesync.cpp.
#include <Arduino.h>
#include <WiFi.h>
#include "bridge.h"
#include "clock.h"
#include "console.h"
#include "hotplug.h"
#include "keytest.h"
#include "molexpwr.h"
#include "sdfs.h"
#include "timesync.h"

#ifndef LOGGER_FW_VERSION
#define LOGGER_FW_VERSION "0.0.0"
#endif

// ---- Configuration ----
#define WIFI_TIMEOUT_MS     20000

// ---- Status helpers ----
static void print_status(const char* word) {
  char iso[25]; clock_now_iso_ms(iso);
  Serial.printf("STATUS %s fw=%s source=%s time=%s sd=%s bridge=%s\n", word, LOGGER_FW_VERSION,
                clock_source_name(), iso, sdfs_ok() ? "OK" : "FAIL", bridge_state_name(bridge_state()));
}

// ---- Commands ----
static void cmd_hello(const char*, char*) {
  char iso[25]; clock_now_iso_ms(iso);
  Serial.printf("OK HELLO fw=%s source=%s time=%s sd=%s bridge=%s bridge_pwr=%s\n", LOGGER_FW_VERSION,
                clock_source_name(), iso, sdfs_ok() ? "OK" : "FAIL", bridge_state_name(bridge_state()),
                molex_power_is_on() ? "on" : "off");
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
  TsNtpInfo ni;
  bool ntp = ts_ntp_sync(&ni);
  const char* rtc_set = "SKIP";
  if (ntp && bridge_state() == BRIDGE_RTC_OK) { int64_t d; bool dok; rtc_set = hp_rtc_resync(&d, &dok) ? "OK" : "FAIL"; }   // counts for the 30 min re-set limit
  char diff[16] = "NA";                       // NA: no bridge/RTC to compare with
  RtcReading r;
  if (bridge_state() == BRIDGE_RTC_OK && ts_read_rtc(&r)) snprintf(diff, sizeof(diff), "%d", (int)r.sys_minus_rtc_ms);
  Serial.printf("OK SYNC source=%s ntp=%s rtc_set=%s sys_minus_rtc_ms=%s\n", clock_source_name(),
                ntp ? "OK" : "FAIL", rtc_set, diff);
  print_status("sync");
}

// NTP: a multi-sample sync now, without the RTC work (busy during the key test: the console refuses it).
static void cmd_ntp(const char*, char*) {
  if (!ts_wifi_connected()) { Serial.println("ERR NTP nowifi"); return; }
  TsNtpInfo ni;
  if (!ts_ntp_sync(&ni)) { Serial.println("ERR NTP fail"); return; }
  char line[128]; ts_ntp_fmt(&ni, line, sizeof(line));
  Serial.printf("OK NTP %s applied=%s\n", line, ni.applied);
}

static int s_devtype = 0;

static void cmd_bridge(const char*, char*) {
  molex_power_on();                            // soft start (no-op if already on)
  delay(TL_POWERUP_WAIT_MS);                   // let the bridge boot
  hp_attach(true, false);                      // forced attach: pin-map detect + the normal attach procedure; powers off if nothing answers
  int rx, tx; bridge_pins(&rx, &tx);
  Serial.printf("OK BRIDGE state=%s rx=%d tx=%d rx_bytes=%u power=%s\n", bridge_state_name(bridge_state()), rx, tx,
                (unsigned)bridge_rx_bytes(), molex_power_is_on() ? "on" : "off");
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
  // 4. Bridge: wait for it to boot, then detect the pin map + PING and run the attach procedure
  //    (RTC -> system clock when there is no NTP yet).
  delay(TL_POWERUP_WAIT_MS);
  hp_begin(s_devtype);
  hp_attach(true, false);
  BridgeState b = bridge_state();
  bool rtc_applied = (clock_source() == SRC_RTC);

  // 5. WiFi + NTP
  ts_ntp_init();
  if (!ts_wifi_connect(WIFI_TIMEOUT_MS)) { console_debugf("wifi FAIL"); return; }
  console_debugf("wifi connected ip=%s", WiFi.localIP().toString().c_str());
  TsNtpInfo ni;
  if (!ts_ntp_sync(&ni)) return;                       // the scheduler retries in 60 s
  int64_t drift;
  if (rtc_applied && ts_ntp_have_drift(&drift)) console_debugf("rtc_minus_ntp_ms=%d", (int)drift);

  // 6. NTP good + DS3231 present: rewrite the DS3231 on the second edge, then verify.
  if (b == BRIDGE_RTC_OK) {
    int64_t d; bool dok;
    if (!hp_rtc_resync(&d, &dok)) { console_debugf("rtc set FAIL: %s", bridge_last_error()); return; }
    if (dok) console_debugf("rtc set ok sys_minus_rtc_ms=%d", (int)d);
    else console_debugf("rtc set sent, verify failed: %s", bridge_last_error());
  }
}

void setup() {
  console_begin();                                     // 1. USB serial, 8 KB RX buffer
  Serial.println();
  console_debugf("boot logger %s", LOGGER_FW_VERSION);
  molex_power_on();                                    // 2. Molex 5 V on early, soft start (bridge boots while we do the SD)
  if (sdfs_begin()) sdfs_ensure_dir("/keytest");       // 3.
  {
    char ati[48] = "";
    s_devtype = bridge_coproc_ati(ati, sizeof(ati));
    Serial.printf("# coproc ati=\"%s\" devtype=%d\n", ati, s_devtype);
  }
  sdfs_register_commands();
  keytest_register();
  static const ConsoleCmd cmds[] = {
    {"HELLO", cmd_hello, true}, {"TIME", cmd_time, true}, {"RTC", cmd_rtc, false}, {"SYNC", cmd_sync, false}, {"NTP", cmd_ntp, false},
    {"BRIDGE", cmd_bridge, false}, {"TLRAW", cmd_tlraw, false},
  };
  console_add(cmds, sizeof(cmds) / sizeof(cmds[0]));

  boot_time_sources();                                 // 4-7 (bounded blocking is fine in setup)
  print_status("ready");                               // 8.
}

void loop() {
  console_poll();       // drain USB serial first: key-test bytes must never wait behind SD work
  keytest_poll();
  hp_poll();            // background TL reader, hot-plug state machine, queued STATUS lines
  if (ts_ntp_due(!keytest_active())) {               // multi-sample NTP: hourly, retry, WiFi reconnect; deferred during the key test
    TsNtpInfo ni;
    if (ts_ntp_sync(&ni)) {
      hp_ntp_synced();                                 // re-set the DS3231 (at most every 30 min)
      char off[16], dl[16];
      snprintf(off, sizeof(off), "%+.1f", ni.res.offset_us / 1000.0);
      snprintf(dl, sizeof(dl), "%.1f", ni.res.delay_us / 1000.0);
      hp_queue_status("STATUS ntp offset_ms=%s delay_ms=%s server=%s samples=%d", off, dl, ni.server, ni.res.n_ok);
      print_status("sync");
    }
  }
}
