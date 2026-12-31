/* SteamNX - per-game speed settings. See perf.h.
 * Copyright (C) 2026 Modforge (SteamNX). LGPL-2.1-or-later, see LICENSE-LGPL-2.1.
 *
 * The keys and values are the ones Autorun's own per-game menu writes
 * (horizon-wine/source/launcher_settings.h and fex_options.h in Autorun):
 *   cpu=box64            Box64 instead of FEX, Autorun's default translator
 *   sync=horizon         "Horizon" synchronization (direct waits, targeted wakeups)
 *   lazy-file-views=1    "Fast file loading": only the parts of files a game uses
 *   FEX_*                FEX code generation options
 *   d3d=wine|dxvk+vkd3d  Direct3D renderer; no line is DXVK, Autorun's default
 *   frame-limit=30       a 30 fps cap for Vulkan and DXVK games
 *   upscaling=fsr        FSR 1.0 when a game draws fewer pixels than the screen
 * SteamNX marks its choice with steamnx-preset=<name>, which Autorun ignores. */
#include "perf.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#define KV_MAX 8192 /* Autorun reads at most this much of the file */

struct pair { const char *key, *value; };
static const char *const managed[] = {"cpu", "sync", "lazy-file-views", "FEX_MAXINST", "FEX_DISABLEL2CACHE", "FEX_TSOENABLED",
                                      "FEX_SMCCHECKS", "FEX_X87REDUCEDPRECISION", "FEX_DYNAMICL1CACHE", "steamnx-preset"};
#define MANAGED (sizeof(managed) / sizeof(managed[0]))

static const struct {
    const char *id, *name, *about;
    struct pair keys[8];
} presets[PERF_COUNT] = {
    {"default", "Autorun default", "Autorun's own settings: FEX, standard sync. Use it if a preset makes the game worse.", {{0, 0}}},
    {"fast", "Fast", "Faster waits between threads, faster file loading and bigger blocks of translated code. "
     "SteamNX sets this the first time you play a game.",
     {{"sync", "horizon"}, {"lazy-file-views", "1"}, {"FEX_MAXINST", "5000"}, {0, 0}}},
    {"fastest", "Fastest", "Fast, plus the biggest translated blocks and FEX's second lookup cache, for fewer "
     "stutters. Uses more memory.",
     {{"sync", "horizon"}, {"lazy-file-views", "1"}, {"FEX_MAXINST", "10000"}, {"FEX_DISABLEL2CACHE", "0"}, {0, 0}}},
    {"compatible", "Compatible", "Slower, but closer to a real PC: exact memory order, self-changing code checks and full x87 "
     "math. Try it if a game crashes, freezes or draws wrong.",
     {{"FEX_TSOENABLED", "1"}, {"FEX_SMCCHECKS", "mtrack"}, {"FEX_X87REDUCEDPRECISION", "0"}, {0, 0}}},
    {"box64", "Box64", "Runs the game with Box64 instead of FEX, with Box64's bigger blocks for Wine games. "
     "Some games run better on one, some on the other.",
     {{"cpu", "box64"}, {"sync", "horizon"}, {"lazy-file-views", "1"}, {0, 0}}},
    {"lowmem", "Low memory", "Smaller translated blocks and caches. For big games that close or crash after a while.",
     {{"sync", "horizon"}, {"lazy-file-views", "1"}, {"FEX_MAXINST", "500"}, {"FEX_DISABLEL2CACHE", "1"}, {"FEX_DYNAMICL1CACHE", "1"}, {0, 0}}},
};
static const char box64_lines[] = "BOX64_DYNAREC_BIGBLOCK=3\nBOX64_DYNAREC_FORWARD=512\n";
/* What earlier SteamNX versions wrote to .box64.txt: SteamNX's own, so it may go. */
static const char *const box64_ours[] = {
    box64_lines,
    "BOX64_DYNAREC_BIGBLOCK=3\nBOX64_DYNAREC_FORWARD=1024\nBOX64_DYNAREC_SAFEFLAGS=0\nBOX64_DYNAREC_WEAKBARRIER=2\nBOX64_DYNAREC_X87DOUBLE=1\n",
    "BOX64_DYNAREC_BIGBLOCK=0\nBOX64_DYNAREC_WAIT=0\n",
    "BOX64_DYNAREC_BIGBLOCK=1\nBOX64_DYNAREC_STRONGMEM=1\nBOX64_DYNAREC_SAFEFLAGS=2\nBOX64_DYNAREC_FASTNAN=0\nBOX64_DYNAREC_FASTROUND=0\nBOX64_DYNAREC_CALLRET=0\n",
    "BOX64_DYNAREC_PURGE=1\n",
};

/* What each preset puts in <name>.box64.txt on an Autorun that runs games
 * through Box64 (its released test build), which reads none of the FEX keys:
 * NULL writes no file. Every one is also in box64_ours, so it is known later. */
static const char *const box64_for[PERF_COUNT] = {
    NULL,                                     /* Autorun default */
    NULL,                                     /* Fast: Autorun's own Box64 options, which its tests are run with */
    "BOX64_DYNAREC_BIGBLOCK=3\nBOX64_DYNAREC_FORWARD=1024\nBOX64_DYNAREC_SAFEFLAGS=0\nBOX64_DYNAREC_WEAKBARRIER=2\nBOX64_DYNAREC_X87DOUBLE=1\n", /* Fastest */
    "BOX64_DYNAREC_BIGBLOCK=1\nBOX64_DYNAREC_STRONGMEM=1\nBOX64_DYNAREC_SAFEFLAGS=2\nBOX64_DYNAREC_FASTNAN=0\nBOX64_DYNAREC_FASTROUND=0\nBOX64_DYNAREC_CALLRET=0\n", /* Compatible */
    NULL,                                     /* Box64: the same */
    "BOX64_DYNAREC_PURGE=1\n",               /* Low memory */
};
static int box64_only; /* the Autorun on the card runs games through Box64 */
void perf_set_box64_only(int on) { box64_only = on; }

const char *perf_name(int k) { return k >= 0 && k < PERF_COUNT ? presets[k].name : ""; }
/* The same presets on a Box64 build, where only Box64's own options change. */
static const char *const about_box64[PERF_COUNT] = {
    "Autorun's own settings. Use it if a preset makes the game worse.",
    "Autorun's own Box64 settings, which this Autorun runs games with, and nothing more. SteamNX sets this the first time you play a game.",
    "Fast, plus faster flag and x87 math handling in Box64. Can break a few games.",
    "Slower, but closer to a real PC: strict memory order, safe flags and exact math in Box64. Try it if a game crashes, freezes or draws wrong.",
    "This Autorun always runs games with Box64: the same as Fast here.",
    "Box64 drops translated code it hasn't used for a while. For big games that close or crash after a while.",
};
const char *perf_about(int k) { return k >= 0 && k < PERF_COUNT ? box64_only ? about_box64[k] : presets[k].about : ""; }

/* ---- key=value lines, as Autorun reads them ---- */

static int find(const char *text, const char *key, size_t *line, size_t *end)
{
    size_t len = strlen(key), pos = 0, size = strlen(text);
    while (pos < size) {
        size_t start = pos, p = pos, stop;
        while (pos < size && text[pos] != '\n') pos++;
        stop = pos;
        if (pos < size) pos++;
        while (p < stop && (text[p] == ' ' || text[p] == '\t')) p++;
        if (stop - p < len || strncasecmp(text + p, key, len)) continue;
        p += len;
        while (p < stop && (text[p] == ' ' || text[p] == '\t')) p++;
        if (p < stop && text[p] == '=') { *line = start; *end = stop; return 1; }
    }
    return 0;
}
int perf_kv_get(const char *text, const char *key, char *out, size_t cap)
{
    size_t line, end, p, len;
    if (!cap || !find(text, key, &line, &end)) return 0;
    p = (size_t)((const char *)memchr(text + line, '=', end - line) - text) + 1;
    while (p < end && (text[p] == ' ' || text[p] == '\t')) p++;
    while (end > p && (text[end - 1] == ' ' || text[end - 1] == '\t' || text[end - 1] == '\r')) end--;
    len = end - p < cap - 1 ? end - p : cap - 1;
    memcpy(out, text + p, len);
    out[len] = 0;
    return 1;
}
/* Sets, adds at the end, or (value NULL) removes every line of key. 0 when it wouldn't fit. */
int perf_kv_set(char *text, size_t cap, const char *key, const char *value)
{
    char line[256];
    size_t start, end, len = 0, size = strlen(text);
    if (value) {
        int n = snprintf(line, sizeof(line), "%s=%s", key, value);
        if (n < 0 || (size_t)n >= sizeof(line) || strpbrk(value, "\r\n")) return 0;
        len = (size_t)n;
    }
    while (find(text, key, &start, &end)) {
        if (end < size) end++; /* the line's newline */
        memmove(text + start, text + end, size - end + 1);
        size -= end - start;
    }
    if (!value) return 1;
    if (size && text[size - 1] != '\n') {
        if (size + 1 >= cap) return 0;
        text[size++] = '\n';
        text[size] = 0;
    }
    if (size + len + 1 >= cap) return 0;
    memcpy(text + size, line, len);
    text[size + len] = '\n';
    text[size + len + 1] = 0;
    return 1;
}

/* ---- files ---- */

static int side_path(const char *exe, const char *suffix, char *out, size_t cap)
{
    size_t n = strlen(exe), k = strlen(suffix);
    if (n < 4 || n - 4 + k >= cap || strcasecmp(exe + n - 4, ".exe")) return 0;
    memcpy(out, exe, n - 4);
    strcpy(out + n - 4, suffix);
    return 1;
}
/* -1 missing (text ""), -2 unreadable or too big, else the length. */
static long load(const char *path, char *text, size_t cap)
{
    FILE *f = fopen(path, "rb");
    size_t n;
    text[0] = 0;
    if (!f) return errno == ENOENT ? -1 : -2;
    n = fread(text, 1, cap - 1, f);
    if (ferror(f) || n == cap - 1) { fclose(f); text[0] = 0; return -2; }
    fclose(f);
    text[n] = 0;
    if (memchr(text, 0, n)) { text[0] = 0; return -2; }
    return (long)n;
}
static int store(const char *path, const char *text)
{
    char tmp[700];
    size_t i, n = strlen(text);
    FILE *f;
    int ok;
    for (i = 0; i < n && (text[i] == ' ' || text[i] == '\t' || text[i] == '\n' || text[i] == '\r'); ++i) {}
    if (i == n) return !remove(path) || errno == ENOENT; /* nothing left: no file, as Autorun does */
    if ((size_t)snprintf(tmp, sizeof(tmp), "%s.new", path) >= sizeof(tmp) || !(f = fopen(tmp, "wb"))) return 0;
    ok = fwrite(text, 1, n, f) == n;
    ok = !fclose(f) && ok;
    if (ok) { remove(path); ok = !rename(tmp, path); } /* FAT can't rename over a file */
    if (!ok) remove(tmp);
    return ok;
}
/* 1 ours or missing, 0 the player's own, -1 unreadable */
static int box64_is_ours(const char *path)
{
    char text[4096], *r, *w;
    long n = load(path, text, sizeof(text));
    size_t k;
    if (n == -1) return 1;
    if (n < 0) return -1;
    for (r = w = text; *r; ++r) if (*r != '\r') *w++ = *r;
    *w = 0;
    for (k = 0; k < sizeof(box64_ours) / sizeof(box64_ours[0]); ++k)
        if (!strcmp(text, box64_ours[k])) return 1;
    return 0;
}

int perf_read(const char *exe, struct perf_state *s)
{
    char path[640], text[KV_MAX], v[64], bpath[640];
    long n;
    int k;
    memset(s, 0, sizeof(*s));
    if (!side_path(exe, ".wine-nx.txt", path, sizeof(path)) || !side_path(exe, ".box64.txt", bpath, sizeof(bpath))) {
        s->preset = s->d3d = -2;
        return 0;
    }
    n = load(path, text, sizeof(text));
    if (n == -2) { s->preset = s->d3d = -2; return 0; }
    s->own_box64 = box64_is_ours(bpath) != 1;
    s->d3d = box64_only ? PERF_D3D_WINE : PERF_D3D_DXVK;
    if (perf_kv_get(text, "d3d", v, sizeof(v)) || perf_kv_get(text, "d3d9", v, sizeof(v))) {
        if (box64_only) s->d3d = !strcasecmp(v, "dxvk") ? PERF_D3D_DXVK : PERF_D3D_WINE; /* its launcher_settings_read */
        else s->d3d = !strcasecmp(v, "wine") ? PERF_D3D_WINE : !strcasecmp(v, "dxvk") || !strcasecmp(v, "dxvk+vkd3d") ? PERF_D3D_DXVK_VKD3D : PERF_D3D_DXVK;
    }
    s->cap30 = perf_kv_get(text, "frame-limit", v, sizeof(v)) && !strcmp(v, "30");
    s->fsr = perf_kv_get(text, "upscaling", v, sizeof(v)) && !strcasecmp(v, "fsr");
    s->preset = -1;
    if (perf_kv_get(text, "steamnx-preset", v, sizeof(v))) {
        s->chosen = 1;
        for (k = 0; k < PERF_COUNT; ++k)
            if (!strcmp(v, presets[k].id)) break;
        if (k < PERF_COUNT) {
            size_t i;
            int same = 1;
            /* still what the preset wrote: every key it manages as it set it */
            for (i = 0; i < MANAGED - 1 && same; ++i) {
                const char *want = NULL;
                int j;
                char have[64];
                for (j = 0; presets[k].keys[j].key; ++j)
                    if (!strcasecmp(presets[k].keys[j].key, managed[i])) want = presets[k].keys[j].value;
                if (perf_kv_get(text, managed[i], have, sizeof(have)) ? !want || strcasecmp(have, want) : want != NULL) same = 0;
            }
            if (((k == PERF_BOX64 && !box64_only) || (box64_only && box64_for[k])) && s->own_box64) same = 0;
            if (same) s->preset = k;
        }
    } else {
        size_t i;
        int any = 0;
        char have[64];
        for (i = 0; i < MANAGED - 1; ++i) any |= perf_kv_get(text, managed[i], have, sizeof(have));
        if (!any && !s->own_box64) s->preset = PERF_DEFAULT; /* nothing set: Autorun's defaults */
    }
    return 1;
}

int perf_set_preset(const char *exe, int k, char *why, size_t whylen)
{
    char path[640], bpath[640], old[660], text[KV_MAX];
    long n;
    size_t i;
    int j, ours;
    struct stat st;
    if (why && whylen) why[0] = 0;
    if (k < 0 || k >= PERF_COUNT || !side_path(exe, ".wine-nx.txt", path, sizeof(path)) ||
        !side_path(exe, ".box64.txt", bpath, sizeof(bpath))) return 0;
    n = load(path, text, sizeof(text));
    if (n == -2) { if (why) snprintf(why, whylen, "Couldn't read the game's Autorun settings file."); return 0; }
    ours = box64_is_ours(bpath);
    if (ours < 0) { if (why) snprintf(why, whylen, "Couldn't read the game's Box64 settings file."); return 0; }
    for (i = 0; i < MANAGED; ++i)
        if (!perf_kv_set(text, sizeof(text), managed[i], NULL)) return 0;
    for (j = 0; presets[k].keys[j].key; ++j)
        if (!perf_kv_set(text, sizeof(text), presets[k].keys[j].key, presets[k].keys[j].value)) goto full;
    if (!perf_kv_set(text, sizeof(text), "steamnx-preset", presets[k].id)) goto full;
    /* Box64's own file: written for the Box64 preset, removed otherwise if
     * SteamNX wrote it; the player's own is kept as .box64.txt.old once. */
    if ((k == PERF_BOX64 && !box64_only) || (box64_only && box64_for[k])) {
        if (!ours) {
            snprintf(old, sizeof(old), "%s.old", bpath);
            if (!lstat(old, &st)) { if (why) snprintf(why, whylen, "The game has its own Box64 settings and a .old copy already exists. Nothing was changed."); return 0; }
            if (rename(bpath, old)) { if (why) snprintf(why, whylen, "Couldn't keep the game's own Box64 settings. Nothing was changed."); return 0; }
            if (why) snprintf(why, whylen, "Your own Box64 settings were kept beside it as .box64.txt.old.");
        }
        if (!store(bpath, box64_only && box64_for[k] ? box64_for[k] : box64_lines)) { if (why) snprintf(why, whylen, "Couldn't save the Box64 settings."); return 0; }
    } else if (ours == 1 && !lstat(bpath, &st) && remove(bpath)) {
        if (why) snprintf(why, whylen, "Couldn't remove SteamNX's old Box64 settings file.");
        return 0;
    }
    if (!store(path, text)) { if (why) snprintf(why, whylen, "Couldn't save the game's Autorun settings file."); return 0; }
    return 1;
full:
    if (why) snprintf(why, whylen, "The game's Autorun settings file is too full to add more.");
    return 0;
}

static int set_one(const char *exe, const char *key, const char *value)
{
    char path[640], text[KV_MAX];
    if (!side_path(exe, ".wine-nx.txt", path, sizeof(path)) || load(path, text, sizeof(text)) == -2) return 0;
    if (!strcasecmp(key, "d3d") && !perf_kv_set(text, sizeof(text), "d3d9", NULL)) return 0; /* the older name */
    return perf_kv_set(text, sizeof(text), key, value) && store(path, text);
}
int perf_set_d3d(const char *exe, int d)
{
    /* Box64 builds start in Wine's own Direct3D and know only "dxvk" */
    if (box64_only) return set_one(exe, "d3d", d == PERF_D3D_WINE ? NULL : "dxvk");
    return set_one(exe, "d3d", d == PERF_D3D_WINE ? "wine" : d == PERF_D3D_DXVK_VKD3D ? "dxvk+vkd3d" : NULL);
}
int perf_set_cap30(const char *exe, int on) { return set_one(exe, "frame-limit", on ? "30" : NULL); }
int perf_set_fsr(const char *exe, int on) { return set_one(exe, "upscaling", on ? "fsr" : NULL); }

/* Unity's and Source's own command-line options for the picture size, from
 * their documentation; "" for other engines. */
static const char *engine_args(const char *exe)
{
    char dir[640], p[700];
    const char *slash = strrchr(exe, '/'), *dot;
    struct stat st;
    size_t n;
    if (!slash || (size_t)(slash - exe) >= sizeof(dir)) return "";
    n = (size_t)(slash - exe);
    memcpy(dir, exe, n);
    dir[n] = 0;
    dot = strrchr(slash + 1, '.');
    if (snprintf(p, sizeof(p), "%s/UnityPlayer.dll", dir) < (int)sizeof(p) && !stat(p, &st) && S_ISREG(st.st_mode))
        return "-screen-width 960 -screen-height 540 -screen-fullscreen 1";
    if (dot && snprintf(p, sizeof(p), "%s/%.*s_Data", dir, (int)(dot - slash - 1), slash + 1) < (int)sizeof(p) && !stat(p, &st) && S_ISDIR(st.st_mode))
        return "-screen-width 960 -screen-height 540 -screen-fullscreen 1";
    if (snprintf(p, sizeof(p), "%s/bin/engine.dll", dir) < (int)sizeof(p) && !stat(p, &st) && S_ISREG(st.st_mode))
        return "-w 960 -h 540";
    return "";
}

int perf_auto(const char *exe, int big)
{
    struct perf_state s;
    char path[640], text[KV_MAX], v[32], args[640];
    const char *e;
    struct stat st;
    if (!perf_read(exe, &s) || s.chosen || s.preset != PERF_DEFAULT) return 0;
    if (!big) return perf_set_preset(exe, PERF_FAST, NULL, 0);
    if (!perf_set_preset(exe, PERF_LOW_MEMORY, NULL, 0)) return 0;
    /* FSR and 30 frames a second, unless the game's file says otherwise already */
    if (side_path(exe, ".wine-nx.txt", path, sizeof(path)) && load(path, text, sizeof(text)) >= 0) {
        if (!perf_kv_get(text, "upscaling", v, sizeof(v)) && !perf_kv_get(text, "upscale", v, sizeof(v))) perf_set_fsr(exe, 1);
        if (!perf_kv_get(text, "frame-limit", v, sizeof(v))) perf_set_cap30(exe, 1);
    }
    /* a smaller picture, which FSR scales up, only when there are no launch options yet */
    e = engine_args(exe);
    if (e[0] && side_path(exe, ".args.txt", args, sizeof(args)) && lstat(args, &st) && errno == ENOENT) {
        char line[128];
        snprintf(line, sizeof(line), "%s\n", e);
        store(args, line);
    }
    return 2;
}

int perf_uses_box64(const char *exe)
{
    char path[640], text[KV_MAX], v[32];
    if (!side_path(exe, ".wine-nx.txt", path, sizeof(path)) || load(path, text, sizeof(text)) < 0) return 0;
    return perf_kv_get(text, "cpu", v, sizeof(v)) && !strcasecmp(v, "box64");
}

int perf_sync_box64(const char *exe)
{
    struct perf_state s;
    char bpath[640], text[4096];
    const char *want;
    if (!box64_only || !perf_read(exe, &s) || s.preset < 0 || s.own_box64 ||
        !side_path(exe, ".box64.txt", bpath, sizeof(bpath))) return 0;
    want = box64_for[s.preset];
    if (!want) { /* a file an earlier SteamNX wrote for this preset goes */
        struct stat st;
        return !lstat(bpath, &st) && !remove(bpath) ? 1 : 0;
    }
    if (load(bpath, text, sizeof(text)) >= 0 && !strcmp(text, want)) return 0;
    return store(bpath, want) ? 1 : 0;
}

int perf_address_space(const char *exe)
{
    char path[640], text[KV_MAX], v[32];
    if (!side_path(exe, ".wine-nx.txt", path, sizeof(path)) || load(path, text, sizeof(text)) < 0 ||
        !perf_kv_get(text, "address-space", v, sizeof(v))) return -1;
    /* Autorun's launcher_settings_read */
    if (!strcasecmp(v, "32-bit") || !strcmp(v, "32")) return 1;
    if (!strcasecmp(v, "any")) return 0;
    return -1;
}
