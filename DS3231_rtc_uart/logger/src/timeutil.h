// timeutil.h: pure time formatting helpers (no Arduino headers, host-testable with g++).
// Everything is UTC. Hand-written (no snprintf/gmtime_r) so it is cheap on small task stacks.
#pragma once
#include <stdint.h>
#include <stddef.h>

// Days since 1970-01-01 for a proleptic Gregorian date (Howard Hinnant's algorithm).
static inline int64_t tu_days_from_civil(int64_t y, unsigned m, unsigned d) {
  y -= m <= 2;
  const int64_t era = (y >= 0 ? y : y - 399) / 400;
  const unsigned yoe = (unsigned)(y - era * 400);
  const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + (int64_t)doe - 719468;
}

static inline void tu_civil_from_days(int64_t z, int* y, int* m, int* d) {
  z += 719468;
  const int64_t era = (z >= 0 ? z : z - 146096) / 146097;
  const unsigned doe = (unsigned)(z - era * 146097);
  const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  const int64_t yy = (int64_t)yoe + era * 400;
  const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
  const unsigned mp = (5 * doy + 2) / 153;
  *d = (int)(doy - (153 * mp + 2) / 5 + 1);
  *m = (int)(mp < 10 ? mp + 3 : mp - 9);
  *y = (int)(yy + (*m <= 2));
}

static inline int64_t tu_epoch_from_civil(int Y, int M, int D, int h, int m, int s) {
  return tu_days_from_civil(Y, (unsigned)M, (unsigned)D) * 86400 + h * 3600 + m * 60 + s;
}

static inline void tu_put(char* o, int v, int digits) {
  for (int i = digits - 1; i >= 0; i--) { o[i] = (char)('0' + v % 10); v /= 10; }
}

// "YYYY-MM-DDTHH:MM:SSZ" (20 chars + NUL, out >= 21 bytes)
static inline void tu_format_iso_s(int64_t sec, char* out) {
  int64_t days = sec / 86400; int64_t rem = sec % 86400;
  if (rem < 0) { rem += 86400; days--; }
  int Y, M, D; tu_civil_from_days(days, &Y, &M, &D);
  tu_put(out, Y, 4); out[4] = '-'; tu_put(out + 5, M, 2); out[7] = '-'; tu_put(out + 8, D, 2);
  out[10] = 'T'; tu_put(out + 11, (int)(rem / 3600), 2); out[13] = ':';
  tu_put(out + 14, (int)(rem % 3600 / 60), 2); out[16] = ':'; tu_put(out + 17, (int)(rem % 60), 2);
  out[19] = 'Z'; out[20] = '\0';
}

// "YYYY-MM-DDTHH:MM:SS.mmmZ" (24 chars + NUL, out >= 25 bytes) from microseconds since the epoch
static inline void tu_format_iso_ms(int64_t us, char* out) {
  int64_t sec = us / 1000000; int64_t frac = us % 1000000;
  if (frac < 0) { frac += 1000000; sec--; }
  tu_format_iso_s(sec, out);                  // writes 20 chars + NUL
  out[19] = '.'; tu_put(out + 20, (int)(frac / 1000), 3); out[23] = 'Z'; out[24] = '\0';
}

// Unsigned decimal, no NUL. Returns the number of chars written.
static inline size_t tu_utoa(char* out, uint32_t v) {
  char tmp[10]; size_t n = 0;
  do { tmp[n++] = (char)('0' + v % 10); v /= 10; } while (v);
  for (size_t i = 0; i < n; i++) out[i] = tmp[n - 1 - i];
  return n;
}
