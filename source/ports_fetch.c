/* SteamNX - a fan-made port's file downloaded on its own thread.
 * Copyright (C) 2026 Modforge (SteamNX). LGPL-2.1-or-later, see LICENSE-LGPL-2.1.
 * Only from the address made from SteamNX's own list (ports.c), with the
 * size and SHA-256 pinned there checked as it arrives; certificates checked. */
#include "ports_fetch.h"
#include "autorun/autorun_update.h"
#include "steplog.h"
#include <SDL.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

static SDL_Thread *thread;
static SDL_atomic_t state, cancelled; /* state: 0 idle, 1 running, 2 ok, 3 failed */
static SDL_SpinLock lock;
static unsigned long long cur, tot;
static char err[256], target[600];
static const struct port *job;

static int on_progress(void *opaque, unsigned long long done, unsigned long long total)
{
    (void)opaque;
    SDL_AtomicLock(&lock);
    cur = done;
    if (total) tot = total;
    SDL_AtomicUnlock(&lock);
    return SDL_AtomicGet(&cancelled); /* non-zero stops the transfer */
}

static void mkparents(const char *path)
{
    char p[600];
    size_t i;
    if ((size_t)snprintf(p, sizeof(p), "%s", path) >= sizeof(p)) return;
    for (i = 6; p[i]; ++i)
        if (p[i] == '/') { p[i] = 0; mkdir(p, 0777); p[i] = '/'; }
}

static int run(void *unused)
{
    char part[620];
    enum autorun_update_result r;
    (void)unused;
    snprintf(part, sizeof(part), "%s.part", target);
    mkparents(target);
    r = port_file_download(job->repo, job->tag, job->asset, job->size, job->sha256, part, on_progress, NULL);
    if (r == AUTORUN_UPDATE_OK) {
        remove(target);
        if (rename(part, target) || !port_file_mark(job, target)) { remove(part); r = AUTORUN_UPDATE_IO; }
    }
    steplog("port: %s from github.com/%s (%s): %s", job->asset, job->repo, job->tag, r == AUTORUN_UPDATE_OK ? "checked and in place" : autorun_update_error(r));
    switch (r) {
    case AUTORUN_UPDATE_OK: err[0] = 0; break;
    case AUTORUN_UPDATE_CANCELLED: snprintf(err, sizeof(err), "The download was cancelled."); break;
    case AUTORUN_UPDATE_NOT_FOUND:
        snprintf(err, sizeof(err), "%s's release %s is gone from github.com/%s. SteamNX doesn't take the file from anywhere else.", job->name, job->tag, job->repo);
        break;
    case AUTORUN_UPDATE_HASH: case AUTORUN_UPDATE_INVALID:
        snprintf(err, sizeof(err), "The file in %s's release isn't the one SteamNX checked, so it isn't used. A newer SteamNX may know the new one.", job->name);
        break;
    case AUTORUN_UPDATE_IO: snprintf(err, sizeof(err), "SD card error while saving %s.", job->name); break;
    default: snprintf(err, sizeof(err), "Couldn't download %s. Check the internet connection and try again.", job->name); break;
    }
    SDL_AtomicSet(&state, r == AUTORUN_UPDATE_OK ? 2 : 3);
    return 0;
}

int port_fetch_start(const struct port *p, const char *nro)
{
    if (!p || !nro || p->place == PORT_COMPUTER || SDL_AtomicGet(&state) == 1) return 0;
    if (thread) { SDL_WaitThread(thread, NULL); thread = NULL; }
    if ((size_t)snprintf(target, sizeof(target), "%s", nro) >= sizeof(target)) return 0;
    job = p;
    cur = 0;
    tot = p->size;
    err[0] = 0;
    SDL_AtomicSet(&cancelled, 0);
    SDL_AtomicSet(&state, 1);
    if (!(thread = SDL_CreateThread(run, "port-fetch", NULL))) { SDL_AtomicSet(&state, 0); return 0; }
    return 1;
}

int port_fetch_poll(unsigned long long *done, unsigned long long *total, char *why, size_t cap)
{
    int s = SDL_AtomicGet(&state);
    SDL_AtomicLock(&lock);
    if (done) *done = cur;
    if (total) *total = tot;
    SDL_AtomicUnlock(&lock);
    if (s == 1) return 0;
    if (thread) { SDL_WaitThread(thread, NULL); thread = NULL; }
    SDL_AtomicSet(&state, 0);
    if (s == 2) return 1;
    if (why && cap) snprintf(why, cap, "%s", err[0] ? err : "The download didn't finish.");
    return -1;
}

void port_fetch_cancel(void) { SDL_AtomicSet(&cancelled, 1); }
