/* SteamNX - game news from Steam's public news feed.
 * Copyright (C) 2026 Modforge (SteamNX). LGPL-2.1-or-later, see LICENSE-LGPL-2.1.
 *
 * One background thread asks Steam's public Web API (ISteamNews/GetNewsForApp,
 * https only, certificates checked, no key and no account data: only the
 * game's number is in the address) for the latest posts about each game the
 * screen wants. Replies are size-limited, read with a strict JSON reader, and
 * turned into plain text: no HTML is shown, no links are opened and no
 * pictures are loaded. Nothing is written to the SD card. */
#include "steplog.h"
#include "news.h"
#include "json_reader.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* ---------- reading Steam's reply ---------- */

/* Like json_string, but keeps reading past what fits and cuts the copy at a
 * whole UTF-8 character, so one long field doesn't spoil the whole reply. */
static int jstr(struct parser *p, char *out, size_t size)
{
    size_t used = 0;
    int full = 0;
    whitespace(p);
    if (!size || p->p == p->end || *p->p++ != '"') return 0;
    while (p->p < p->end) {
        uint32_t code;
        char tmp[5];
        size_t n = 0, i;
        unsigned char c = *p->p++;
        if (c == '"') {
            /* drop a character the cut left unfinished */
            size_t k = used, need;
            while (k > 0 && ((unsigned char)out[k - 1] & 0xC0) == 0x80) --k;
            if (k > 0 && (unsigned char)out[k - 1] >= 0xC0) {
                unsigned char lead = (unsigned char)out[k - 1];
                need = (lead & 0xE0) == 0xC0 ? 2 : (lead & 0xF0) == 0xE0 ? 3 : 4;
                if (used - (k - 1) < need) used = k - 1;
            }
            out[used] = 0;
            return 1;
        }
        if (c < 0x20) return 0;
        if (c != '\\') {
            if (full || used + 1 >= size) full = 1;
            else out[used++] = (char)c;
            continue;
        }
        if (p->p == p->end) return 0;
        c = *p->p++;
        if (c == '"' || c == '\\' || c == '/') code = c;
        else if (c == 'b' || c == 'f') code = ' ';
        else if (c == 'n') code = '\n';
        else if (c == 'r') code = '\r';
        else if (c == 't') code = '\t';
        else if (c == 'u') {
            uint32_t low;
            if (p->end - p->p < 4 || !hex4(p->p, &code)) return 0;
            p->p += 4;
            if (code >= 0xd800 && code <= 0xdbff) {
                if (p->end - p->p < 6 || p->p[0] != '\\' || p->p[1] != 'u' || !hex4(p->p + 2, &low) || low < 0xdc00 || low > 0xdfff) return 0;
                p->p += 6;
                code = 0x10000 + ((code - 0xd800) << 10) + low - 0xdc00;
            } else if (code >= 0xdc00 && code <= 0xdfff) return 0;
        } else return 0;
        if (!code || full || !emit_utf8(code, tmp, sizeof(tmp), &n)) continue;
        if (used + n >= size) { full = 1; continue; }
        for (i = 0; i < n; ++i) out[used++] = tmp[i];
    }
    return 0;
}

/* Calls item() for each member of an object: the key is read, the parser is
 * left at the value, and item() must consume it. */
static int each_member(struct parser *p, int (*item)(struct parser *, const char *, void *), void *ctx)
{
    char key[48];
    if (!consume(p, '{')) return 0;
    whitespace(p);
    if (p->p < p->end && *p->p == '}') { p->p++; return 1; }
    for (;;) {
        if (!jstr(p, key, sizeof(key)) || !consume(p, ':') || !item(p, key, ctx)) return 0;
        whitespace(p);
        if (p->p < p->end && *p->p == '}') { p->p++; return 1; }
        if (p->p == p->end || *p->p++ != ',') return 0;
    }
}

struct parse_ctx { uint32_t app; struct news_item *out; size_t max, n; struct news_item cur; int got_title; };

static int news_member(struct parser *p, const char *key, void *v)
{
    struct parse_ctx *c = v;
    whitespace(p);
    if (p->p < p->end && *p->p == '"') {
        if (!strcmp(key, "title")) { c->got_title = 1; return jstr(p, c->cur.title, sizeof(c->cur.title)); }
        if (!strcmp(key, "contents")) return jstr(p, c->cur.text, sizeof(c->cur.text));
        if (!strcmp(key, "feedlabel")) return jstr(p, c->cur.label, sizeof(c->cur.label));
    } else if (!strcmp(key, "date") && p->p < p->end && isdigit(*p->p)) {
        unsigned long long d;
        if (!json_uint(p, &d)) return 0;
        c->cur.date = d > 4102444800ull ? 0 : (long long)d; /* nothing after 2100 */
        return 1;
    }
    return skip_value(p);
}

static int items(struct parser *p, struct parse_ctx *c)
{
    if (!consume(p, '[')) return 0;
    whitespace(p);
    if (p->p < p->end && *p->p == ']') { p->p++; return 1; }
    for (;;) {
        whitespace(p);
        if (p->p < p->end && *p->p == '{') {
            memset(&c->cur, 0, sizeof(c->cur));
            c->got_title = 0;
            if (!each_member(p, news_member, c)) return 0;
            if (c->got_title && c->n < c->max) {
                struct news_item *o = c->out + c->n++;
                o->app = c->app;
                o->date = c->cur.date;
                news_clean(c->cur.title, o->title, sizeof(o->title));
                news_clean(c->cur.label, o->label, sizeof(o->label));
                news_clean(c->cur.text, o->text, sizeof(o->text));
                if (!o->title[0]) --c->n;
            }
        } else if (!skip_value(p)) return 0;
        whitespace(p);
        if (p->p < p->end && *p->p == ']') { p->p++; return 1; }
        if (p->p == p->end || *p->p++ != ',') return 0;
    }
}

static int appnews_member(struct parser *p, const char *key, void *v)
{
    whitespace(p);
    if (!strcmp(key, "newsitems") && p->p < p->end && *p->p == '[') return items(p, v);
    return skip_value(p);
}

static int top_member(struct parser *p, const char *key, void *v)
{
    whitespace(p);
    if (!strcmp(key, "appnews") && p->p < p->end && *p->p == '{') return each_member(p, appnews_member, v);
    return skip_value(p);
}

int news_parse(const char *json, size_t len, uint32_t app, struct news_item *out, size_t max)
{
    struct parser p = {(const unsigned char *)json, (const unsigned char *)json + len, 0};
    struct parse_ctx c;
    memset(&c, 0, sizeof(c));
    c.app = app;
    c.out = out;
    c.max = max;
    if (!each_member(&p, top_member, &c)) return -1;
    whitespace(&p);
    if (p.p != p.end) return -1;
    return (int)c.n;
}

/* ---------- plain text ---------- */
struct out { char *d; size_t size, n; int space, lines; };

/* Adds bytes, never splitting a UTF-8 character; spaces and line breaks are
 * collapsed and only written once something follows them. */
static void put(struct out *o, const char *s, size_t n)
{
    if (!n) return;
    if (o->n) {
        const char *gap = o->lines >= 2 ? "\n\n" : o->lines ? "\n" : o->space ? " " : "";
        size_t g = strlen(gap);
        if (o->n + g >= o->size) { o->size = o->n + 1; return; }
        memcpy(o->d + o->n, gap, g);
        o->n += g;
    }
    o->space = o->lines = 0;
    if (o->n + n >= o->size) { o->size = o->n + 1; return; } /* full: write no more */
    memcpy(o->d + o->n, s, n);
    o->n += n;
}
static void brk(struct out *o, int lines) { if (lines > o->lines) o->lines = lines; }

static int tag_char(char c) { return isalnum((unsigned char)c) || strchr("_=/ \"':.#-?&%*;,()+", c); }

static int entity(const char *s, char *out)
{
    static const struct { const char *name; const char *text; } names[] = {
        {"amp;", "&"}, {"lt;", "<"}, {"gt;", ">"}, {"quot;", "\""}, {"apos;", "'"}, {"nbsp;", " "},
        {"mdash;", "-"}, {"ndash;", "-"}, {"hellip;", "..."}, {"rsquo;", "'"}, {"lsquo;", "'"},
        {"rdquo;", "\""}, {"ldquo;", "\""}, {"copy;", "(c)"}, {"reg;", "(R)"}, {"trade;", "(TM)"},
    };
    size_t i;
    if (s[0] == '#') {
        unsigned long v = 0;
        int k = 1, hex = s[1] == 'x' || s[1] == 'X', digits = 0;
        size_t n = 0;
        if (hex) k = 2;
        for (; digits < 7 && (hex ? isxdigit((unsigned char)s[k]) : isdigit((unsigned char)s[k])); ++k, ++digits)
            v = v * (hex ? 16 : 10) + (unsigned long)(isdigit((unsigned char)s[k]) ? s[k] - '0' : (tolower((unsigned char)s[k]) - 'a' + 10));
        if (!digits || s[k] != ';') return 0;
        if (v < 0x20 || (v >= 0x7F && v < 0xA0) || (v >= 0xD800 && v <= 0xDFFF) || v > 0x10FFFF) v = ' ';
        if (!emit_utf8((uint32_t)v, out, 5, &n)) return 0; /* out holds at least 8 */
        out[n] = 0;
        return k + 1;
    }
    for (i = 0; i < sizeof(names) / sizeof(names[0]); ++i) {
        size_t l = strlen(names[i].name);
        if (!strncmp(s, names[i].name, l)) { strcpy(out, names[i].text); return (int)l; }
    }
    return 0;
}

void news_clean(const char *in, char *out, size_t size)
{
    struct out o = {out, size, 0, 0, 0};
    const char *s = in;
    if (!size) return;
    while (*s && o.n + 1 < o.size) {
        unsigned char c = (unsigned char)*s;
        if (c == '<' && (isalpha((unsigned char)s[1]) || s[1] == '/' || s[1] == '!')) {
            const char *e = strchr(s, '>');
            if (e && e - s < 400) {
                const char *t = s + (s[1] == '/' ? 2 : 1);
                if (!strncasecmp(t, "br", 2) || !strncasecmp(t, "li", 2)) brk(&o, 1);
                else if (!strncasecmp(t, "p", 1) || !strncasecmp(t, "h", 1) || !strncasecmp(t, "div", 3) || !strncasecmp(t, "ul", 2)) brk(&o, 2);
                else o.space = 1;
                s = e + 1;
                continue;
            }
        }
        if (c == '[' && (isalpha((unsigned char)s[1]) || s[1] == '/' || s[1] == '*')) {
            const char *e = s + 1;
            while (*e && *e != ']' && e - s < 120 && tag_char(*e)) ++e;
            if (*e == ']') {
                const char *t = s + (s[1] == '/' ? 2 : 1);
                if (*t == '*') { brk(&o, 1); put(&o, "\xE2\x80\xA2 ", 4); }
                else if (!strncasecmp(t, "br", 2)) brk(&o, 1);
                else if (!strncasecmp(t, "p]", 2) || (tolower((unsigned char)*t) == 'h' && isdigit((unsigned char)t[1])) || !strncasecmp(t, "list", 4) ||
                         !strncasecmp(t, "img", 3) || !strncasecmp(t, "previewyoutube", 14) || !strncasecmp(t, "hr", 2))
                    brk(&o, 2);
                /* a picture or video: drop what's between the tags too */
                if (!strncasecmp(s, "[img", 4) || !strncasecmp(s, "[previewyoutube", 15) || !strncasecmp(s, "[video", 6)) {
                    const char *close = strchr(e, '[');
                    if (close && close[1] == '/' && close - e < 600) {
                        const char *ce = strchr(close, ']');
                        if (ce) e = ce;
                    }
                }
                s = e + 1;
                continue;
            }
        }
        /* {STEAM_CLAN_IMAGE}/... and similar placeholders, with the path after them */
        if (c == '{' && isupper((unsigned char)s[1])) {
            const char *e = s + 1;
            while (*e && (isupper((unsigned char)*e) || *e == '_') && e - s < 40) ++e;
            if (*e == '}') {
                s = e + 1;
                while (*s && !isspace((unsigned char)*s) && *s != '[' && *s != '<') ++s;
                o.space = 1;
                continue;
            }
        }
        /* links aren't opened here, so they aren't shown either */
        if ((c == 'h' || c == 'H') && (!strncasecmp(s, "http://", 7) || !strncasecmp(s, "https://", 8))) {
            while (*s && !isspace((unsigned char)*s) && *s != '[' && *s != '<' && *s != '"') ++s;
            o.space = 1;
            continue;
        }
        if (c == '&') {
            char e[8];
            int used = entity(s + 1, e);
            if (used) {
                if (!strcmp(e, " ")) o.space = 1;
                else put(&o, e, strlen(e));
                s += used + 1;
                continue;
            }
        }
        if (c == '\n') { brk(&o, s[1] == '\n' || (s[1] == '\r' && s[2] == '\n') ? 2 : 1); ++s; continue; }
        if (c == '\r') { ++s; continue; }
        if (c < 0x20 || c == 0x7F || c == ' ') { o.space = 1; ++s; continue; }
        {
            size_t len = c < 0x80 ? 1 : (c & 0xE0) == 0xC0 ? 2 : (c & 0xF0) == 0xE0 ? 3 : (c & 0xF8) == 0xF0 ? 4 : 0, k;
            if (!len) { ++s; continue; } /* stray byte */
            for (k = 1; k < len; ++k)
                if (((unsigned char)s[k] & 0xC0) != 0x80) break;
            if (k < len) { ++s; continue; } /* cut-off character */
            put(&o, s, len);
            s += len;
        }
    }
    while (o.n > 0 && (out[o.n - 1] == ' ' || out[o.n - 1] == '\n')) --o.n;
    out[o.n < size ? o.n : size - 1] = 0;
}

/* ---------- the news thread ---------- */
#ifndef NEWS_NO_NET
#include <SDL2/SDL.h>
#include <curl/curl.h>

#define MAX_APPS 48
#define MAX_WANT 24
#define MAX_REPLY (256 * 1024)
#define FRESH_MS (30u * 60u * 1000u)
#define RETRY_MS (2u * 60u * 1000u)

struct slot {
    uint32_t app;
    enum news_state state;
    Uint32 at, used;
    size_t n;
    struct news_item item[NEWS_MAX_ITEMS];
};

static struct slot slots[MAX_APPS];
static uint32_t want[MAX_WANT];
static size_t want_n;
static unsigned generation;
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

/* The number of items, or -1 on trouble. */
static int fetch(uint32_t app, struct news_item *out, struct reply *r)
{
    char url[200];
    CURL *c = curl_easy_init();
    CURLcode rc;
    long status = 0;
    if (!c) return -1;
    r->n = 0;
    snprintf(url, sizeof(url), "https://api.steampowered.com/ISteamNews/GetNewsForApp/v2/?appid=%u&count=%d&maxlength=1200&format=json",
             (unsigned)app, NEWS_MAX_ITEMS);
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
    curl_easy_setopt(c, CURLOPT_WRITEDATA, r);
    curl_easy_setopt(c, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(c, CURLOPT_XFERINFOFUNCTION, keep_going);
    steplog_once("%s: first download starting" , "news");
    rc = curl_easy_perform(c);
    steplog_once("%s: first download done, curl %d", "news", (int)rc);
    curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &status);
    curl_easy_cleanup(c);
    if (rc != CURLE_OK || status != 200 || !r->n) return -1;
    return news_parse(r->d, r->n, app, out, NEWS_MAX_ITEMS);
}

static struct slot *find(uint32_t app)
{
    size_t i;
    for (i = 0; i < MAX_APPS; ++i)
        if (slots[i].app == app) return slots + i;
    return NULL;
}

/* The next wanted game whose news is missing or old; marks it loading. */
static uint32_t next_job(Uint32 now)
{
    size_t i, k;
    for (i = 0; i < want_n; ++i) {
        struct slot *s = find(want[i]);
        if (s && s->state == NEWS_LOADING) continue;
        if (s && s->state == NEWS_READY && now - s->at < FRESH_MS) continue;
        if (s && s->state == NEWS_FAILED && now - s->at < RETRY_MS) continue;
        if (!s) { /* take a free slot, or the one asked for least recently */
            struct slot *old = NULL;
            for (k = 0; k < MAX_APPS; ++k) {
                if (!slots[k].app) { old = slots + k; break; }
                if (slots[k].state != NEWS_LOADING && (!old || slots[k].used < old->used)) old = slots + k;
            }
            if (!old) return 0;
            memset(old, 0, sizeof(*old));
            old->app = want[i];
            old->used = now;
            s = old;
        }
        s->state = NEWS_LOADING;
        return want[i];
    }
    return 0;
}

static int worker(void *u)
{
    static struct news_item got[NEWS_MAX_ITEMS];
    struct reply r = {malloc(MAX_REPLY), 0};
    (void)u;
    if (!r.d) return 0;
    SDL_LockMutex(mu);
    while (!SDL_AtomicGet(&stopping)) {
        uint32_t app = next_job(SDL_GetTicks());
        int n;
        struct slot *s;
        if (!app) { SDL_CondWaitTimeout(cv, mu, 1000); continue; }
        SDL_UnlockMutex(mu);
        memset(got, 0, sizeof(got));
        steplog_once("news: worker took game %u", (unsigned)app);
        n = fetch(app, got, &r);
        SDL_LockMutex(mu);
        if ((s = find(app))) {
            s->at = SDL_GetTicks();
            if (n >= 0) {
                s->n = (size_t)n;
                memcpy(s->item, got, sizeof(got));
                s->state = NEWS_READY;
            } else if (s->n) s->state = NEWS_READY; /* keep what we had; try again later */
            else s->state = NEWS_FAILED;
            if (n < 0 && s->n) s->at = SDL_GetTicks() - FRESH_MS + RETRY_MS;
            ++generation;
        }
    }
    SDL_UnlockMutex(mu);
    free(r.d);
    return 0;
}

int news_start(void)
{
    if (th) return 1;
    SDL_AtomicSet(&stopping, 0);
    if (!(mu = SDL_CreateMutex()) || !(cv = SDL_CreateCond())) return 0;
    th = SDL_CreateThreadWithStackSize(worker, "news", 1024 * 1024, NULL);
    return th != NULL;
}

void news_stop(void)
{
    if (!th) return;
    SDL_LockMutex(mu);
    SDL_AtomicSet(&stopping, 1);
    SDL_CondSignal(cv);
    SDL_UnlockMutex(mu);
    SDL_WaitThread(th, NULL);
    th = NULL;
    SDL_DestroyCond(cv);
    SDL_DestroyMutex(mu);
    cv = NULL;
    mu = NULL;
}

void news_want(const uint32_t *apps, size_t n)
{
    size_t i;
    Uint32 now = SDL_GetTicks();
    if (!mu) return;
    if (n > MAX_WANT) n = MAX_WANT;
    if (!apps) n = 0;
    SDL_LockMutex(mu);
    if (n != want_n || (n && memcmp(want, apps, n * sizeof(*apps)))) {
        memcpy(want, apps, n * sizeof(*apps));
        want_n = n;
        SDL_CondSignal(cv);
    }
    for (i = 0; i < n; ++i) {
        struct slot *s = find(apps[i]);
        if (s) s->used = now;
    }
    SDL_UnlockMutex(mu);
}

enum news_state news_get(uint32_t app, struct news_item *out, size_t max, size_t *n)
{
    enum news_state st = NEWS_NONE;
    struct slot *s;
    *n = 0;
    if (!mu) return NEWS_NONE;
    SDL_LockMutex(mu);
    if ((s = find(app))) {
        st = s->state;
        *n = s->n < max ? s->n : max;
        memcpy(out, s->item, *n * sizeof(*out));
    }
    SDL_UnlockMutex(mu);
    return st;
}

unsigned news_generation(void)
{
    unsigned g;
    if (!mu) return 0;
    SDL_LockMutex(mu);
    g = generation;
    SDL_UnlockMutex(mu);
    return g;
}
#endif
