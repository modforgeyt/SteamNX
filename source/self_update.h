/* Updates SteamNX itself from its official GitHub releases
 * (github.com/modforgeyt/SteamNX). The newest release's SteamNX.nro is
 * downloaded over HTTPS next to the running copy, checked against its size
 * and the SHA-256 GitHub publishes for it, checked to be an NRO, and only
 * then put in place. The old copy is kept as SteamNX.nro.bak. Nothing
 * downloaded is ever run before it passed those checks. */
#ifndef STEAMNX_SELF_UPDATE_H
#define STEAMNX_SELF_UPDATE_H

#ifndef STEAMNX_VERSION
#define STEAMNX_VERSION "0.0.0"
#endif

enum self_job { SELF_IDLE, SELF_CHECKING, SELF_DOWNLOADING, SELF_INSTALLING };

struct self_update_view
{
    enum self_job job;
    int checked;       /* GitHub answered with a usable release */
    int newer;         /* that release is newer than this copy */
    int installed_now; /* a new copy was put in place this session */
    int committing;    /* files are being swapped: can't cancel */
    int quiet_error;   /* the error came from the check at start */
    char latest[64], published[32], digest[65];
    unsigned long long size, current, total;
    char nro[512];     /* where this copy lives on the SD card */
    char error[256];
};

/* Compares two versions like "1.2.0", "v1.10.3" or "v1.0.0-beta": <0, 0 or
 * >0. A beta comes before the release with the same numbers. -2 when either
 * can't be read. */
int self_update_compare(const char *a, const char *b);
#include <stddef.h>

/* Where this copy lives: argv[0] when it's a plain path to an .nro on the
 * SD card, otherwise sdmc:/switch/SteamNX/SteamNX.nro. */
void self_update_where(const char *argv0, char *out, size_t size);
/* Picks where this copy lives from argv[0], then checks GitHub once. */
void self_update_start(const char *argv0);
void self_update_status(struct self_update_view *out);
int self_update_check(void);   /* 0 when busy */
int self_update_install(void); /* 0 when busy or nothing newer */
void self_update_cancel(void); /* ignored while files are swapped */
void self_update_stop(void);   /* at exit: cancels and waits */

#endif
