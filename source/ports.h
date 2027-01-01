/* SteamNX - fan-made Switch ports of games in the library, each from its own
 * author's GitHub release, started on the Steam copy's own files.
 * Copyright (C) 2026 Modforge (SteamNX). LGPL-2.1-or-later, see LICENSE-LGPL-2.1.
 *
 * SteamNX carries none of these programs. On the player's press it downloads
 * the one file named here from its author's release, checks its size and
 * SHA-256 against this list, and starts it. Ports that need a step on a
 * computer first are only started once that step put them on the card. */
#ifndef STEAMNX_PORTS_H
#define STEAMNX_PORTS_H
#include <stddef.h>
#include <stdint.h>

enum port_place {
    PORT_GAME_DIR, /* its NRO goes in the game's own folder and reads it from there */
    PORT_OWN_DIR,  /* its NRO goes in sdmc:/switch/SteamNX/ports/, told where the game is */
    PORT_COMPUTER  /* made on a computer by its own steps; SteamNX only starts it */
};
enum port_setup { PORT_SETUP_NONE, PORT_SETUP_FALLOUT2, PORT_SETUP_PVZ };

struct port {
    uint32_t app;
    const char *game, *name, *author, *license;
    const char *repo, *tag, *asset, *sha256; /* the author's release: github.com/<repo> */
    unsigned long long size;
    int place, setup;
    const char *needs;     /* a file the game's folder must have */
    const char *built_nro; /* PORT_COMPUTER: where its own steps put it */
    const char *how;       /* PORT_COMPUTER: the step, in a sentence */
};

const struct port *port_for(uint32_t app);
size_t port_count(void);
const struct port *port_at(size_t i);
/* Where the port's NRO is, or goes, for a game installed in gamedir. */
int port_nro_path(const struct port *p, const char *gamedir, char *out, size_t cap);
/* 1 when the NRO there is the checked file (its record and size match). */
int port_file_ok(const struct port *p, const char *nro);
/* After a checked download: remembers it as the file in the list. */
int port_file_mark(const struct port *p, const char *nro);
/* The argument string for envSetNextLoad, and anything the port needs
 * written first. root is Autorun's folder (sdmc:/switch/wine). */
int port_prepare(const struct port *p, const char *gamedir, const char *nro, const char *root,
                 char *args, size_t cap, char *why, size_t whylen);
#endif
