/* SteamNX - shares its logs and the newest crash report with a phone or
 * computer on the same Wi-Fi, only while the Crash logs screen is open.
 *
 * Copyright (C) 2026 Modforge (SteamNX). LGPL-2.1-or-later, see LICENSE-LGPL-2.1.
 *
 * A small HTTP server answers only GET or HEAD for a few fixed names under a
 * random secret path made when sharing starts (shown as an address and QR
 * code), one connection at a time, with short time limits. The files are a
 * copy taken when sharing starts, with memory dumps and anything that looks
 * like a token taken out. Nothing is uploaded anywhere. */
#ifndef STEAMNX_LOGSHARE_H
#define STEAMNX_LOGSHARE_H
#include <stddef.h>
#include <stdint.h>

struct logshare_view {
    int running;
    unsigned int served;   /* files handed out */
    int has_crash_report;  /* a crash report from SteamNX or Autorun was found */
    int crash_from;        /* 1 SteamNX, 2 Autorun, 0 none */
    char url[96];          /* http://<ip>:<port>/<secret>/ */
    int error;             /* 1 no network address, 2 no free port, 3 out of memory */
};
/* folder: SteamNX's (log.txt, log-previous.txt). crash_dir: Atmosphère's
 * crash_reports. autorun_dir: Autorun's logs: the last game's own log, Autorun's
 * runtime log and the newest other program log. ip: the Switch's address, network byte order. */
int logshare_start(const char *folder, const char *crash_dir, const char *autorun_dir, uint32_t ip);
void logshare_status(struct logshare_view *);
void logshare_stop(void);

/* SteamNX writes folder/last-played.txt when it hands a game to Autorun:
 * exe=<path>, and log-mtime= and log-size= of the game's own Autorun log as
 * it was then (-1 when there was none), so a log the start didn't touch is
 * told apart. */

/* This SteamNX's own NRO, whose build id tells its crash reports from older
 * versions', and its address space, for setup.txt. Called once at start. */
void logshare_self(const char *nro);
void logshare_self_bits(int bits);

/* For tests. */
void logshare_crash_detail(const char *file, const char *report, size_t n, char *out, size_t cap);
int logshare_crash_module(const char *report, size_t n, char *out, size_t cap);
int logshare_crash_owner(const char *module);
size_t logshare_clean(char *text, size_t n);
/* The file a request asks for: 0 index, 1.. a file, -1 anything else. */
int logshare_route(const char *request, size_t n, const char *secret, int *head);
#endif
