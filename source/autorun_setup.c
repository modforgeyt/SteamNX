/* Autorun setup for SteamNX. See autorun_setup.h.
 *
 * Copyright (C) 2026 Modforge (SteamNX). LGPL-2.1-or-later.
 *
 * One worker thread at a time does the network and SD card work, using
 * Autorun's own updater and installer (source/autorun, LGPL-2.1-or-later).
 * The UI only reads a copy of the state under a mutex. */
#include <SDL2/SDL.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include "autorun/autorun_install.h"
#include "autorun/autorun_update.h"
#include "autorun_setup.h"

#define NRO_NAME "/wine-nx-runtime.nro"

static struct
{
    SDL_mutex *mutex;
    SDL_Thread *thread;
    SDL_atomic_t cancel, committing, done;
    int want; /* job the thread runs */
    char root[256];
    struct autorun_release release; /* last good answer from GitHub */
    struct autorun_view v;
} s;

static int present(void)
{
    char path[300];
    struct stat st;
    snprintf(path, sizeof(path), "%s%s", s.root, NRO_NAME);
    return !stat(path, &st) && S_ISREG(st.st_mode) && st.st_size > 0;
}

/* Called with the mutex held. */
static void refresh_installed(void)
{
    char tag[64] = "";
    s.v.present = present();
    if (!s.v.present || !autorun_installed_release(s.root, tag, sizeof(tag))) tag[0] = 0;
    snprintf(s.v.installed, sizeof(s.v.installed), "%s", tag);
    s.v.update = s.v.checked && s.v.present && strcmp(s.v.installed, s.v.latest) != 0;
}

static void set_error(const char *msg)
{
    SDL_LockMutex(s.mutex);
    snprintf(s.v.error, sizeof(s.v.error), "%s", msg);
    SDL_UnlockMutex(s.mutex);
}

static int download_progress(void *opaque, unsigned long long current, unsigned long long total)
{
    (void)opaque;
    SDL_LockMutex(s.mutex);
    s.v.current = current;
    s.v.total = total;
    SDL_UnlockMutex(s.mutex);
    return SDL_AtomicGet(&s.cancel);
}

static int install_progress(void *opaque, const char *phase, unsigned long long current, unsigned long long total)
{
    (void)opaque;
    /* Once files start replacing the old ones, the installer finishes or
     * rolls back by itself; it never asks to stop again. */
    if (!strncmp(phase, "Installing", 10) || !strncmp(phase, "Restoring", 9)) SDL_AtomicSet(&s.committing, 1);
    SDL_LockMutex(s.mutex);
    snprintf(s.v.phase, sizeof(s.v.phase), "%s", phase);
    s.v.current = current;
    s.v.total = total;
    s.v.committing = SDL_AtomicGet(&s.committing);
    SDL_UnlockMutex(s.mutex);
    return !SDL_AtomicGet(&s.committing) && SDL_AtomicGet(&s.cancel);
}

static void set_job(enum autorun_job job, const char *phase)
{
    SDL_LockMutex(s.mutex);
    s.v.job = job;
    s.v.current = s.v.total = 0;
    snprintf(s.v.phase, sizeof(s.v.phase), "%s", phase);
    SDL_UnlockMutex(s.mutex);
}

static int check(void)
{
    static struct autorun_release r; /* 17 KB: not on the thread's stack */
    enum autorun_update_result res;
    set_job(AUTORUN_CHECKING, "Looking for the newest Autorun release");
    res = autorun_update_check(&r, download_progress, NULL);
    SDL_LockMutex(s.mutex);
    if (res == AUTORUN_UPDATE_OK) {
        s.release = r;
        s.v.checked = 1;
        snprintf(s.v.latest, sizeof(s.v.latest), "%s", r.tag);
        snprintf(s.v.published, sizeof(s.v.published), "%.10s", r.published);
        snprintf(s.v.digest, sizeof(s.v.digest), "%s", r.digest);
        s.v.size = r.size;
    } else if (res != AUTORUN_UPDATE_CANCELLED) {
        snprintf(s.v.error, sizeof(s.v.error), "%s", autorun_update_error(res));
    }
    refresh_installed();
    SDL_UnlockMutex(s.mutex);
    return res == AUTORUN_UPDATE_OK;
}

static int worker(void *opaque)
{
    (void)opaque;
    if (s.want == AUTORUN_CHECKING) {
        /* First, finish or undo an install that was cut off (power off, a
         * crash). Nothing may start the runtime while this runs. */
        int r = autorun_install_recover(s.root, 0);
        if (r < 0) {
            SDL_LockMutex(s.mutex);
            s.v.recovery = 1;
            snprintf(s.v.error, sizeof(s.v.error), "%s", autorun_install_error(AUTORUN_INSTALL_RECOVERY));
            SDL_UnlockMutex(s.mutex);
        } else {
            if (r == 1 && !autorun_install_finish(s.root)) set_error("Autorun was installed, but its recovery files couldn't be cleared.");
            if (r == 2) set_error("An Autorun install that was cut off was undone. Install it again.");
            check();
        }
    } else {
        struct autorun_release r;
        char archive[768];
        enum autorun_update_result dres;
        enum autorun_install_result ires;
        if (check() && !SDL_AtomicGet(&s.cancel)) {
            SDL_LockMutex(s.mutex);
            r = s.release;
            SDL_UnlockMutex(s.mutex);
            set_job(AUTORUN_DOWNLOADING, "Downloading Autorun");
            dres = autorun_update_download(s.root, &r, archive, sizeof(archive), download_progress, NULL);
            if (dres != AUTORUN_UPDATE_OK) {
                if (dres != AUTORUN_UPDATE_CANCELLED) set_error(autorun_update_error(dres));
            } else {
                set_job(AUTORUN_INSTALLING, "Preparing");
                ires = autorun_install_archive(s.root, archive, r.tag, 0, install_progress, NULL);
                if (ires == AUTORUN_INSTALL_OK) {
                    if (!autorun_install_finish(s.root)) set_error("Autorun was installed, but its recovery files couldn't be cleared.");
                    SDL_LockMutex(s.mutex);
                    s.v.installed_now = 1;
                    SDL_UnlockMutex(s.mutex);
                } else {
                    remove(archive); /* a bad zip isn't kept */
                    SDL_LockMutex(s.mutex);
                    if (ires == AUTORUN_INSTALL_RECOVERY) s.v.recovery = 1;
                    if (ires != AUTORUN_INSTALL_CANCELLED) snprintf(s.v.error, sizeof(s.v.error), "%s", autorun_install_error(ires));
                    SDL_UnlockMutex(s.mutex);
                }
            }
        }
    }
    SDL_LockMutex(s.mutex);
    refresh_installed();
    s.v.job = AUTORUN_IDLE;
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
    if (s.v.recovery) { SDL_UnlockMutex(s.mutex); return 0; } /* never install over a broken journal */
    s.v.error[0] = 0;
    s.v.installed_now = 0;
    s.v.job = job == AUTORUN_CHECKING ? AUTORUN_CHECKING : AUTORUN_DOWNLOADING;
    SDL_UnlockMutex(s.mutex);
    s.want = job;
    SDL_AtomicSet(&s.cancel, 0);
    SDL_AtomicSet(&s.committing, 0);
    SDL_AtomicSet(&s.done, 0);
    s.thread = SDL_CreateThreadWithStackSize(worker, "autorun-setup", 1024 * 1024, NULL);
    if (!s.thread) {
        set_error("Couldn't start the Autorun setup.");
        SDL_LockMutex(s.mutex);
        s.v.job = AUTORUN_IDLE;
        SDL_UnlockMutex(s.mutex);
        return 0;
    }
    return 1;
}

void autorun_setup_start(const char *runtime_dir)
{
    if (s.mutex || strlen(runtime_dir) >= sizeof(s.root)) return;
    snprintf(s.root, sizeof(s.root), "%s", runtime_dir);
    s.mutex = SDL_CreateMutex();
    if (!s.mutex) return;
    SDL_LockMutex(s.mutex);
    refresh_installed();
    SDL_UnlockMutex(s.mutex);
    start(AUTORUN_CHECKING);
}

void autorun_setup_status(struct autorun_view *out)
{
    reap();
    if (!s.mutex) { memset(out, 0, sizeof(*out)); return; }
    SDL_LockMutex(s.mutex);
    *out = s.v;
    SDL_UnlockMutex(s.mutex);
}

int autorun_setup_check(void) { return start(AUTORUN_CHECKING); }
int autorun_setup_install(void) { return start(AUTORUN_INSTALLING); }
void autorun_setup_cancel(void) { SDL_AtomicSet(&s.cancel, 1); }

void autorun_setup_stop(void)
{
    if (s.thread) {
        SDL_AtomicSet(&s.cancel, 1);
        SDL_WaitThread(s.thread, NULL);
        s.thread = NULL;
    }
    if (s.mutex) SDL_DestroyMutex(s.mutex);
    s.mutex = NULL;
}
