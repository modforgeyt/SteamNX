/* SteamNX - reads a Windows program's import table.
 * Copyright (C) 2026 Modforge (SteamNX). LGPL-2.1-or-later, see LICENSE-LGPL-2.1. */
#ifndef PE_SCAN_H
#define PE_SCAN_H

/* 1 if the program at path imports (or delay-loads) steam_api.dll or
 * steam_api64.dll, 0 if it doesn't, -1 if it couldn't be read as a PE file. */
int pe_imports_steam_api(const char *path);

/* 32 for an x86 program, 64 for x86-64, 0 for another kind, -1 if it
 * couldn't be read as a PE file. */
int pe_machine(const char *path);

#endif
