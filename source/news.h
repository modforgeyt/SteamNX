/* SteamNX - game news from Steam's public news feed.
 * Copyright (C) 2026 Modforge (SteamNX). LGPL-2.1-or-later, see LICENSE-LGPL-2.1. */
#ifndef STEAMNX_NEWS_H
#define STEAMNX_NEWS_H
#include <stddef.h>
#include <stdint.h>

#define NEWS_MAX_ITEMS 6

struct news_item {
    uint32_t app;
    long long date;   /* seconds since 1970, from Steam */
    char title[160];  /* plain text */
    char label[64];   /* where it was posted, e.g. "Community Announcements" */
    char text[1400];  /* plain text, paragraphs split by blank lines */
};

enum news_state { NEWS_NONE, NEWS_LOADING, NEWS_READY, NEWS_FAILED };

/* Starts the news thread. News is kept in memory only. */
int news_start(void);
void news_stop(void);
/* The games to have news for, most wanted first. Replaces the last list. */
void news_want(const uint32_t *apps, size_t n);
/* Copies up to max items for one game, newest first. */
enum news_state news_get(uint32_t app, struct news_item *out, size_t max, size_t *n);
/* Changes whenever any game's news changes, so callers can skip work. */
unsigned news_generation(void);

/* Exposed for tests. news_parse returns the number of items read, or -1 if
 * the reply isn't the JSON Steam sends. news_clean turns Steam's mix of HTML,
 * BBCode and entities into plain text. */
int news_parse(const char *json, size_t len, uint32_t app, struct news_item *out, size_t max);
void news_clean(const char *in, char *out, size_t size);

#endif
