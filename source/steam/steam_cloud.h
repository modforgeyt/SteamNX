/* SteamNX: Steam Cloud saves (Steam's "Auto-Cloud") for games run through
 * Autorun. Before a game starts, saves that changed in the cloud are brought
 * down; on the next SteamNX start, saves the game changed on the Switch go up.
 * Nothing is ever deleted in the cloud, a copy of anything about to be
 * replaced (on the Switch or in the cloud) is kept first, and when both sides
 * changed the player chooses. Only files under the save rules Steam publishes
 * for the game are handled; files a game keeps through steam_api (Steam's
 * own remote storage) and encrypted files are left alone.
 *
 * Copyright (C) 2026 Modforge (SteamNX). LGPL-2.1-or-later. */
#ifndef STEAMNX_STEAM_CLOUD_H
#define STEAMNX_STEAM_CLOUD_H
#include <stddef.h>
#include <stdint.h>
#include "steam_app.h"

#define STEAM_CLOUD_FILE_MAX (32u * 1024u * 1024u)
#define STEAM_CLOUD_TOTAL_MAX (256ull * 1024u * 1024u)
#define STEAM_CLOUD_FILES_MAX 512
#define STEAM_CLOUD_NAME_MAX 400
#define STEAM_CLOUD_BACKUPS_KEPT 10

enum steam_cloud_call { STEAM_CLOUD_CHANGELIST, STEAM_CLOUD_DOWNLOAD, STEAM_CLOUD_BEGIN_BATCH,
    STEAM_CLOUD_BEGIN_UPLOAD, STEAM_CLOUD_COMMIT_UPLOAD, STEAM_CLOUD_COMPLETE_BATCH };
struct steam_cloud_header { char name[64], value[2048]; };
struct steam_cloud_io {
    void *context;
    /* A Cloud service call. 1 when Steam answered: *result is its EResult and
     * *reply a malloc'd copy of the answer's body (the caller frees it). */
    int (*call)(void *, enum steam_cloud_call, const void *body, size_t size,
                unsigned int *result, unsigned char **reply, size_t *reply_size);
    /* An HTTPS request to Steam's storage host: method 1 GET, 3 POST, 4 PUT.
     * The HTTP status, or -1. For GET, *out is a malloc'd body of at most max bytes. */
    int (*http)(void *, int method, const char *host, const char *path,
                const struct steam_cloud_header *, size_t headers, const void *body, size_t size,
                unsigned char **out, size_t *out_size, size_t max);
    int (*tick)(void *); /* 0 stops the sync */
    void (*progress)(void *, unsigned int done, unsigned int total);
};
enum steam_cloud_choice { STEAM_CLOUD_ASK, STEAM_CLOUD_KEEP_SWITCH, STEAM_CLOUD_KEEP_CLOUD };
struct steam_cloud_job {
    const char *root;        /* the Wine folder (sdmc:/switch/wine) */
    const char *install_dir; /* the game's own folder, or "" */
    uint32_t app_id;
    uint64_t steam_id;
    const struct steam_cloud_rule *rules;
    size_t rule_count;
    enum steam_cloud_choice choice;
    const char *machine; /* the device name Steam shows for uploads */
};
enum steam_cloud_error {
    STEAM_CLOUD_OK = 0,
    STEAM_CLOUD_E_LIST = 4001,     /* the cloud's file list couldn't be read */
    STEAM_CLOUD_E_TOO_BIG = 4002,  /* more files or bytes than SteamNX handles */
    STEAM_CLOUD_E_BACKUP = 4003,   /* a copy couldn't be kept first, so nothing changed */
    STEAM_CLOUD_E_STOPPED = 4004,  /* the connection ended or the sync was stopped */
    STEAM_CLOUD_E_DOWNLOAD = 4005, /* some files didn't come down */
    STEAM_CLOUD_E_UPLOAD = 4006,   /* some files didn't go up */
    STEAM_CLOUD_E_STATE = 4007,    /* the sync record couldn't be written */
    STEAM_CLOUD_E_CONFLICT = 4008, /* both sides changed: nothing was changed, the player chooses */
    STEAM_CLOUD_E_MEMORY = 4009,
};
struct steam_cloud_result {
    unsigned int error;
    unsigned int downloaded, uploaded, same, skipped, conflicts, failed;
    int64_t switch_time, cloud_time; /* the newest file on each side among the conflicts */
    char backup[512];                /* this sync's backup folder, or "" */
};
int steam_cloud_sync(const struct steam_cloud_io *, const struct steam_cloud_job *, struct steam_cloud_result *);

/* A marker that the game was started, so the next SteamNX start uploads what it saved. */
void steam_cloud_mark_played(const char *root, uint32_t app);
size_t steam_cloud_played(const char *root, uint32_t *apps, size_t max);
void steam_cloud_clear_played(const char *root, uint32_t app);

/* For tests. */
int steam_cloud_local_path(const struct steam_cloud_job *, const char *name, char *out, size_t cap);
int steam_cloud_unzip(const unsigned char *, size_t, size_t raw, unsigned char **out);
int steam_cloud_glob(const char *pattern, const char *name);
int steam_cloud_relative_ok(const char *relative, int allow_empty);
#endif
