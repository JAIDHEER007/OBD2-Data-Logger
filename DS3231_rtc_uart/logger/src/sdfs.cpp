#include "sdfs.h"
#include <Arduino.h>
#include <SPI.h>
#include <SD.h>
#include <strings.h>
extern "C" {
#include "ff.h"
}
#include "console.h"
#include "crc32.h"

// ---- Configuration ----
#define SD_CS_PIN          5            // Freematics ONE+ microSD chip select
#define SD_FAST_HZ         20000000
#define SD_SLOW_HZ         4000000
#define SD_MAX_PATH        96
#define SD_GET_CHUNK       4096

// ---- State ----
static bool s_ok = false;
static char s_locked[SD_MAX_PATH + 1] = "";
static uint8_t s_chunk[SD_GET_CHUNK];   // static: keeps the 4 KB off the task stack

// ---- Mount ----
bool sdfs_begin() {
  SPI.begin();                           // default VSPI pins: SCK 18, MISO 19, MOSI 23
  s_ok = SD.begin(SD_CS_PIN, SPI, SD_FAST_HZ);
  if (!s_ok) {
    console_debugf("sd begin at 20 MHz failed, retrying at 4 MHz");
    SD.end();
    s_ok = SD.begin(SD_CS_PIN, SPI, SD_SLOW_HZ);
  }
  if (!s_ok) { console_errorf("sd FAIL (no card or not FAT32?)"); return false; }
  const char* t = "UNKNOWN";
  switch (SD.cardType()) {
    case CARD_MMC: t = "MMC"; break;
    case CARD_SD: t = "SDSC"; break;
    case CARD_SDHC: t = "SDHC"; break;
    default: break;
  }
  console_debugf("sd OK type=%s size_mb=%llu", t, SD.cardSize() / (1024ULL * 1024ULL));
  return true;
}

bool sdfs_ok() { return s_ok; }

bool sdfs_ensure_dir(const char* path) {
  if (!s_ok) return false;
  if (SD.exists(path)) return true;
  return SD.mkdir(path);
}

bool sdfs_path_valid(const char* p) {
  size_t n = strlen(p);
  return n >= 1 && n <= SD_MAX_PATH && p[0] == '/' && strstr(p, "..") == nullptr;
}

void sdfs_set_locked_path(const char* path) {
  if (path) { strncpy(s_locked, path, SD_MAX_PATH); s_locked[SD_MAX_PATH] = '\0'; }
  else s_locked[0] = '\0';
}

// ---- Commands ----
static bool precheck(const char* cmd, const char* path) {
  if (!s_ok) { Serial.printf("ERR %s nosd\n", cmd); return false; }
  if (path && !sdfs_path_valid(path)) { Serial.printf("ERR %s badpath\n", cmd); return false; }
  return true;
}

static void cmd_df(const char* cmd, char*) {
  if (!precheck(cmd, nullptr)) return;
  const char* t = "UNKNOWN";
  switch (SD.cardType()) { case CARD_MMC: t = "MMC"; break; case CARD_SD: t = "SDSC"; break; case CARD_SDHC: t = "SDHC"; break; default: break; }
  // FatFs knows the real filesystem type. Drive "0:" is the only mounted volume.
  const char* fs = "FAT";
  FATFS* fsp = nullptr; DWORD nclst = 0;
  if (f_getfree("0:", &nclst, &fsp) == FR_OK && fsp && fsp->fs_type == FS_FAT32) fs = "FAT32";
  Serial.printf("OK DF type=%s fs=%s total_mb=%llu used_mb=%llu\n", t, fs,
                SD.totalBytes() / (1024ULL * 1024ULL), SD.usedBytes() / (1024ULL * 1024ULL));
}

static void cmd_ls(const char* cmd, char* args) {
  const char* dir = *args ? args : "/";
  if (!precheck(cmd, dir)) return;
  File d = SD.open(dir);
  if (!d) { Serial.printf("ERR %s notfound\n", cmd); return; }
  if (!d.isDirectory()) { d.close(); Serial.printf("ERR %s notdir\n", cmd); return; }
  Serial.printf("OK LS %s\n", dir);
  unsigned count = 0;
  for (File e = d.openNextFile(); e; e = d.openNextFile()) {
    if (e.isDirectory()) Serial.printf("D %s\n", e.path());
    else Serial.printf("F %s %u\n", e.path(), (unsigned)e.size());
    count++;
    e.close();
  }
  d.close();
  Serial.printf("END LS count=%u\n", count);
}

static void cmd_get(const char* cmd, char* args) {
  if (!precheck(cmd, args)) return;
  File f = SD.open(args, FILE_READ);
  if (!f) { Serial.printf("ERR %s notfound\n", cmd); return; }
  if (f.isDirectory()) { f.close(); Serial.printf("ERR %s isdir\n", cmd); return; }
  uint32_t size = (uint32_t)f.size();
  Serial.printf("OK GET %s size=%u\n", args, (unsigned)size);
  uint32_t crc = 0, sent = 0;
  while (sent < size) {
    size_t want = size - sent < SD_GET_CHUNK ? size - sent : SD_GET_CHUNK;
    size_t got = f.read(s_chunk, want);
    if (got < want) { memset(s_chunk + got, 0, want - got); }   // file shrank: keep the byte count exact
    crc = crc32_update(crc, s_chunk, want);
    Serial.write(s_chunk, want);                       // blocks only as long as the USB-UART drains
    sent += want;
  }
  f.close();
  Serial.printf("\nEND GET crc32=%08X\n", (unsigned)crc);
}

static void cmd_rm(const char* cmd, char* args) {
  if (!precheck(cmd, args)) return;
  if (s_locked[0] && strcasecmp(s_locked, args) == 0) { Serial.printf("ERR %s busy\n", cmd); return; }
  File f = SD.open(args);
  if (!f) { Serial.printf("ERR %s notfound\n", cmd); return; }
  bool isdir = f.isDirectory();
  f.close();
  if (isdir) { Serial.printf("ERR %s isdir\n", cmd); return; }
  if (SD.remove(args)) Serial.printf("OK RM %s\n", args);
  else Serial.printf("ERR %s fail\n", cmd);
}

void sdfs_register_commands() {
  static const ConsoleCmd cmds[] = {
    {"DF", cmd_df, false}, {"LS", cmd_ls, false}, {"GET", cmd_get, false}, {"RM", cmd_rm, false},
  };
  console_add(cmds, sizeof(cmds) / sizeof(cmds[0]));
}
