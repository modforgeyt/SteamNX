/* SteamNX - what Steam's public store page lists for a game.
 * Copyright (C) 2026 Modforge (SteamNX). LGPL-2.1-or-later, see LICENSE-LGPL-2.1.
 *
 * One background thread asks Steam's public store API (appdetails, https
 * only, certificates checked, no account data: only the game's number is in
 * the address) about the game on screen, and keeps three things: the minimum
 * memory listed in its PC requirements, whether Valve Anti-Cheat is listed,
 * and whether it needs an account with the game's maker. The reply is
 * size-limited and read with a strict JSON reader. Nothing is written to the
 * SD card and nothing from the reply is shown as it is. */
#define _GNU_SOURCE /* strcasestr */
#include "reqs.h"
#include "json_reader.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define TEXT_MAX 16384

/* ---------- reading the reply ---------- */

/* A string into out; one too long for it is skipped and gives "". */
static int str_or_skip(struct parser *p, char *out, size_t size)
{
    const unsigned char *at;
    unsigned int depth = p->depth;
    whitespace(p);
    at = p->p;
    out[0] = 0;
    if (json_string(p, out, size)) return 1;
    p->p = at;
    p->depth = depth;
    out[0] = 0;
    return skip_string(p);
}

static int members(struct parser *p, int (*item)(struct parser *, const char *, void *), void *ctx)
{
    char key[48];
    if (!consume(p, '{')) return 0;
    whitespace(p);
    if (p->p < p->end && *p->p == '}') { p->p++; return 1; }
    for (;;) {
        if (!str_or_skip(p, key, sizeof(key)) || !consume(p, ':') || !item(p, key, ctx)) return 0;
        whitespace(p);
        if (p->p < p->end && *p->p == '}') { p->p++; return 1; }
        if (p->p == p->end || *p->p++ != ',') return 0;
    }
}

struct ctx { uint32_t app; int ours, success; struct reqs_view v; char *text; int cat_id; };

static int req_member(struct parser *p, const char *key, void *v)
{
    struct ctx *c = v;
    whitespace(p);
    if (!strcmp(key, "minimum") && p->p < p->end && *p->p == '"') {
        if (!str_or_skip(p, c->text, TEXT_MAX)) return 0;
        c->v.ram_mb = reqs_memory_mb(c->text);
        return 1;
    }
    return skip_value(p);
}

static int cat_member(struct parser *p, const char *key, void *v)
{
    struct ctx *c = v;
    unsigned long long id;
    whitespace(p);
    if (!strcmp(key, "id") && p->p < p->end && isdigit(*p->p)) {
        if (!json_uint(p, &id)) return 0;
        if (id == 8) c->v.anticheat = 1; /* Steam's category 8: Valve Anti-Cheat enabled */
        if (id == 2) c->v.single = 1;    /* Single-player */
        if (id == 36 || id == 38 || id == 20) c->v.online = 1; /* Online PvP, Online Co-op, MMO */
        return 1;
    }
    return skip_value(p);
}

static int data_member(struct parser *p, const char *key, void *v)
{
    struct ctx *c = v;
    whitespace(p);
    if (p->p == p->end) return 0;
    if (!strcmp(key, "pc_requirements") && *p->p == '{') return members(p, req_member, c);
    if (!strcmp(key, "categories") && *p->p == '[') {
        if (!consume(p, '[')) return 0;
        whitespace(p);
        if (p->p < p->end && *p->p == ']') { p->p++; return 1; }
        for (;;) {
            whitespace(p);
            if (p->p < p->end && *p->p == '{') { if (!members(p, cat_member, c)) return 0; }
            else if (!skip_value(p)) return 0;
            whitespace(p);
            if (p->p < p->end && *p->p == ']') { p->p++; return 1; }
            if (p->p == p->end || *p->p++ != ',') return 0;
        }
    }
    if (!strcmp(key, "ext_user_account_notice") && *p->p == '"') {
        char tmp[8];
        if (!str_or_skip(p, tmp, sizeof(tmp))) return 0;
        c->v.other_account = 1;
        return 1;
    }
    return skip_value(p);
}

static int app_member(struct parser *p, const char *key, void *v)
{
    struct ctx *c = v;
    whitespace(p);
    if (!strcmp(key, "success")) return json_bool(p, &c->success);
    if (!strcmp(key, "data") && p->p < p->end && *p->p == '{') return members(p, data_member, c);
    return skip_value(p);
}

static int top_member(struct parser *p, const char *key, void *v)
{
    struct ctx *c = v;
    char want[16];
    whitespace(p);
    snprintf(want, sizeof(want), "%u", (unsigned)c->app);
    if (!strcmp(key, want) && p->p < p->end && *p->p == '{') { c->ours = 1; return members(p, app_member, c); }
    return skip_value(p);
}

unsigned int reqs_memory_mb(const char *t)
{
    const char *s;
    for (s = t; (s = strcasestr(s, "memory")); s += 6) {
        const char *q = s + 6;
        unsigned long whole = 0, tenths = 0;
        int digits = 0;
        /* "Memory:</strong> 8 GB RAM", tags and spaces in between */
        while (*q && (*q == ':' || *q == ' ' || *q == '<' || *q == '>' || *q == '/' || isalpha((unsigned char)*q))) {
            if (*q == '<') { while (*q && *q != '>') ++q; if (*q) ++q; continue; }
            if (isalpha((unsigned char)*q)) break;
            ++q;
        }
        while (isdigit((unsigned char)*q) && digits < 6) { whole = whole * 10 + (unsigned long)(*q++ - '0'); ++digits; }
        if (!digits) continue;
        if (*q == '.' || *q == ',') { ++q; if (isdigit((unsigned char)*q)) tenths = (unsigned long)(*q++ - '0'); while (isdigit((unsigned char)*q)) ++q; }
        while (*q == ' ') ++q;
        if (!strncasecmp(q, "GB", 2)) return whole > 1024 ? 0 : (unsigned)(whole * 1024 + tenths * 1024 / 10);
        if (!strncasecmp(q, "MB", 2)) return whole > 1048576 ? 0 : (unsigned)whole;
    }
    return 0;
}

int reqs_parse(const char *json, size_t len, uint32_t app, struct reqs_view *out)
{
    struct parser p = {(const unsigned char *)json, (const unsigned char *)json + len, 0};
    struct ctx c;
    memset(&c, 0, sizeof(c));
    c.app = app;
    if (!(c.text = malloc(TEXT_MAX))) return 0;
    c.text[0] = 0;
    if (!members(&p, top_member, &c) || !c.ours || !c.success) { free(c.text); return 0; }
    free(c.text);
    whitespace(&p);
    if (p.p != p.end) return 0;
    c.v.state = REQS_READY;
    *out = c.v;
    return 1;
}

/* ---------- the thread ---------- */
#ifndef REQS_NO_NET
#include <SDL2/SDL.h>
#include <curl/curl.h>
#include "steplog.h"

#define MAX_REPLY (512 * 1024)
#define SLOTS 8
#define RETRY_MS (2u * 60u * 1000u)

struct slot { uint32_t app; struct reqs_view v; Uint32 at, used; };
static struct slot slots[SLOTS];
static uint32_t wanted;
static SDL_mutex *mu;
static SDL_cond *cv;
static SDL_Thread *th;
static SDL_atomic_t stopping;

struct reply { char *d; size_t n; };
static size_t take(char *p, size_t s, size_t m, void *u)
{
    struct reply *r = u;
    size_t n = s * m;
    if (n > MAX_REPLY - r->n) return 0;
    memcpy(r->d + r->n, p, n);
    r->n += n;
    return n;
}
static int keep_going(void *u, curl_off_t a, curl_off_t b, curl_off_t c, curl_off_t d)
{
    (void)u; (void)a; (void)b; (void)c; (void)d;
    return SDL_AtomicGet(&stopping) ? 1 : 0;
}

static int fetch(uint32_t app, struct reqs_view *out)
{
    char url[160];
    struct reply r = {0, 0};
    CURL *c;
    CURLcode rc;
    long status = 0;
    int ok = 0;
    if (!(r.d = malloc(MAX_REPLY))) return 0;
    if (!(c = curl_easy_init())) { free(r.d); return 0; }
    snprintf(url, sizeof(url), "https://store.steampowered.com/api/appdetails?appids=%u&l=english", (unsigned)app);
    curl_easy_setopt(c, CURLOPT_URL, url);
    curl_easy_setopt(c, CURLOPT_PROXY, "");
    curl_easy_setopt(c, CURLOPT_NETRC, (long)CURL_NETRC_IGNORED);
    curl_easy_setopt(c, CURLOPT_PROTOCOLS, (long)CURLPROTO_HTTPS);
    curl_easy_setopt(c, CURLOPT_REDIR_PROTOCOLS, (long)CURLPROTO_HTTPS);
    curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 0L);
    curl_easy_setopt(c, CURLOPT_SSL_VERIFYPEER, 1L);
    curl_easy_setopt(c, CURLOPT_SSL_VERIFYHOST, 2L);
    curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, 10L);
    curl_easy_setopt(c, CURLOPT_TIMEOUT, 25L);
    curl_easy_setopt(c, CURLOPT_LOW_SPEED_LIMIT, 512L);
    curl_easy_setopt(c, CURLOPT_LOW_SPEED_TIME, 10L);
    curl_easy_setopt(c, CURLOPT_MAXFILESIZE, (long)MAX_REPLY);
    curl_easy_setopt(c, CURLOPT_ACCEPT_ENCODING, "");
    curl_easy_setopt(c, CURLOPT_USERAGENT, "SteamNX/" STEAMNX_VERSION);
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, take);
    curl_easy_setopt(c, CURLOPT_WRITEDATA, &r);
    curl_easy_setopt(c, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(c, CURLOPT_XFERINFOFUNCTION, keep_going);
    rc = curl_easy_perform(c);
    curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &status);
    curl_easy_cleanup(c);
    if (rc == CURLE_OK && status == 200 && r.n) ok = reqs_parse(r.d, r.n, app, out);
    free(r.d);
    return ok;
}

static struct slot *find(uint32_t app)
{
    size_t i;
    for (i = 0; i < SLOTS; ++i)
        if (slots[i].app == app) return slots + i;
    return NULL;
}

static int worker(void *unused)
{
    (void)unused;
    SDL_LockMutex(mu);
    while (!SDL_AtomicGet(&stopping)) {
        struct slot *s = wanted ? find(wanted) : NULL;
        Uint32 now = SDL_GetTicks();
        uint32_t app;
        struct reqs_view v;
        int ok;
        if (!wanted || (s && (s->v.state == REQS_READY || s->v.state == REQS_LOADING ||
                              (s->v.state == REQS_FAILED && now - s->at < RETRY_MS)))) {
            SDL_CondWaitTimeout(cv, mu, 5000);
            continue;
        }
        if (!s) { /* a free slot, or the one asked for longest ago */
            size_t i;
            for (i = 0; i < SLOTS; ++i)
                if (!s || !slots[i].app || slots[i].used < s->used) { s = slots + i; if (!slots[i].app) break; }
            memset(s, 0, sizeof(*s));
            s->app = wanted;
            s->used = now;
        }
        s->v.state = REQS_LOADING;
        app = s->app;
        SDL_UnlockMutex(mu);
        memset(&v, 0, sizeof(v));
        ok = fetch(app, &v);
        steplog("reqs: app %u details %s", (unsigned)app, ok ? "read" : "not available");
        SDL_LockMutex(mu);
        if ((s = find(app))) { /* still this game's slot: loading slots aren't reused */
            s->v = ok ? v : (struct reqs_view){.state = REQS_FAILED};
            s->at = SDL_GetTicks();
        }
    }
    SDL_UnlockMutex(mu);
    return 0;
}

void reqs_start(void)
{
    if (th) return;
    mu = SDL_CreateMutex();
    cv = SDL_CreateCond();
    if (!mu || !cv) return;
    SDL_AtomicSet(&stopping, 0);
    th = SDL_CreateThreadWithStackSize(worker, "reqs", 256 * 1024, NULL);
}

void reqs_stop(void)
{
    if (th) {
        SDL_LockMutex(mu);
        SDL_AtomicSet(&stopping, 1);
        SDL_CondSignal(cv);
        SDL_UnlockMutex(mu);
        SDL_WaitThread(th, NULL);
        th = NULL;
    }
    if (cv) SDL_DestroyCond(cv);
    if (mu) SDL_DestroyMutex(mu);
    cv = NULL;
    mu = NULL;
    memset(slots, 0, sizeof(slots));
    wanted = 0;
}

void reqs_want(uint32_t app)
{
    if (!mu) return;
    SDL_LockMutex(mu);
    if (wanted != app) {
        struct slot *s;
        wanted = app;
        if ((s = find(app))) s->used = SDL_GetTicks();
        SDL_CondSignal(cv);
    }
    SDL_UnlockMutex(mu);
}

void reqs_get(uint32_t app, struct reqs_view *out)
{
    struct slot *s;
    memset(out, 0, sizeof(*out));
    if (!mu) return;
    SDL_LockMutex(mu);
    if ((s = find(app))) *out = s->v;
    SDL_UnlockMutex(mu);
}
#endif
