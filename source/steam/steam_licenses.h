/* SteamNX - every game the account owns, from its licenses.
 * Copyright (C) 2026 Modforge (SteamNX). LGPL-2.1-or-later, see LICENSE-LGPL-2.1.
 *
 * Steam's owned-games list leaves some owned apps out. The license list Steam
 * sends after logon names every package the account holds; each package lists
 * its apps, and each app's public info says what it is (game, DLC, soundtrack).
 * Only lasting licenses count: expired, pending, cancelled, time-limited
 * (free weekends) and subscription licenses are left out, as are other
 * people's (family sharing has its own list). */
#ifndef STEAMNX_STEAM_LICENSES_H
#define STEAMNX_STEAM_LICENSES_H
#include "steam_backend.h"
#include "steam_library.h"
#include <stddef.h>
#include <stdint.h>

#define STEAM_LICENSES_MAX 8192
#define STEAM_LICENSES_APPS_MAX 65536

struct steam_package { uint32_t id; uint64_t token; };

/* Lasting licenses of this account (account_id is the low 32 bits of the
 * SteamID). Returns the count, or -1 when the message is malformed. */
long steam_licenses_parse(const unsigned char *body, size_t size, uint32_t account_id,
                          struct steam_package *out, size_t capacity);

/* App ids listed in a PICS package buffer (a package id, then binary
 * KeyValues). Returns 1 and the count, or 0 when the buffer is malformed. */
int steam_package_apps(const unsigned char *buffer, size_t size, uint32_t *out,
                       size_t capacity, size_t *count);

/* From PICS app info text: whether the app is something to play (game,
 * application, demo, playtest or mod) and its name. Returns 1 and *keep, or 0
 * when the text is malformed or names no type. */
int steam_appinfo_kind(const unsigned char *text, size_t size, int *keep, char name[128]);

struct steam_licenses_result { unsigned int added, unchecked, error; };

/* Adds the owned apps that the library lacks. What each app is, is kept in
 * cache_path so later refreshes ask Steam only about new apps. more() is
 * asked between requests; returning 0 stops early, keeping what was found.
 * The library is changed only when the result's error is 0. */
struct steam_licenses_result steam_licenses_extend(struct steam_backend *, const unsigned char *list,
                                                   size_t list_size, struct steam_library *,
                                                   const char *cache_path, int (*more)(void *), void *);
#endif
