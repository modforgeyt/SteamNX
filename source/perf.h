/* SteamNX - per-game speed settings, written in Autorun's own per-game files
 * beside the program: <name>.wine-nx.txt (key=value lines, which Autorun's
 * launcher also edits; every line SteamNX doesn't manage is kept) and, for the
 * Box64 preset, <name>.box64.txt.
 * Copyright (C) 2026 Modforge (SteamNX). LGPL-2.1-or-later, see LICENSE-LGPL-2.1. */
#ifndef STEAMNX_PERF_H
#define STEAMNX_PERF_H
#include <stddef.h>

enum perf_preset { PERF_DEFAULT, PERF_FAST, PERF_FASTEST, PERF_COMPATIBLE, PERF_BOX64, PERF_LOW_MEMORY, PERF_COUNT };
enum perf_d3d { PERF_D3D_DXVK, PERF_D3D_WINE, PERF_D3D_DXVK_VKD3D };

struct perf_state {
    int preset;   /* a perf_preset; -1 the settings were changed elsewhere (Autorun's own menu); -2 unreadable */
    int chosen;   /* a preset was picked, by SteamNX or by the player */
    int d3d;      /* a perf_d3d, -2 unreadable */
    int cap30;    /* frame-limit=30 */
    int fsr;      /* upscaling=fsr */
    int own_box64; /* a .box64.txt that SteamNX didn't write */
};

const char *perf_name(int preset);
const char *perf_about(int preset);
int perf_read(const char *exe, struct perf_state *);
/* 1 when saved. why gets a note for the player, or "" */
int perf_set_preset(const char *exe, int preset, char *why, size_t whylen);
int perf_set_d3d(const char *exe, int d3d);
int perf_set_cap30(const char *exe, int on);
int perf_set_fsr(const char *exe, int on);
/* Before a game's first start from SteamNX, unless a preset was already
 * picked or the game has settings of its own: the Fast preset (1), or for a
 * big game Low memory with FSR upscaling, 30 frames a second and, for Unity
 * and Source games with no launch options yet, a 960x540 picture (2).
 * 0 when nothing was changed. */
int perf_auto(const char *exe, int big);

/* The Autorun on the card runs games through Box64 (autorun_env.h): presets
 * then also write Box64's own options, which that build reads, and graphics
 * follow its rules (Wine's Direct3D unless d3d=dxvk). */
void perf_set_box64_only(int on);
/* 1 when the game's file asks for Box64 (cpu=box64). */
int perf_uses_box64(const char *exe);
/* Before a start on a Box64 build: a preset picked earlier, still as SteamNX
 * set it, gets the Box64 options it stands for. 1 when the file was written. */
int perf_sync_box64(const char *exe);

/* The game's Address space set in Autorun (address-space=): 1 the low 4 GB,
 * 0 anywhere, -1 not set. */
int perf_address_space(const char *exe);

/* For tests: key=value editing with Autorun's rules (keys in any case,
 * spaces around '=' allowed, every other line kept). */
int perf_kv_get(const char *text, const char *key, char *out, size_t cap);
int perf_kv_set(char *text, size_t cap, const char *key, const char *value);
#endif
