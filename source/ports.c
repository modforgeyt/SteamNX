/* SteamNX - fan-made Switch ports: the list and how each one starts.
 * Copyright (C) 2026 Modforge (SteamNX). LGPL-2.1-or-later, see LICENSE-LGPL-2.1.
 * Each entry was read in its own project's README and release on 2026-12-31:
 * it reads the PC (Steam) files, ships no game files, and its release file is
 * pinned here by size and the SHA-256 GitHub publishes for it. See
 * docs/PORTS.md for the ones left out and why. */
#include "ports.h"
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#define PORTS_DIR "sdmc:/switch/SteamNX/ports"

static const struct port list[] = {
    {38400, "Fallout", "Fallout Community Edition", "ryandeering (on alexbatalov's fallout1-ce)",
     "Sustainable Use License (free, non-commercial)",
     "ryandeering/fallout-ce-switch", "v1.1.0", "fallout-ce.nro",
     "26cb3da07311090ab667890f93c322541185f45643ec07db06768a2bb7852d81", 8183452ull,
     PORT_GAME_DIR, PORT_SETUP_NONE, "master.dat", NULL, NULL},
    {38410, "Fallout 2", "Fallout 2 Community Edition", "ryandeering (on alexbatalov's fallout2-ce)",
     "Sustainable Use License (free, non-commercial)",
     "ryandeering/fallout2-ce-switch", "v1.1.1", "fallout2-ce.nro",
     "ac829000a60f07b9977925634f6ae9ab784f2f7b43e16997916066bee697b70d", 8719839ull,
     PORT_GAME_DIR, PORT_SETUP_FALLOUT2, "master.dat", NULL, NULL},
    {3590, "Plants vs. Zombies GOTY Edition", "PvZ-Portable", "wszqkzqk, Switch build by HayatoG",
     "LGPL-3.0",
     "HayatoG/PvZ-Portable", "v2026.07.02", "pvz-portable.nro",
     "82f034410e6936b3640bb6efdbd68eb7e930040ae280eca647c523069faf0b56", 11872552ull,
     PORT_OWN_DIR, PORT_SETUP_PVZ, "main.pak", NULL, NULL},
    {413150, "Stardew Valley", "SVPC-NX", "zxkzxx (on exelix11's mono-nx)", "MIT",
     "zxkzxx/SVPC-NX", NULL, NULL, NULL, 0, PORT_COMPUTER, PORT_SETUP_NONE, NULL,
     "sdmc:/switch/SVPC-NX/SVPC-NX.nro",
     "It needs SMAPI 4.5.2 installed into the game on a PC, then files copied to the card as its page says."},
    {2835570, "Buckshot Roulette", "Buckshot Roulette NX", "HolyJoey", "GPL-3.0",
     "HolyJoey/buckshot-roulette-nx", NULL, NULL, NULL, 0, PORT_COMPUTER, PORT_SETUP_NONE, NULL,
     "sdmc:/switch/buckshot_roulette/buckshot_roulette.nro",
     "Its builder website, on a PC, makes it from your game file in the browser; you put the zip on the card."},
    {3405340, "Megabonk", "OpenBonk NX", "falk (on OpenBonk and Project Dream NX)", "no license file",
     "falk/openbonk-nx", NULL, NULL, NULL, 0, PORT_COMPUTER, PORT_SETUP_NONE, NULL,
     "sdmc:/switch/openbonk-unity/openbonk-unity.nro",
     "It's built once on a Linux PC with Docker and Unity, from the Linux version of Megabonk installed through Steam. It takes the art, sound and data from your copy and the game's scripts from its own project. Keep its OpenBonk.apk private."},
};

size_t port_count(void) { return sizeof(list) / sizeof(list[0]); }
const struct port *port_at(size_t i) { return i < port_count() ? list + i : NULL; }

const struct port *port_for(uint32_t app)
{
    size_t i;
    for (i = 0; app && i < port_count(); ++i)
        if (list[i].app == app) return list + i;
    return NULL;
}

static int fits(int n, size_t cap) { return n > 0 && (size_t)n < cap; }

int port_nro_path(const struct port *p, const char *gamedir, char *out, size_t cap)
{
    if (!p || !out || !cap) return 0;
    out[0] = 0;
    if (p->place == PORT_COMPUTER) return fits(snprintf(out, cap, "%s", p->built_nro), cap);
    if (!p->asset || strchr(p->asset, '/') || strstr(p->asset, "..")) return 0;
    if (p->place == PORT_GAME_DIR)
        return gamedir && gamedir[0] && fits(snprintf(out, cap, "%s/%s", gamedir, p->asset), cap);
    return fits(snprintf(out, cap, PORTS_DIR "/%u/%s", (unsigned)p->app, p->asset), cap);
}

/* The record beside the NRO: the SHA-256 it was checked against. */
static int record_path(const char *nro, char *out, size_t cap)
{
    return fits(snprintf(out, cap, "%s.steamnx", nro), cap);
}

int port_file_ok(const struct port *p, const char *nro)
{
    char rec[600], line[80] = "";
    struct stat st;
    FILE *f;
    if (!p || !nro || !nro[0]) return 0;
    if (stat(nro, &st) || !S_ISREG(st.st_mode)) return 0;
    if (p->place == PORT_COMPUTER) return 1; /* its own steps made it */
    if ((unsigned long long)st.st_size != p->size || !record_path(nro, rec, sizeof(rec)) || !(f = fopen(rec, "r"))) return 0;
    if (!fgets(line, sizeof(line), f)) line[0] = 0;
    fclose(f);
    line[strcspn(line, "\r\n")] = 0;
    return !strcmp(line, p->sha256);
}

int port_file_mark(const struct port *p, const char *nro)
{
    char rec[600];
    FILE *f;
    int ok;
    if (!p || !p->sha256 || !record_path(nro, rec, sizeof(rec)) || !(f = fopen(rec, "w"))) return 0;
    ok = fprintf(f, "%s\n", p->sha256) > 0;
    return !fclose(f) && ok;
}

static int is_file(const char *path)
{
    struct stat st;
    return !stat(path, &st) && S_ISREG(st.st_mode);
}

static void mkdirs(const char *path)
{
    char p[600];
    size_t i;
    if (!fits(snprintf(p, sizeof(p), "%s", path), sizeof(p))) return;
    for (i = 6; p[i]; ++i) /* after "sdmc:/" */
        if (p[i] == '/') { p[i] = 0; mkdir(p, 0777); p[i] = '/'; }
    mkdir(p, 0777);
}

int port_prepare(const struct port *p, const char *gamedir, const char *nro, const char *root,
                 char *args, size_t cap, char *why, size_t whylen)
{
    char need[640];
    if (!p || !nro || !args || !cap) return 0;
    args[0] = 0;
    /* hbloader splits arguments at spaces, keeping a quoted one whole */
    if (strchr(nro, '"') || (gamedir && strchr(gamedir, '"')) || (root && strchr(root, '"'))) {
        snprintf(why, whylen, "The game's folder is in an unsupported place.");
        return 0;
    }
    if (p->needs && (!gamedir || !fits(snprintf(need, sizeof(need), "%s/%s", gamedir, p->needs), sizeof(need)) || !is_file(need))) {
        snprintf(why, whylen, "%s isn't in the game's folder. Verify the game in Properties.", p->needs ? p->needs : "A file");
        return 0;
    }
    if (p->setup == PORT_SETUP_FALLOUT2) {
        /* its page: without fallout2_nx.ini it closes at once; these are the
         * values it gives. One already there is left as it is. */
        char ini[640];
        FILE *f;
        if (!fits(snprintf(ini, sizeof(ini), "%s/fallout2_nx.ini", gamedir), sizeof(ini))) return 0;
        if (!is_file(ini)) {
            if (!(f = fopen(ini, "w"))) { snprintf(why, whylen, "Couldn't write fallout2_nx.ini in the game's folder."); return 0; }
            fputs("[MAIN]\nSCR_WIDTH=1708\nSCR_HEIGHT=960\nSCALE_2X=1\n\n[IFACE]\nIFACE_BAR_MODE=0\nIFACE_BAR_WIDTH=800\n"
                  "IFACE_BAR_SIDE_ART=1\nIFACE_BAR_SIDES_ORI=0\n", f);
            if (fclose(f)) { snprintf(why, whylen, "Couldn't write fallout2_nx.ini in the game's folder."); return 0; }
        }
    }
    if (p->setup == PORT_SETUP_PVZ) {
        /* its data from the game's folder; its saves where the Windows game
         * keeps them (ProgramData\PopCap Games\PlantsVsZombies) */
        char saves[600];
        if (!root || !fits(snprintf(saves, sizeof(saves), "%s/drive_c/ProgramData/PopCap Games/PlantsVsZombies", root), sizeof(saves))) return 0;
        mkdirs(saves);
        return fits(snprintf(args, cap, "\"%s\" \"-resdir=%s/\" \"-savedir=%s/\"", nro, gamedir, saves), cap);
    }
    return fits(snprintf(args, cap, "\"%s\"", nro), cap);
}
