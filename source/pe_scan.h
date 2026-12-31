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

/* What the headers say about where and how the program starts. */
struct pe_info {
    int ok;                     /* read as a PE file */
    int machine;                /* 32, 64, or 0 for another kind */
    unsigned long long image_base;
    unsigned int image_size, entry_rva, relocs, sections;
    int relocs_stripped, dynamic_base;
    int needs_low;              /* can't be moved from its address in the low 4 GB (Autorun's rule) */
    char entry_section[9];      /* name of the section the entry point is in, "" if none */
    int entry_last;             /* that section is the last one */
    int steam_wrapped;          /* the entry point is in .bind: Steam's own copy protection */
};
/* 1 when path was read; info is zeroed otherwise. */
int pe_info_read(const char *path, struct pe_info *info);

#endif
