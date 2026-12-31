/* SteamNX - what Steam's public store page lists for a game: the minimum
 * memory, Valve Anti-Cheat and a separate account from the game's maker.
 * Copyright (C) 2026 Modforge (SteamNX). LGPL-2.1-or-later, see LICENSE-LGPL-2.1. */
#ifndef STEAMNX_REQS_H
#define STEAMNX_REQS_H
#include <stddef.h>
#include <stdint.h>

enum reqs_state { REQS_NONE, REQS_LOADING, REQS_READY, REQS_FAILED };
struct reqs_view {
    enum reqs_state state;
    unsigned int ram_mb;   /* listed minimum memory, 0 if not listed */
    int anticheat;         /* Valve Anti-Cheat is listed */
    int other_account;     /* needs an account with the game's maker */
    int single, online;    /* Steam lists Single-player / online play (PvP, co-op, MMO) */
};

void reqs_start(void);
void reqs_stop(void);
/* The game whose details are wanted now (the game page), 0 for none. */
void reqs_want(uint32_t app);
void reqs_get(uint32_t app, struct reqs_view *out);

/* For tests: reads Steam's appdetails reply. 1 when it's this game's. */
int reqs_parse(const char *json, size_t len, uint32_t app, struct reqs_view *out);
/* The memory in "Memory: 8 GB RAM", in MB, from the requirements' text. */
unsigned int reqs_memory_mb(const char *text);
#endif
