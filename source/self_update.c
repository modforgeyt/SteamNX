/* SteamNX's updater. See self_update.h.
 *
 * Copyright (C) 2026 Modforge (SteamNX). LGPL-2.1-or-later.
 *
 * One worker thread does the network and SD card work, using the release
 * lookup and checked download in source/autorun/autorun_update.c. The UI
 * only reads a copy of the state under a mutex. */
#include <SDL2/SDL.h>
#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include "autorun/autorun_update.h"
#include "self_update.h"

#define DEFAULT_NRO "sdmc:/switch/SteamNX/SteamNX.nro"

static struct
{
    SDL_mutex *mutex;
    SDL_Thread *thread;
    SDL_atomic_t cancel, done;
    int want;
    struct autorun_release release; /* last good answer from GitHub */
    struct self_update_view v;
} s;

/* A version like "1.2", "v1.10.3", "1.0.0-beta" or "1.0.0 beta.2": up to
 * three numbers, then an optional pre-release label after "-" or a space. */
struct version { unsigned long n[3]; char label[32]; };

static int parse_version(const char *t, struct version *v)
{
    int k;
    size_t len = 0;
    memset(v, 0, sizeof(*v));
    if (*t == 'v' || *t == 'V') ++t;
    for (k = 0; k < 3; ++k) {
        unsigned long n = 0;
        int digits = 0;
        while (isdigit((unsigned char)*t)) {
            if (n > 100000) return 0;
            n = n * 10 + (unsigned long)(*t++ - '0');
            ++digits;
        }
        if (!digits) return 0;
        v->n[k] = n;
        if (k == 2 || *t != '.') break;
        ++t;
    }
    if (!*t) return 1;
    if (*t != '-' && *t != ' ') return 0;
    ++t;
    if (!isalnum((unsigned char)*t)) return 0;
    for (; *t; ++t) {
        if (!isalnum((unsigned char)*t) && *t != '.') return 0;
        if (*t == '.' && (t[1] == '.' || !t[1])) return 0;
        if (len + 1 >= sizeof(v->label)) return 0;
        v->label[len++] = (char)tolower((unsigned char)*t);
    }
    v->label[len] = 0;
    return 1;
}

/* One part of a label, such as "beta2": its letters, then its number. */
static int compare_part(const char **a, const char **b)
{
    unsigned long x = 0, y = 0;
    int c;
    while (isalpha((unsigned char)**a) || isalpha((unsigned char)**b)) {
        c = (isalpha((unsigned char)**a) ? **a : 0) - (isalpha((unsigned char)**b) ? **b : 0);
        if (c) return c < 0 ? -1 : 1;
        ++*a, ++*b;
    }
    while (isdigit((unsigned char)**a)) { if (x < 1000000) x = x * 10 + (unsigned long)(**a - '0'); ++*a; }
    while (isdigit((unsigned char)**b)) { if (y < 1000000) y = y * 10 + (unsigned long)(**b - '0'); ++*b; }
    if (x != y) return x < y ? -1 : 1;
    return 0;
}

int self_update_compare(const char *a, const char *b)
{
    struct version x, y;
    const char *p, *q;
    int k, c;
    if (!a || !b || !parse_version(a, &x) || !parse_version(b, &y)) return -2;
    for (k = 0; k < 3; ++k)
        if (x.n[k] != y.n[k]) return x.n[k] < y.n[k] ? -1 : 1;
    /* Same numbers: a release with no label comes after any beta of it. */
    if (!x.label[0] || !y.label[0]) return !x.label[0] - !y.label[0];
    p = x.label, q = y.label;
    for (;;) {
        if (!*p || !*q) return !*p && !*q ? 0 : *p ? 1 : -1;
        if ((c = compare_part(&p, &q))) return c;
        if (*p != *q) { /* one label goes on further, like "beta.2" after "beta" */
            if (!*q) return 1;
            if (!*p) return -1;
            return *p < *q ? -1 : 1;
        }
        if (*p == '.') ++p, ++q;
    }
}

/* argv[0] from the Homebrew Menu is the NRO's own path. Only a plain path
 * to an .nro on the SD card is taken; anything else means the usual place. */
void self_update_where(const char *argv0, char *out, size_t size)
{
    size_t n = argv0 ? strlen(argv0) : 0;
    if (n > 10 && n < 400 && !strncmp(argv0, "sdmc:/", 6) && !strcmp(argv0 + n - 4, ".nro") &&
        !strstr(argv0, "..") && !strpbrk(argv0, "\\\"") && !strchr(argv0 + 5, ':'))
        snprintf(out, size, "%s", argv0);
    else
        snprintf(out, size, "%s", DEFAULT_NRO);
}

static void set_error(const char *msg, int quiet)
{
    SDL_LockMutex(s.mutex);
    snprintf(s.v.error, sizeof(s.v.error), "%s", msg);
    s.v.quiet_error = quiet;
    SDL_UnlockMutex(s.mutex);
}

static void set_job(enum self_job job)
{
    SDL_LockMutex(s.mutex);
    s.v.job = job;
    s.v.current = s.v.total = 0;
    SDL_UnlockMutex(s.mutex);
}

static int progress(void *opaque, unsigned long long current, unsigned long long total)
{
    (void)opaque;
    SDL_LockMutex(s.mutex);
    s.v.current = current;
    s.v.total = total;
    SDL_UnlockMutex(s.mutex);
    return SDL_AtomicGet(&s.cancel);
}

static const char *message(enum autorun_update_result r)
{
    switch (r) {
    case AUTORUN_UPDATE_NETWORK: return "Couldn't reach GitHub. Check the internet connection.";
    case AUTORUN_UPDATE_NOT_FOUND: return "No SteamNX release was found on GitHub.";
    case AUTORUN_UPDATE_INVALID: return "GitHub's newest SteamNX release has no checked SteamNX.nro, so it wasn't used.";
    case AUTORUN_UPDATE_IO: return "The update couldn't be written to the SD card.";
    case AUTORUN_UPDATE_HASH: return "The download didn't match its SHA-256, so it was deleted.";
    default: return "The update failed.";
    }
}

static int check(int quiet)
{
    static struct autorun_release r; /* 17 KB: not on the thread's stack */
    enum autorun_update_result res;
    int ok = 0;
    set_job(SELF_CHECKING);
    res = steamnx_update_check(&r, progress, NULL);
    SDL_LockMutex(s.mutex);
    if (res == AUTORUN_UPDATE_OK && self_update_compare(r.tag, STEAMNX_VERSION) != -2) {
        s.release = r;
        s.v.checked = 1;
        s.v.newer = self_update_compare(r.tag, STEAMNX_VERSION) > 0;
        snprintf(s.v.latest, sizeof(s.v.latest), "%s", r.tag);
        snprintf(s.v.published, sizeof(s.v.published), "%.10s", r.published);
        snprintf(s.v.digest, sizeof(s.v.digest), "%s", r.digest);
        s.v.size = r.size;
        ok = 1;
    } else if (res != AUTORUN_UPDATE_CANCELLED) {
        snprintf(s.v.error, sizeof(s.v.error), "%s",
                 res == AUTORUN_UPDATE_OK ? "GitHub's newest SteamNX release has a version number this app can't read." : message(res));
        s.v.quiet_error = quiet;
    }
    SDL_UnlockMutex(s.mutex);
    return ok;
}

/* The first bytes of an NRO: "NRO0" at 0x10 and the NRO's size at 0x18,
 * which must fit in the file. */
static int looks_like_nro(const char *path, unsigned long long file_size)
{
    unsigned char h[0x20];
    unsigned long long n;
    FILE *f = fopen(path, "rb");
    size_t got;
    if (!f) return 0;
    got = fread(h, 1, sizeof(h), f);
    fclose(f);
    if (got != sizeof(h) || memcmp(h + 0x10, "NRO0", 4)) return 0;
    n = (unsigned long long)h[0x18] | (unsigned long long)h[0x19] << 8 | (unsigned long long)h[0x1a] << 16 | (unsigned long long)h[0x1b] << 24;
    return n >= 0x80 && n <= file_size;
}

static void install(void)
{
    char nro[512], part[530], bak[530];
    struct autorun_release r;
    struct stat st;
    enum autorun_update_result res;
    SDL_LockMutex(s.mutex);
    r = s.release;
    snprintf(nro, sizeof(nro), "%s", s.v.nro);
    SDL_UnlockMutex(s.mutex);
    snprintf(part, sizeof(part), "%s.part", nro);
    snprintf(bak, sizeof(bak), "%s.bak", nro);
    if (stat(nro, &st) || !S_ISREG(st.st_mode)) { set_error("Couldn't find this copy of SteamNX on the SD card, so nothing was changed.", 0); return; }
    set_job(SELF_DOWNLOADING);
    res = steamnx_update_download(&r, part, progress, NULL);
    if (res != AUTORUN_UPDATE_OK) {
        if (res != AUTORUN_UPDATE_CANCELLED) set_error(message(res), 0);
        return;
    }
    if (!looks_like_nro(part, r.size)) {
        remove(part);
        set_error("The download isn't a Switch homebrew app, so it was deleted.", 0);
        return;
    }
    /* From here the swap runs to the end: old copy aside, new one in. */
    SDL_LockMutex(s.mutex);
    s.v.job = SELF_INSTALLING;
    s.v.committing = 1;
    SDL_UnlockMutex(s.mutex);
    remove(bak);
    if (rename(nro, bak)) {
        remove(part);
        set_error("Couldn't keep the old copy as a backup, so nothing was changed.", 0);
        return;
    }
    if (rename(part, nro)) {
        int back = !rename(bak, nro);
        remove(part);
        set_error(back ? "Couldn't put the new copy in place. The old one is back."
                       : "Couldn't put the new copy in place. Rename SteamNX.nro.bak to SteamNX.nro on the SD card.", 0);
        return;
    }
    SDL_LockMutex(s.mutex);
    s.v.installed_now = 1;
    s.v.newer = 0;
    SDL_UnlockMutex(s.mutex);
}

static int worker(void *opaque)
{
    (void)opaque;
    if (s.want == SELF_CHECKING) check(1);
    else if (check(0) && !SDL_AtomicGet(&s.cancel)) {
        int newer;
        SDL_LockMutex(s.mutex);
        newer = s.v.newer;
        SDL_UnlockMutex(s.mutex);
        if (newer) install();
        else set_error("SteamNX is already up to date.", 0);
    }
    SDL_LockMutex(s.mutex);
    s.v.job = SELF_IDLE;
    s.v.committing = 0;
    s.v.current = s.v.total = 0;
    SDL_UnlockMutex(s.mutex);
    SDL_AtomicSet(&s.done, 1);
    return 0;
}

static void reap(void)
{
    if (s.thread && SDL_AtomicGet(&s.done)) {
        SDL_WaitThread(s.thread, NULL);
        s.thread = NULL;
    }
}

static int start(int job)
{
    reap();
    if (s.thread || !s.mutex) return 0;
    SDL_LockMutex(s.mutex);
    if (s.v.installed_now) { SDL_UnlockMutex(s.mutex); return 0; } /* restart first */
    s.v.error[0] = 0;
    s.v.quiet_error = 0;
    s.v.job = job == SELF_CHECKING ? SELF_CHECKING : SELF_DOWNLOADING;
    SDL_UnlockMutex(s.mutex);
    s.want = job;
    SDL_AtomicSet(&s.cancel, 0);
    SDL_AtomicSet(&s.done, 0);
    s.thread = SDL_CreateThreadWithStackSize(worker, "self-update", 1024 * 1024, NULL);
    if (!s.thread) {
        set_error("Couldn't start the updater.", 0);
        SDL_LockMutex(s.mutex);
        s.v.job = SELF_IDLE;
        SDL_UnlockMutex(s.mutex);
        return 0;
    }
    return 1;
}

void self_update_start(const char *argv0)
{
    if (s.mutex) return;
    s.mutex = SDL_CreateMutex();
    if (!s.mutex) return;
    self_update_where(argv0, s.v.nro, sizeof(s.v.nro));
    start(SELF_CHECKING);
}

void self_update_status(struct self_update_view *out)
{
    if (!s.mutex) { memset(out, 0, sizeof(*out)); return; }
    reap();
    SDL_LockMutex(s.mutex);
    *out = s.v;
    SDL_UnlockMutex(s.mutex);
}

int self_update_check(void) { return start(SELF_CHECKING); }
int self_update_install(void) { return start(SELF_DOWNLOADING); }
void self_update_cancel(void) { SDL_AtomicSet(&s.cancel, 1); }

void self_update_stop(void)
{
    if (!s.mutex) return;
    SDL_AtomicSet(&s.cancel, 1);
    if (s.thread) { SDL_WaitThread(s.thread, NULL); s.thread = NULL; }
}
