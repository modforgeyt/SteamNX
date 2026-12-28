/* SteamNX - what the Autorun on the SD card can do, read from its files.
 *
 * Copyright (C) 2026 Modforge (SteamNX). LGPL-2.1-or-later, see LICENSE-LGPL-2.1.
 *
 * Autorun's builds differ: its released test build runs games through Box64,
 * its newer ones through FEX, and their per-game settings differ with that.
 * The build is the name its runtime gives itself (nx-wow64-dynarec-248,
 * nx-amd64-fex-2640), found in the runtime NRO and kept in a small cache file
 * until the NRO changes. */
#ifndef STEAMNX_AUTORUN_ENV_H
#define STEAMNX_AUTORUN_ENV_H
#include <stddef.h>

enum { AUTORUN_NONE = -1, AUTORUN_UNKNOWN, AUTORUN_BOX64, AUTORUN_FEX };

/* The kind of Autorun at nro, and its build name in name ("" if not found).
 * cache may be NULL. AUTORUN_NONE when there is no runtime NRO. */
int autorun_build(const char *nro, const char *cache, char *name, size_t cap);
/* 1 when the files a game needs to start are there. root is sdmc:/switch/wine,
 * machine 32 or 64 (pe_machine), box64_chosen when the game is set to Box64.
 * Otherwise 0, with a sentence for the player in why. */
int autorun_ready(const char *root, int machine, int kind, int box64_chosen, char *why, size_t cap);
/* 1 when Autorun will first run its Windows components setup, before the game. */
int autorun_components_pending(const char *root);
/* The name Autorun gives a program's own log, without .log: quake3 for quake3.exe. */
int autorun_log_name(const char *exe, char *out, size_t cap);
#endif
