// sdfs.h: microSD mount + the PC-facing SD file service (DF, LS, GET, RM).
// Reusable and permanent: keep it in every future logger firmware. Spec: docs/PROTOCOL.md section 2.
#pragma once
#include <stdbool.h>
#include <stdint.h>

bool sdfs_begin();                         // SPI + SD.begin (20 MHz, falls back to 4 MHz). Prints "# " info.
bool sdfs_ok();
bool sdfs_ensure_dir(const char* path);    // mkdir if missing
bool sdfs_path_valid(const char* path);    // absolute, <= 96 chars, no ".."
void sdfs_set_locked_path(const char* path);   // file another module has open: RM refuses it (nullptr = none)
void sdfs_register_commands();             // registers DF LS GET RM with the console
