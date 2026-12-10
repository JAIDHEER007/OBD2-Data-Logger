// timesync.h: time-source logic. DS3231 (via the bridge) -> system clock, WiFi + NTP -> system clock,
// system clock -> DS3231. Priority is NTP, then DS3231, then unsynced (flagged, never hidden).
#pragma once
#include <stdint.h>
#include "bridge.h"

struct RtcReading {
  BridgeTime t;
  int64_t sys_minus_rtc_ms;     // system clock minus the DS3231 at the same instant (2 ms-ish resolution)
};

bool ts_read_rtc(RtcReading* r);                 // fresh GET on the seconds edge; false -> bridge_last_error()
void ts_apply_rtc(const RtcReading& r);          // set the system clock from it; source = RTC
void ts_mark_rtc_offset();                       // remember "RTC-derived time minus esp_timer" for the NTP drift report

bool ts_wifi_connect(uint32_t timeout_ms);       // STA connect; false on timeout. Never prints the password.
bool ts_wifi_connected();
void ts_ntp_start();                             // SNTP on pool.ntp.org + time.google.com, UTC
bool ts_ntp_wait(uint32_t timeout_ms);           // true once an NTP sync has completed (source = NTP)
bool ts_ntp_resync(uint32_t timeout_ms);         // restart SNTP and wait for a fresh sync
bool ts_ntp_have_drift(int64_t* rtc_minus_ntp_ms);   // drift measured at the first NTP sync after ts_mark_rtc_offset()
bool ts_take_sync_event();                       // true once per NTP sync since the last call
