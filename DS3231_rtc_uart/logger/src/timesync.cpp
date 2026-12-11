#include "timesync.h"
#include <Arduino.h>
#include <WiFi.h>
#include <sys/time.h>
#include "ntpmulti.h"
#include "esp_timer.h"
#include "clock.h"
#include "console.h"
#include "timeutil.h"

#if defined(WIFI_SSID) && defined(WIFI_PASSWORD)
// provided on the command line (build checks)
#elif __has_include("secrets.h")
#include "secrets.h"
#else
#error "Copy include/secrets.example.h to include/secrets.h and fill in your WiFi"
#endif

// ---- Configuration ----
#define NTP_RESYNC_MS      (60UL * 60UL * 1000UL)   // periodic sync
#define NTP_RETRY_MS       60000UL                 // after a failed sync
#define NTP_RETRY_MAX      5                       // failed retries before falling back to the hourly period
#define NTP_STEP_LIMIT_US  5000        // offsets beyond +-5 ms are stepped, smaller ones slewed (after the first sync)

// ---- State ----
static int64_t s_rtc_offset_us = 0;            // (RTC-derived system time) - esp_timer, when marked
static bool s_rtc_offset_valid = false;
static bool s_drift_pending = false;
static int64_t s_drift_ms = 0;
static bool s_drift_ready = false;

// ---- DS3231 -> system clock ----
bool ts_read_rtc(RtcReading* r) {
  if (!bridge_get(&r->t)) return false;
  // System time at the edge instant = now - (time since the edge), compared with the DS3231 second.
  int64_t sys_at_edge = clock_now_us() - (esp_timer_get_time() - r->t.edge_us);
  int64_t d = sys_at_edge - r->t.epoch * 1000000LL;
  r->sys_minus_rtc_ms = (d >= 0 ? d + 500 : d - 500) / 1000;
  return true;
}

void ts_apply_rtc(const RtcReading& r) {
  // The reply marks a second boundary: at r.t.edge_us the time was exactly r.t.epoch.000.
  clock_set_us(r.t.epoch * 1000000LL + (esp_timer_get_time() - r.t.edge_us));
  clock_set_source(SRC_RTC);
}

void ts_mark_rtc_offset() {
  s_rtc_offset_us = clock_now_us() - esp_timer_get_time();   // esp_timer is monotonic: unaffected by clock steps
  s_rtc_offset_valid = true;
  s_drift_pending = true;
}

// ---- WiFi ----
bool ts_wifi_connect(uint32_t timeout_ms) {
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  uint32_t start = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - start < timeout_ms) delay(50);
  return WiFi.status() == WL_CONNECTED;
}

bool ts_wifi_connected() { return WiFi.status() == WL_CONNECTED; }

// ---- NTP ----
// Scheduling lives here; the sampling is in ntpmulti.cpp. All of it runs from loop() or a command, never from a callback.
static uint32_t s_next_sync_ms = 0;
static int s_fail_count = 0;
static bool s_have_sync = false;               // a sync has succeeded since boot (the first one always steps)
static bool s_was_connected = false;
static bool s_sync_pending = true;             // due now (boot sync happens right after WiFi connects)

static bool due(uint32_t t) { return (int32_t)(millis() - t) >= 0; }

void ts_ntp_init() { setenv("TZ", "UTC0", 1); tzset(); }

// Step for the first sync and big offsets; slew small ones so timestamps never jump back.
static const char* apply_offset(int64_t offset_us) {
  bool step = !s_have_sync || offset_us > NTP_STEP_LIMIT_US || offset_us < -NTP_STEP_LIMIT_US;
  if (!step) {
    struct timeval d;
    d.tv_sec = (time_t)(offset_us / 1000000LL);
    d.tv_usec = (suseconds_t)(offset_us % 1000000LL);
    if (adjtime(&d, nullptr) == 0) return "slew";
  }
  clock_set_us(clock_now_us() + offset_us);
  return "step";
}

bool ts_ntp_sync(TsNtpInfo* info) {
  memset(info, 0, sizeof(*info));
  info->applied = "none";
  NtpResult r;
  s_was_connected = ts_wifi_connected();         // this sync covers a pending reconnect
  if (s_was_connected) r = ntpm_sync();
  else { memset(&r, 0, sizeof(r)); r.n_total = NTPM_SAMPLES; }
  info->res = r;
  info->server = r.ok ? ntpm_server_name(r.server) : "none";
  if (!r.ok) {
    s_fail_count++;
    s_next_sync_ms = millis() + (s_fail_count <= NTP_RETRY_MAX ? NTP_RETRY_MS : NTP_RESYNC_MS);
    s_sync_pending = false;
    console_debugf("ntp FAIL samples=%d/%d", r.n_ok, r.n_total);
    return false;
  }
  bool first = !s_have_sync;
  info->applied = apply_offset(r.offset_us);
  if (s_drift_pending && s_rtc_offset_valid && first) {
    int64_t ntp_off = clock_now_us() - esp_timer_get_time();
    s_drift_ms = (s_rtc_offset_us - ntp_off) / 1000;
    s_drift_ready = true;
    s_drift_pending = false;
  }
  s_have_sync = true;
  clock_set_source(SRC_NTP);
  s_fail_count = 0;
  s_sync_pending = false;
  s_next_sync_ms = millis() + NTP_RESYNC_MS;
  char line[128];
  ts_ntp_fmt(info, line, sizeof(line));
  console_debugf("ntp ok %s", line);
  return true;
}

void ts_ntp_fmt(const TsNtpInfo* i, char* out, size_t n) {
  snprintf(out, n, "offset_ms=%+.1f delay_ms=%.1f server=%s stratum=%d samples=%d/%d spread_ms=%.1f",
           i->res.offset_us / 1000.0, i->res.delay_us / 1000.0, i->server, i->res.stratum,
           i->res.n_ok, i->res.n_total, i->res.spread_us / 1000.0);
}

bool ts_ntp_due(bool allowed) {
  bool conn = ts_wifi_connected();
  if (conn && !s_was_connected) s_sync_pending = true;          // WiFi reconnect: sync again
  s_was_connected = conn;
  if (!allowed || !conn) return false;                          // key test active, or nothing to sync with
  return s_sync_pending || due(s_next_sync_ms);
}

bool ts_ntp_have_drift(int64_t* v) {
  if (!s_drift_ready) return false;
  *v = s_drift_ms;
  return true;
}
