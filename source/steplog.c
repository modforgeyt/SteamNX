/* Step log. See steplog.h.
 *
 * Copyright (C) 2026 Modforge (SteamNX). LGPL-2.1-or-later. */
#include <SDL2/SDL.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "steplog.h"

#define MAX_LINES 2000 /* about 150 KB at most */

static char path[300];
static SDL_mutex *mu;
static int lines;

void steplog_start(const char *folder)
{
    char old[320];
    FILE *f;
    if (mu || (size_t)snprintf(path, sizeof(path), "%s/log.txt", folder) >= sizeof(path)) return;
    snprintf(old, sizeof(old), "%s/log-previous.txt", folder);
    remove(old);
    rename(path, old);
    if (!(f = fopen(path, "w"))) { path[0] = 0; return; }
    fclose(f);
    if (!(mu = SDL_CreateMutex())) path[0] = 0;
}

void steplog(const char *fmt, ...)
{
    char line[256];
    va_list ap;
    FILE *f;
    int n;
    if (!path[0]) return;
    n = snprintf(line, sizeof(line), "%10u ", (unsigned)SDL_GetTicks());
    va_start(ap, fmt);
    vsnprintf(line + n, sizeof(line) - (size_t)n - 1, fmt, ap);
    va_end(ap);
    strcat(line, "\n");
    if (mu) SDL_LockMutex(mu);
    if (lines < MAX_LINES && (f = fopen(path, "a"))) {
        fputs(lines + 1 == MAX_LINES ? "         - log full\n" : line, f);
        fclose(f);
        ++lines;
    }
    if (mu) SDL_UnlockMutex(mu);
}
