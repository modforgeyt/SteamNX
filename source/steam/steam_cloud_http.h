/* HTTPS transfers to Steam Cloud's storage.
 *
 * Copyright (C) 2026 Modforge (SteamNX). LGPL-2.1-or-later. */
#ifndef STEAMNX_STEAM_CLOUD_HTTP_H
#define STEAMNX_STEAM_CLOUD_HTTP_H
#include "steam_cloud.h"
/* method 1 GET (body into *out, at most max bytes), 3 POST, 4 PUT.
 * The HTTP status, or -1 when refused, stopped or failed. */
int steam_cloud_https(int method, const char *host, const char *path, const struct steam_cloud_header *, size_t headers,
                      const void *body, size_t size, unsigned char **out, size_t *out_size, size_t max,
                      int (*tick)(void *), void *context, const char *agent);
int steam_cloud_host_ok(const char *);
int steam_cloud_path_ok(const char *);
#endif
