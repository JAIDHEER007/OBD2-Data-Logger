#include "timesync.h"
#include <Arduino.h>
#include <WiFi.h>
#include "esp_sntp.h"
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
#define NTP_SERVER_1   "pool.ntp.org"
#define NTP_SERVER_2   "time.google.com"

// ---- State ----
static volatile uint32_t s_sync_count = 0;     // incremented by the SNTP callback (lwIP task)
static uint32_t s_events_seen = 0;
static int64_t s_rtc_offset_us = 0;            // (RTC-derived system time) - esp_timer, when marked
static bool s_rtc_offset_valid = false;
static volatile bool s_drift_pending = false;
static volatile int64_t s_drift_ms = 0;
static volatile bool s_drift_ready = false;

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
  s_rtc_offset_us = clock_now_us() - esp_timer_get_time();   // esp_timer is monotonic: unaffected by SNTP steps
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
static void on_sync(struct timeval*) {
  // Runs in the lwIP task right after SNTP stepped the system clock.
  if (s_drift_pending && s_rtc_offset_valid) {
    int64_t ntp_off = clock_now_us() - esp_timer_get_time();
    s_drift_ms = (s_rtc_offset_us - ntp_off) / 1000;
    s_drift_ready = true;
    s_drift_pending = false;
  }
  clock_set_source(SRC_NTP);
  s_sync_count = s_sync_count + 1;
}

void ts_ntp_start() {
  setenv("TZ", "UTC0", 1); tzset();
  sntp_set_time_sync_notification_cb(on_sync);
  configTime(0, 0, NTP_SERVER_1, NTP_SERVER_2);
}

bool ts_ntp_wait(uint32_t timeout_ms) {
  uint32_t start = millis();
  while (millis() - start < timeout_ms) {
    if (s_sync_count > 0 || esp_sntp_get_sync_status() == SNTP_SYNC_STATUS_COMPLETED) {
      if (s_sync_count == 0) clock_set_source(SRC_NTP);
      return true;
    }
    delay(20);
  }
  return false;
}

bool ts_ntp_resync(uint32_t timeout_ms) {
  uint32_t before = s_sync_count;
  esp_sntp_restart();
  uint32_t start = millis();
  while (millis() - start < timeout_ms) {
    if (s_sync_count != before) return true;
    delay(20);
  }
  return false;
}

bool ts_ntp_have_drift(int64_t* v) {
  if (!s_drift_ready) return false;
  *v = s_drift_ms;
  return true;
}

bool ts_take_sync_event() {
  uint32_t c = s_sync_count;
  if (c == s_events_seen) return false;
  s_events_seen = c;
  return true;
}
