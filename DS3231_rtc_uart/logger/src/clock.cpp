#include "clock.h"
#include <Arduino.h>
#include <sys/time.h>
#include "timeutil.h"

static volatile ClockSource s_source = SRC_NONE;   // written from the SNTP task too

ClockSource clock_source() { return s_source; }
void clock_set_source(ClockSource s) { s_source = s; }

const char* clock_source_name() {
  switch (s_source) {
    case SRC_NTP: return "NTP";
    case SRC_RTC: return "RTC";
    default:      return "NONE";
  }
}

int64_t clock_now_us() {
  struct timeval tv;
  gettimeofday(&tv, nullptr);
  return (int64_t)tv.tv_sec * 1000000LL + tv.tv_usec;
}

void clock_set_us(int64_t us) {
  struct timeval tv;
  tv.tv_sec = (time_t)(us / 1000000LL);
  tv.tv_usec = (suseconds_t)(us % 1000000LL);
  settimeofday(&tv, nullptr);
}

void clock_now_iso_ms(char* out) { tu_format_iso_ms(clock_now_us(), out); }
