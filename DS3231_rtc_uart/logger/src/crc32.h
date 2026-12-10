// crc32.h: CRC-32/ISO-HDLC (same as Python zlib.crc32). Host-testable, no Arduino headers.
#pragma once
#include <stdint.h>
#include <stddef.h>

static inline uint32_t crc32_update(uint32_t crc, const uint8_t* data, size_t len) {
  static uint32_t table[256];
  static bool ready = false;
  if (!ready) {                                  // 1 KB table, built on first use
    for (uint32_t i = 0; i < 256; i++) {
      uint32_t c = i;
      for (int k = 0; k < 8; k++) c = (c & 1) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
      table[i] = c;
    }
    ready = true;
  }
  crc = ~crc;
  for (size_t i = 0; i < len; i++) crc = table[(crc ^ data[i]) & 0xFF] ^ (crc >> 8);
  return ~crc;
}
// Usage: crc = 0; crc = crc32_update(crc, buf, n); ... (the running value is the final CRC)
