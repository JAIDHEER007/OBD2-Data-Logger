// ntpmulti_math.h: pure NTP maths (no Arduino, no I/O), so it can be host-tested with g++.
// Timestamps are int64 microseconds since the unix epoch. NTP wire format: 32.32 fixed point since 1900.
#pragma once
#include <stdint.h>
#include <string.h>

#define NTP_PKT_LEN        48
#define NTP_UNIX_OFFSET_S  2208988800ULL   // seconds from 1900-01-01 to 1970-01-01
#define NTP_MAX_DELAY_US   500000LL        // reject samples with a round trip above this

// ---- Timestamp conversion ----
// NTP seconds with the top bit set are era 0 (1968-2036); with it clear they are era 1 (2036-2104).
static inline int64_t ntpm_to_unix_us(uint32_t sec, uint32_t frac) {
  int64_t s = (int64_t)sec;
  if (!(sec & 0x80000000u)) s += 4294967296LL;
  s -= (int64_t)NTP_UNIX_OFFSET_S;
  return s * 1000000LL + (int64_t)(((uint64_t)frac * 1000000ULL + 0x80000000ULL) >> 32);
}

static inline void ntpm_from_unix_us(int64_t us, uint32_t* sec, uint32_t* frac) {
  int64_t s = us / 1000000LL, u = us % 1000000LL;
  if (u < 0) { u += 1000000LL; s--; }
  *sec = (uint32_t)((uint64_t)(s + (int64_t)NTP_UNIX_OFFSET_S) & 0xFFFFFFFFu);   // era folded away on purpose
  *frac = (uint32_t)(((uint64_t)u << 32) / 1000000ULL);
}

static inline void ntpm_put32(uint8_t* p, uint32_t v) { p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v; }
static inline uint32_t ntpm_get32(const uint8_t* p) { return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3]; }

// ---- Request ----
// Client request: LI=0, VN=4, mode=3; only the transmit timestamp (T1) is filled.
static inline void ntpm_build_request(uint8_t* pkt, int64_t t1_us) {
  memset(pkt, 0, NTP_PKT_LEN);
  pkt[0] = (0 << 6) | (4 << 3) | 3;
  uint32_t s, f; ntpm_from_unix_us(t1_us, &s, &f);
  ntpm_put32(pkt + 40, s); ntpm_put32(pkt + 44, f);
}

// ---- Reply ----
enum NtpReject {
  NTPR_OK = 0, NTPR_SHORT, NTPR_LI, NTPR_STRATUM, NTPR_MODE, NTPR_ORIGIN, NTPR_T3ZERO, NTPR_DELAY_NEG, NTPR_DELAY_BIG
};

struct NtpSample {
  int64_t offset_us;     // theta: server minus local
  int64_t delay_us;      // delta: round trip minus server processing
  uint8_t stratum;
  uint8_t server;        // index into the server list
};

// req: the 48 bytes we sent (the originate check compares the raw bytes, so no rounding can bite).
// t1_us/t4_us: local send/receive time, unix us.
static inline NtpReject ntpm_parse_reply(const uint8_t* req, const uint8_t* rep, int len, int64_t t1_us, int64_t t4_us, NtpSample* out) {
  if (len < NTP_PKT_LEN) return NTPR_SHORT;
  if ((rep[0] >> 6) == 3) return NTPR_LI;
  if ((rep[0] & 7) != 4) return NTPR_MODE;
  if (rep[1] == 0 || rep[1] >= 16) return NTPR_STRATUM;
  if (memcmp(rep + 24, req + 40, 8) != 0) return NTPR_ORIGIN;     // originate must echo our transmit
  uint32_t t3s = ntpm_get32(rep + 40), t3f = ntpm_get32(rep + 44);
  if (t3s == 0 && t3f == 0) return NTPR_T3ZERO;
  int64_t t2 = ntpm_to_unix_us(ntpm_get32(rep + 32), ntpm_get32(rep + 36));
  int64_t t3 = ntpm_to_unix_us(t3s, t3f);
  int64_t delay = (t4_us - t1_us) - (t3 - t2);
  if (delay < 0) return NTPR_DELAY_NEG;
  if (delay > NTP_MAX_DELAY_US) return NTPR_DELAY_BIG;
  out->offset_us = ((t2 - t1_us) + (t3 - t4_us)) / 2;
  out->delay_us = delay;
  out->stratum = rep[1];
  return NTPR_OK;
}

// ---- Selection ----
struct NtpResult {
  bool ok;
  int64_t offset_us;     // of the minimum-delay sample
  int64_t delay_us;
  int64_t median3_us;    // median offset of the (up to) 3 lowest-delay samples
  int64_t spread_us;     // max - min offset of those
  uint8_t server;
  uint8_t stratum;
  int n_ok, n_total;
};

static inline NtpResult ntpm_select(const NtpSample* s, int n_ok, int n_total) {
  NtpResult r; memset(&r, 0, sizeof(r));
  r.n_ok = n_ok; r.n_total = n_total;
  if (n_ok <= 0) return r;
  int idx[3] = {-1, -1, -1}, k = 0;               // indices of the 3 lowest delays, ascending
  bool used[64] = {false};
  for (; k < 3 && k < n_ok && k < 64; k++) {
    int best = -1;
    for (int i = 0; i < n_ok && i < 64; i++)
      if (!used[i] && (best < 0 || s[i].delay_us < s[best].delay_us)) best = i;
    used[best] = true; idx[k] = best;
  }
  const NtpSample& b = s[idx[0]];
  r.ok = true; r.offset_us = b.offset_us; r.delay_us = b.delay_us; r.server = b.server; r.stratum = b.stratum;
  int64_t o[3]; for (int i = 0; i < k; i++) o[i] = s[idx[i]].offset_us;
  for (int i = 0; i < k; i++) for (int j = i + 1; j < k; j++) if (o[j] < o[i]) { int64_t t = o[i]; o[i] = o[j]; o[j] = t; }
  r.spread_us = o[k - 1] - o[0];
  r.median3_us = (k == 2) ? (o[0] + o[1]) / 2 : o[k / 2];
  return r;
}
