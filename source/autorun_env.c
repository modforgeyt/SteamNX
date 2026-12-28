/* SteamNX - what the Autorun on the SD card can do. See autorun_env.h.
 *
 * Copyright (C) 2026 Modforge (SteamNX). LGPL-2.1-or-later, see LICENSE-LGPL-2.1. */
#define _GNU_SOURCE /* memmem */
#include "autorun_env.h"
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#define CHUNK (1024u * 1024u)
#define OVERLAP 64u

/* The build names Autorun's runtime.c gives itself (WINE_NX_RUNTIME_BUILD). */
static const struct { const char *prefix; int kind; } builds[] = {
    {"nx-amd64-fex-", AUTORUN_FEX},
    {"nx-wow64-dynarec-", AUTORUN_BOX64},
    {"nx-amd64-box64-", AUTORUN_BOX64},
    {"nx-wow64-console-", AUTORUN_UNKNOWN},
};
#define BUILDS (sizeof(builds) / sizeof(builds[0]))

static int kind_of(const char *name)
{
    size_t i;
    for (i = 0; i < BUILDS; ++i)
        if (!strncmp(name, builds[i].prefix, strlen(builds[i].prefix))) return builds[i].kind;
    return AUTORUN_UNKNOWN;
}

/* A build name: the prefix and 1 to 6 digits, with no digit after them. */
static int take_name(const char *p, size_t left, const char *prefix, char *out, size_t cap)
{
    size_t k = strlen(prefix), d = 0;
    while (k + d < left && d < 7 && p[k + d] >= '0' && p[k + d] <= '9') ++d;
    if (!d || d > 6 || k + d > left || k + d + 1 > cap) return 0;
    memcpy(out, p, k + d);
    out[k + d] = 0;
    return 1;
}

static int scan(const char *nro, char *name, size_t cap)
{
    FILE *f = fopen(nro, "rb");
    unsigned char *buf;
    size_t have = 0, got;
    int found = 0;
    if (!f) return 0;
    if (!(buf = malloc(CHUNK + OVERLAP))) { fclose(f); return 0; }
    while (!found && (got = fread(buf + have, 1, CHUNK, f)) > 0) {
        size_t n = have + got, i;
        for (i = 0; i < BUILDS && !found; ++i) {
            const char *prefix = builds[i].prefix;
            const unsigned char *at = buf;
            size_t left = n;
            while (!found && (at = memmem(at, left, prefix, strlen(prefix)))) {
                size_t off = (size_t)(at - buf);
                /* not cut off at the end of what was read, unless the file ended */
                if (off + strlen(prefix) + 8 > n && !feof(f)) break;
                found = take_name((const char *)at, n - off, prefix, name, cap);
                ++at;
                left = n - (size_t)(at - buf);
            }
        }
        have = n < OVERLAP ? n : OVERLAP;
        memmove(buf, buf + n - have, have);
    }
    free(buf);
    fclose(f);
    return found;
}

int autorun_build(const char *nro, const char *cache, char *name, size_t cap)
{
    struct stat st;
    char line[160], cached[64];
    unsigned long long size, mtime;
    FILE *f;
    if (!cap) return AUTORUN_UNKNOWN;
    name[0] = 0;
    if (stat(nro, &st) || !S_ISREG(st.st_mode)) return AUTORUN_NONE;
    if (cache && (f = fopen(cache, "r"))) {
        int ok = fgets(line, sizeof(line), f) && sscanf(line, "%llu %llu %63s", &size, &mtime, cached) == 3;
        fclose(f);
        if (ok && size == (unsigned long long)st.st_size && mtime == (unsigned long long)st.st_mtime && strlen(cached) < cap) {
            if (!strcmp(cached, "-")) return AUTORUN_UNKNOWN;
            snprintf(name, cap, "%s", cached);
            return kind_of(name);
        }
    }
    if (!scan(nro, name, cap)) name[0] = 0;
    if (cache && (f = fopen(cache, "w"))) {
        fprintf(f, "%llu %llu %s\n", (unsigned long long)st.st_size, (unsigned long long)st.st_mtime, name[0] ? name : "-");
        fclose(f);
    }
    return name[0] ? kind_of(name) : AUTORUN_UNKNOWN;
}

static int file_ok(const char *root, const char *rel)
{
    char p[600];
    struct stat st;
    return (size_t)snprintf(p, sizeof(p), "%s/%s", root, rel) < sizeof(p) && !stat(p, &st) && S_ISREG(st.st_mode) && st.st_size > 0;
}

int autorun_ready(const char *root, int machine, int kind, int box64_chosen, char *why, size_t cap)
{
    /* The files Autorun's own installer will not go without (autorun_install.c),
     * and for a 64-bit program the 64-bit ones too. */
    static const char *const core32[] = {"drive_c/windows/system32/ntdll.dll", "drive_c/windows/syswow64/ntdll.dll",
                                         "drive_c/windows/syswow64/kernel32.dll", "drive_c/windows/syswow64/kernelbase.dll"};
    static const char *const core64[] = {"drive_c/windows/system32/ntdll.dll", "drive_c/windows/system32/kernel32.dll",
                                         "drive_c/windows/system32/kernelbase.dll"};
    const char *const *core = machine == 64 ? core64 : core32;
    size_t i, n = machine == 64 ? sizeof(core64) / sizeof(core64[0]) : sizeof(core32) / sizeof(core32[0]);
    if (cap) why[0] = 0;
    for (i = 0; i < n; ++i)
        if (!file_ok(root, core[i])) {
            snprintf(why, cap, "Autorun's Windows files aren't all on the SD card (%s is missing). "
                               "Install Autorun again from SteamNX's Autorun screen, then try again.", strrchr(core[i], '/') + 1);
            return 0;
        }
    /* An Autorun built with FEX stops a game whose FEX module is missing and
     * opens its menu (runtime.c, "[FAIL] FEX CPU module missing"). */
    if (kind == AUTORUN_FEX && !box64_chosen && (machine == 32 || machine == 64)) {
        const char *module = machine == 64 ? "drive_c/windows/system32/libarm64ecfex.dll" : "drive_c/windows/system32/libwow64fex.dll";
        if (!file_ok(root, module)) {
            snprintf(why, cap, "Autorun's FEX file for this game (%s) isn't on the SD card. Update Autorun's Windows DLLs "
                               "in Autorun's settings, or pick the Box64 preset in Properties, Performance.", strrchr(module, '/') + 1);
            return 0;
        }
    }
    return 1;
}

int autorun_components_pending(const char *root)
{
    char p[600];
    DIR *d;
    struct dirent *e;
    int done = 0;
    if (!file_ok(root, "drive_c/windows/autorun-setup.exe")) return 0;
    if ((size_t)snprintf(p, sizeof(p), "%s/registry", root) >= sizeof(p) || !(d = opendir(p))) return 1;
    while (!done && (e = readdir(d))) {
        size_t n = strlen(e->d_name);
        done = n > 16 && !strncmp(e->d_name, "components-", 11) && !strcasecmp(e->d_name + n - 5, ".done");
    }
    closedir(d);
    return !done;
}

/* Autorun's open_game_log: the file name, characters a card can't hold made
 * '-', a trailing .exe dropped. */
int autorun_log_name(const char *exe, char *out, size_t cap)
{
    const char *base = strrchr(exe, '/');
    size_t i, len;
    base = base ? base + 1 : exe;
    if (!base[0] || cap < 2) return 0;
    for (i = 0; base[i] && i < cap - 1 && i < 127; ++i) {
        char c = base[i];
        out[i] = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '-' || c == '_' ? c : '-';
    }
    out[i] = 0;
    if ((len = strlen(out)) > 4 && !strcasecmp(out + len - 4, ".exe")) out[len - 4] = 0;
    return 1;
}
