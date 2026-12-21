/* SteamNX - game cover art.
 * Copyright (C) 2026 Modforge (SteamNX). LGPL-2.1-or-later, see LICENSE-LGPL-2.1.
 *
 * One background thread gets each game's cover from Steam's public image
 * server (https only, certificates checked, no account data sent: only the
 * game's number is in the address), keeps a copy on the SD card, and decodes
 * it. Downloaded files are size-limited and their picture size is read from
 * the file header before anything is decoded, so a bad file can't make the
 * decoder allocate huge amounts of memory. Textures are made on the render
 * thread in covers_frame(). */
#include "steplog.h"
#include "covers.h"
#include "ui.h"
#include <SDL2/SDL_image.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#ifndef COVERS_OFFLINE
#include <curl/curl.h>
#endif

#define TILE_W 240
#define TILE_H 360
#define TILE_R 14
#define MAX_BYTES (1536 * 1024)
#define MAX_SIDE 2048
#define MAX_ENTRIES 600
#define MAX_TEXTURES 84
#define MAX_WANTED 48
#define NONE_DAYS 3

enum { E_EMPTY, E_NONE, E_LOADING, E_PENDING, E_READY, E_FAILED };
struct entry {
    uint32_t app;
    int state;
    Uint32 used, retry_at;
    char icon[41];
    SDL_Surface *s_tile, *s_back;
    enum cover_kind kind;
    struct cover cover;
};

static struct entry ent[MAX_ENTRIES];
static uint32_t wanted[MAX_WANTED];
static size_t wanted_n;
static SDL_mutex *mu;
static SDL_cond *cv;
static SDL_Thread *th;
static SDL_atomic_t stopping;
static char dir[256];
static Uint32 frame;

/* ---------- image checks and drawing ---------- */
static unsigned be16(const unsigned char *p) { return (unsigned)p[0] << 8 | p[1]; }
static unsigned long be32(const unsigned char *p) { return (unsigned long)p[0] << 24 | (unsigned long)p[1] << 16 | (unsigned long)p[2] << 8 | p[3]; }

/* Reads the picture size from a JPEG or PNG header without decoding it.
 * Returns "JPG", "PNG" or NULL. */
static const char *image_size(const unsigned char *b, size_t n, unsigned long *w, unsigned long *h)
{
    static const unsigned char png[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    size_t i;
    if (n >= 24 && !memcmp(b, png, 8) && !memcmp(b + 12, "IHDR", 4)) {
        *w = be32(b + 16);
        *h = be32(b + 20);
        return "PNG";
    }
    if (n < 4 || b[0] != 0xFF || b[1] != 0xD8) return NULL;
    i = 2;
    while (i + 4 <= n) {
        unsigned m, len;
        if (b[i] != 0xFF) return NULL;
        while (i + 1 < n && b[i + 1] == 0xFF) ++i; /* fill bytes */
        if (i + 4 > n) return NULL;
        m = b[i + 1];
        if (m == 0x01 || (m >= 0xD0 && m <= 0xD7)) { i += 2; continue; }
        if (m == 0xD9 || m == 0xDA) return NULL; /* image data before any size */
        len = be16(b + i + 2);
        if (len < 2) return NULL;
        if (m >= 0xC0 && m <= 0xCF && m != 0xC4 && m != 0xC8 && m != 0xCC) {
            if (len < 7 || i + 9 > n) return NULL;
            *h = be16(b + i + 5);
            *w = be16(b + i + 7);
            return "JPG";
        }
        i += 2 + (size_t)len;
    }
    return NULL;
}

/* Decodes a checked picture into 32-bit ARGB. */
static SDL_Surface *decode(const unsigned char *b, size_t n)
{
    unsigned long w = 0, h = 0;
    const char *type = image_size(b, n, &w, &h);
    SDL_Surface *s, *argb;
    SDL_RWops *rw;
    if (!type || w < 16 || h < 16 || w > MAX_SIDE || h > MAX_SIDE) return NULL;
    if (!(rw = SDL_RWFromConstMem(b, (int)n))) return NULL;
    steplog_once("covers: first picture decode (%s %lux%lu)", type, w, h);
    if (!(s = IMG_LoadTyped_RW(rw, 1, type))) return NULL;
    steplog_once("covers: first picture decoded");
    if ((unsigned long)s->w != w || (unsigned long)s->h != h) { SDL_FreeSurface(s); return NULL; }
    argb = SDL_ConvertSurfaceFormat(s, SDL_PIXELFORMAT_ARGB8888, 0);
    SDL_FreeSurface(s);
    return argb;
}

static Uint32 *px(SDL_Surface *s, int x, int y) { return (Uint32 *)((Uint8 *)s->pixels + y * s->pitch) + x; }

/* Resizes part of src into part of dst: averaging when shrinking, smooth when enlarging. */
static void scale(SDL_Surface *src, SDL_Rect sr, SDL_Surface *dst, SDL_Rect dr)
{
    int dx, dy;
    double fx = (double)sr.w / dr.w, fy = (double)sr.h / dr.h;
    for (dy = 0; dy < dr.h; ++dy) {
        if (dr.y + dy < 0 || dr.y + dy >= dst->h) continue;
        for (dx = 0; dx < dr.w; ++dx) {
            double acc[4] = {0, 0, 0, 0};
            int x, y, k, cnt = 0;
            Uint32 out = 0;
            if (dr.x + dx < 0 || dr.x + dx >= dst->w) continue;
            if (fx >= 1 && fy >= 1) {
                int x0 = sr.x + (int)(dx * fx), x1 = sr.x + (int)((dx + 1) * fx), y0 = sr.y + (int)(dy * fy), y1 = sr.y + (int)((dy + 1) * fy);
                if (x1 <= x0) x1 = x0 + 1;
                if (y1 <= y0) y1 = y0 + 1;
                if (x1 > src->w) x1 = src->w;
                if (y1 > src->h) y1 = src->h;
                for (y = y0; y < y1; ++y)
                    for (x = x0; x < x1; ++x) {
                        Uint32 p = *px(src, x, y);
                        for (k = 0; k < 4; ++k) acc[k] += (p >> (k * 8)) & 255;
                        ++cnt;
                    }
                if (!cnt) continue;
                for (k = 0; k < 4; ++k) out |= (Uint32)(acc[k] / cnt + 0.5) << (k * 8);
            } else {
                double sx = sr.x + (dx + 0.5) * fx - 0.5, sy = sr.y + (dy + 0.5) * fy - 0.5, ax, ay;
                int ix, iy;
                if (sx < 0) sx = 0;
                if (sy < 0) sy = 0;
                if (sx > src->w - 1) sx = src->w - 1;
                if (sy > src->h - 1) sy = src->h - 1;
                ix = (int)sx; iy = (int)sy;
                ax = sx - ix; ay = sy - iy;
                {
                    int ix1 = ix + 1 < src->w ? ix + 1 : ix, iy1 = iy + 1 < src->h ? iy + 1 : iy;
                    Uint32 p00 = *px(src, ix, iy), p10 = *px(src, ix1, iy), p01 = *px(src, ix, iy1), p11 = *px(src, ix1, iy1);
                    for (k = 0; k < 4; ++k) {
                        double v = ((p00 >> (k * 8)) & 255) * (1 - ax) * (1 - ay) + ((p10 >> (k * 8)) & 255) * ax * (1 - ay) +
                                   ((p01 >> (k * 8)) & 255) * (1 - ax) * ay + ((p11 >> (k * 8)) & 255) * ax * ay;
                        out |= (Uint32)(v + 0.5) << (k * 8);
                    }
                }
            }
            *px(dst, dr.x + dx, dr.y + dy) = out;
        }
    }
}

static SDL_Surface *blank(int w, int h) { return SDL_CreateRGBSurfaceWithFormat(0, w, h, 32, SDL_PIXELFORMAT_ARGB8888); }

static void average(SDL_Surface *s, int *r, int *g, int *b)
{
    unsigned long long t[3] = {0, 0, 0}, n = 0;
    int x, y;
    for (y = 0; y < s->h; y += 4)
        for (x = 0; x < s->w; x += 4) {
            Uint32 p = *px(s, x, y);
            t[0] += (p >> 16) & 255; t[1] += (p >> 8) & 255; t[2] += p & 255; ++n;
        }
    *r = n ? (int)(t[0] / n) : 40; *g = n ? (int)(t[1] / n) : 40; *b = n ? (int)(t[2] / n) : 40;
}

/* A dark gradient in the picture's own colour, behind a header or icon. */
static void backdrop_fill(SDL_Surface *t, int r, int g, int b)
{
    int x, y;
    for (y = 0; y < t->h; ++y) {
        double k = 0.42 - 0.28 * y / t->h;
        Uint32 p = 0xFF000000u | (Uint32)(r * k) << 16 | (Uint32)(g * k) << 8 | (Uint32)(b * k);
        for (x = 0; x < t->w; ++x) *px(t, x, y) = p;
    }
}

static void round_corners(SDL_Surface *s, int r)
{
    int x, y, i, j, c;
    for (y = 0; y < r; ++y)
        for (x = 0; x < r; ++x) {
            int in = 0;
            for (j = 0; j < 4; ++j)
                for (i = 0; i < 4; ++i) {
                    double dx = r - (x + (i + 0.5) / 4), dy = r - (y + (j + 0.5) / 4);
                    in += dx * dx + dy * dy <= (double)r * r;
                }
            for (c = 0; c < 4; ++c) {
                int X = c & 1 ? s->w - 1 - x : x, Y = c & 2 ? s->h - 1 - y : y;
                Uint32 p = *px(s, X, Y);
                Uint32 a = ((p >> 24) * (Uint32)in) / 16;
                *px(s, X, Y) = (p & 0xFFFFFF) | a << 24;
            }
        }
}

/* Makes the grid tile and the small, soft backdrop picture. */
static int compose(SDL_Surface *img, enum cover_kind kind, SDL_Surface **tile, SDL_Surface **back)
{
    SDL_Surface *t = blank(TILE_W, TILE_H), *bk;
    SDL_Rect sr = {0, 0, img->w, img->h};
    int r, g, b;
    if (!t) return 0;
    if (kind == COVER_PORTRAIT) {
        /* crop to 2:3 so it fills the tile */
        if (img->w * 3 > img->h * 2) { sr.w = img->h * 2 / 3; sr.x = (img->w - sr.w) / 2; }
        else { sr.h = img->w * 3 / 2; sr.y = (img->h - sr.h) / 2; }
        scale(img, sr, t, (SDL_Rect){0, 0, TILE_W, TILE_H});
        bk = blank(30, 45);
        if (bk) scale(img, sr, bk, (SDL_Rect){0, 0, 30, 45});
    } else {
        average(img, &r, &g, &b);
        backdrop_fill(t, r, g, b);
        if (kind == COVER_HEADER) {
            int h = TILE_W * img->h / img->w;
            SDL_Surface *soft = blank(8, 12);
            if (h > 200) h = 200;
            if (h < 1) h = 1;
            /* behind it, the middle of the same picture, blurred and dimmed */
            if (soft) {
                SDL_Rect mid = sr;
                int x, y;
                if (img->w * 3 > img->h * 2) { mid.w = img->h * 2 / 3; mid.x = (img->w - mid.w) / 2; }
                if (mid.w < 1) mid.w = 1;
                scale(img, mid, soft, (SDL_Rect){0, 0, 8, 12});
                scale(soft, (SDL_Rect){0, 0, 8, 12}, t, (SDL_Rect){0, 0, TILE_W, TILE_H});
                SDL_FreeSurface(soft);
                for (y = 0; y < TILE_H; ++y)
                    for (x = 0; x < TILE_W; ++x) {
                        Uint32 p = *px(t, x, y);
                        *px(t, x, y) = 0xFF000000u | (((p >> 16) & 255) * 9 / 20) << 16 | (((p >> 8) & 255) * 9 / 20) << 8 | (p & 255) * 9 / 20;
                    }
            }
            scale(img, sr, t, (SDL_Rect){0, (TILE_H - h) / 2, TILE_W, h});
            bk = blank(46, 22);
            if (bk) scale(img, sr, bk, (SDL_Rect){0, 0, 46, 22});
        } else {
            scale(img, sr, t, (SDL_Rect){(TILE_W - 96) / 2, 72, 96, 96});
            bk = blank(8, 8);
            if (bk) scale(img, sr, bk, (SDL_Rect){0, 0, 8, 8});
        }
    }
    if (!bk) { SDL_FreeSurface(t); return 0; }
    round_corners(t, TILE_R);
    *tile = t;
    *back = bk;
    return 1;
}

/* ---------- SD card cache ---------- */
static const char suffix[] = {0, 'p', 'h', 'i'};

static void cache_path(char *out, size_t n, uint32_t app, const char *ext) { snprintf(out, n, "%s/%u%s", dir, app, ext); }

static unsigned char *read_file(const char *path, size_t *n)
{
    FILE *f = fopen(path, "rb");
    unsigned char *b;
    if (!f) return NULL;
    if (!(b = malloc(MAX_BYTES + 1))) { fclose(f); return NULL; }
    *n = fread(b, 1, MAX_BYTES + 1, f);
    fclose(f);
    if (*n == 0 || *n > MAX_BYTES) { free(b); return NULL; }
    return b;
}

#ifndef COVERS_OFFLINE
static void write_file(const char *path, const unsigned char *b, size_t n)
{
    char tmp[320];
    FILE *f;
    int ok;
    if ((size_t)snprintf(tmp, sizeof(tmp), "%s.tmp", path) >= sizeof(tmp)) return;
    if (!(f = fopen(tmp, "wb"))) return;
    ok = fwrite(b, 1, n, f) == n;
    if (fclose(f)) ok = 0;
    if (ok) { unlink(path); ok = !rename(tmp, path); }
    if (!ok) unlink(tmp);
}
#endif

/* ---------- download ---------- */
struct buf { unsigned char *d; size_t n; };

#ifndef COVERS_OFFLINE
static size_t take(char *p, size_t s, size_t m, void *u)
{
    struct buf *b = u;
    size_t n = s * m;
    if (n > MAX_BYTES - b->n) return 0; /* too big: stop */
    memcpy(b->d + b->n, p, n);
    b->n += n;
    return n;
}

static int keep_going(void *u, curl_off_t a, curl_off_t b, curl_off_t c, curl_off_t d)
{
    (void)u; (void)a; (void)b; (void)c; (void)d;
    return SDL_AtomicGet(&stopping) ? 1 : 0;
}

/* 0 got it, 1 the server says there's no such picture, 2 network trouble. */
static int fetch(const char *url, struct buf *b)
{
    CURL *c = curl_easy_init();
    CURLcode rc;
    long status = 0;
    if (!c) return 2;
    b->n = 0;
    curl_easy_setopt(c, CURLOPT_URL, url);
    curl_easy_setopt(c, CURLOPT_PROXY, "");
    curl_easy_setopt(c, CURLOPT_NETRC, (long)CURL_NETRC_IGNORED);
    curl_easy_setopt(c, CURLOPT_PROTOCOLS, (long)CURLPROTO_HTTPS);
    curl_easy_setopt(c, CURLOPT_REDIR_PROTOCOLS, (long)CURLPROTO_HTTPS);
    curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(c, CURLOPT_MAXREDIRS, 3L);
    curl_easy_setopt(c, CURLOPT_SSL_VERIFYPEER, 1L);
    curl_easy_setopt(c, CURLOPT_SSL_VERIFYHOST, 2L);
    curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, 10L);
    curl_easy_setopt(c, CURLOPT_TIMEOUT, 25L);
    curl_easy_setopt(c, CURLOPT_LOW_SPEED_LIMIT, 1024L);
    curl_easy_setopt(c, CURLOPT_LOW_SPEED_TIME, 10L);
    curl_easy_setopt(c, CURLOPT_MAXFILESIZE, (long)MAX_BYTES);
    curl_easy_setopt(c, CURLOPT_USERAGENT, "SteamNX/" STEAMNX_VERSION);
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, take);
    curl_easy_setopt(c, CURLOPT_WRITEDATA, b);
    curl_easy_setopt(c, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(c, CURLOPT_XFERINFOFUNCTION, keep_going);
    steplog_once("%s: first download starting" , "covers");
    rc = curl_easy_perform(c);
    steplog_once("%s: first download done, curl %d", "covers", (int)rc);
    curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &status);
    curl_easy_cleanup(c);
    if (rc == CURLE_OK && status == 200 && b->n) return 0;
    if (status >= 400 && status < 500) return 1;
    return 2;
}
#endif

/* Gets one game's cover, from the SD card or Steam. */
static void load(uint32_t app, const char *icon, enum cover_kind *kind, SDL_Surface **tile, SDL_Surface **back, int *retry)
{
    char path[300];
    struct stat st;
    enum cover_kind k;
    struct buf b = {0, 0};
    unsigned char *data;
    size_t n;
    *kind = COVER_NONE;
    *retry = 0;
    for (k = COVER_PORTRAIT; k <= COVER_ICON; ++k) {
        char ext[4] = {'-', suffix[k], 0, 0};
        SDL_Surface *img;
        cache_path(path, sizeof(path), app, ext);
        if (!(data = read_file(path, &n))) continue;
        img = decode(data, n);
        free(data);
        if (img && compose(img, k, tile, back)) { SDL_FreeSurface(img); *kind = k; return; }
        if (img) SDL_FreeSurface(img);
        unlink(path); /* damaged: fetch it again */
    }
    cache_path(path, sizeof(path), app, ".none");
    if (!stat(path, &st) && time(NULL) - st.st_mtime < NONE_DAYS * 86400) return;
#ifdef COVERS_OFFLINE
    (void)icon; (void)b;
    return;
#else
    {
        static const char *const urls[] = {
            "https://shared.akamai.steamstatic.com/store_item_assets/steam/apps/%u/library_600x900.jpg",
            "https://cdn.akamai.steamstatic.com/steam/apps/%u/library_600x900.jpg",
            "https://shared.akamai.steamstatic.com/store_item_assets/steam/apps/%u/header.jpg",
            "https://cdn.akamai.steamstatic.com/steam/apps/%u/header.jpg",
            "https://cdn.akamai.steamstatic.com/steamcommunity/public/images/apps/%u/%s.jpg",
        };
        static const enum cover_kind kinds[] = {COVER_PORTRAIT, COVER_PORTRAIT, COVER_HEADER, COVER_HEADER, COVER_ICON};
        size_t i;
        int trouble = 0, hexok = strlen(icon) == 40 && strspn(icon, "0123456789abcdef") == 40;
        if (!(b.d = malloc(MAX_BYTES))) { *retry = 1; return; }
        for (i = 0; i < sizeof(urls) / sizeof(urls[0]) && !SDL_AtomicGet(&stopping); ++i) {
            char url[256], ext[4] = {'-', suffix[kinds[i]], 0, 0};
            SDL_Surface *img;
            int got;
            if (kinds[i] == COVER_ICON && !hexok) continue;
            snprintf(url, sizeof(url), urls[i], app, icon);
            got = fetch(url, &b);
            if (got == 2) { trouble = 1; continue; }
            if (got) continue;
            if (!(img = decode(b.d, b.n))) continue;
            if (compose(img, kinds[i], tile, back)) {
                *kind = kinds[i];
                cache_path(path, sizeof(path), app, ext);
                write_file(path, b.d, b.n);
                SDL_FreeSurface(img);
                free(b.d);
                return;
            }
            SDL_FreeSurface(img);
        }
        free(b.d);
        if (trouble || SDL_AtomicGet(&stopping)) *retry = 1;
        else { /* Steam has no picture: don't ask again for a few days */
            FILE *f;
            cache_path(path, sizeof(path), app, ".none");
            if ((f = fopen(path, "w"))) fclose(f);
        }
    }
#endif
}

/* ---------- thread ---------- */
static struct entry *find(uint32_t app)
{
    size_t i;
    for (i = 0; i < MAX_ENTRIES; ++i)
        if (ent[i].state != E_EMPTY && ent[i].app == app) return ent + i;
    return NULL;
}

static int worker(void *unused)
{
    (void)unused;
    SDL_LockMutex(mu);
    while (!SDL_AtomicGet(&stopping)) {
        struct entry *e = NULL;
        size_t i;
        for (i = 0; i < wanted_n && !e; ++i) {
            struct entry *c = find(wanted[i]);
            if (c && c->state == E_NONE) e = c;
        }
        if (!e) { SDL_CondWait(cv, mu); continue; }
        {
            uint32_t app = e->app;
            char icon[41];
            enum cover_kind kind;
            SDL_Surface *tile = NULL, *back = NULL;
            int retry;
            memcpy(icon, e->icon, sizeof(icon));
            e->state = E_LOADING;
            SDL_UnlockMutex(mu);
            steplog_once("covers: worker took game %u", (unsigned)app);
            load(app, icon, &kind, &tile, &back, &retry);
            SDL_LockMutex(mu);
            /* A loading entry is never reused, so e is still this game. */
            e->kind = kind;
            e->s_tile = tile;
            e->s_back = back;
            e->retry_at = retry ? SDL_GetTicks() + 60000 : 0;
            e->state = E_PENDING;
        }
    }
    SDL_UnlockMutex(mu);
    return 0;
}

int covers_start(const char *root)
{
    char steam[256];
    snprintf(steam, sizeof(steam), "%s/steam", root);
    snprintf(dir, sizeof(dir), "%s/steam/covers", root);
    mkdir(steam, 0777);
    if (mkdir(dir, 0777) && errno != EEXIST) return 0;
    mu = SDL_CreateMutex();
    cv = SDL_CreateCond();
    if (!mu || !cv) return 0;
    IMG_Init(IMG_INIT_JPG | IMG_INIT_PNG);
    th = SDL_CreateThreadWithStackSize(worker, "covers", 1024 * 1024, NULL);
    return th != NULL;
}

static void drop_textures(struct entry *e)
{
    if (e->cover.tile) SDL_DestroyTexture(e->cover.tile);
    if (e->cover.backdrop) SDL_DestroyTexture(e->cover.backdrop);
    e->cover.tile = e->cover.backdrop = NULL;
}

void covers_stop(void)
{
    size_t i;
    if (th) {
        SDL_AtomicSet(&stopping, 1);
        SDL_LockMutex(mu);
        SDL_CondSignal(cv);
        SDL_UnlockMutex(mu);
        SDL_WaitThread(th, NULL);
        th = NULL;
    }
    for (i = 0; i < MAX_ENTRIES; ++i) {
        drop_textures(ent + i);
        if (ent[i].s_tile) SDL_FreeSurface(ent[i].s_tile);
        if (ent[i].s_back) SDL_FreeSurface(ent[i].s_back);
        memset(ent + i, 0, sizeof(ent[i]));
    }
    if (cv) SDL_DestroyCond(cv);
    if (mu) SDL_DestroyMutex(mu);
    cv = NULL;
    mu = NULL;
    IMG_Quit();
}

void covers_frame(void)
{
    size_t i, ready = 0;
    if (!mu) return;
    ++frame;
    SDL_LockMutex(mu);
    for (i = 0; i < MAX_ENTRIES; ++i) {
        struct entry *e = ent + i;
        if (e->state == E_PENDING) {
            e->cover.kind = e->kind;
            if (e->kind != COVER_NONE) {
                steplog_once("covers: first texture");
                e->cover.tile = SDL_CreateTextureFromSurface(ren, e->s_tile);
                e->cover.backdrop = SDL_CreateTextureFromSurface(ren, e->s_back);
                if (e->cover.tile) SDL_SetTextureBlendMode(e->cover.tile, SDL_BLENDMODE_BLEND);
                if (!e->cover.tile || !e->cover.backdrop) { drop_textures(e); e->cover.kind = COVER_NONE; }
            }
            if (e->s_tile) SDL_FreeSurface(e->s_tile);
            if (e->s_back) SDL_FreeSurface(e->s_back);
            e->s_tile = e->s_back = NULL;
            e->state = e->cover.kind == COVER_NONE && e->retry_at ? E_FAILED : E_READY;
        } else if (e->state == E_FAILED && (Sint32)(SDL_GetTicks() - e->retry_at) >= 0) {
            e->state = E_NONE; /* network trouble last time: try again */
        }
        if (e->state == E_READY && e->cover.tile) ++ready;
    }
    /* Keep video memory in check: forget the least recently shown pictures.
     * They come back quickly from the SD card. */
    while (ready > MAX_TEXTURES) {
        struct entry *old = NULL;
        for (i = 0; i < MAX_ENTRIES; ++i)
            if (ent[i].state == E_READY && ent[i].cover.tile && frame - ent[i].used > 2 && (!old || ent[i].used < old->used)) old = ent + i;
        if (!old) break;
        drop_textures(old);
        old->state = E_NONE;
        --ready;
    }
    SDL_UnlockMutex(mu);
}

void covers_want(const uint32_t *apps, const char (*icons)[41], size_t n)
{
    size_t i, j;
    if (!mu) return;
    if (n > MAX_WANTED) n = MAX_WANTED;
    SDL_LockMutex(mu);
    for (i = 0; i < n; ++i) wanted[i] = apps[i];
    wanted_n = n;
    for (i = 0; i < n; ++i) {
        struct entry *e = find(apps[i]);
        if (!e) {
            /* reuse an empty slot, or the one shown longest ago that isn't busy or wanted */
            for (j = 0; j < MAX_ENTRIES; ++j) {
                struct entry *c = ent + j;
                size_t k;
                int busy = c->state == E_LOADING || c->state == E_PENDING, want = 0;
                if (c->state == E_EMPTY) { e = c; break; }
                for (k = 0; k < n && !want; ++k) want = wanted[k] == c->app;
                if (!busy && !want && (!e || c->used < e->used)) e = c;
            }
            if (!e) continue;
            drop_textures(e);
            memset(e, 0, sizeof(*e));
            e->app = apps[i];
            e->state = E_NONE;
        }
        snprintf(e->icon, sizeof(e->icon), "%s", icons ? icons[i] : "");
        e->used = frame;
    }
    SDL_CondSignal(cv);
    SDL_UnlockMutex(mu);
}

const struct cover *covers_get(uint32_t app)
{
    const struct cover *c = NULL;
    struct entry *e;
    if (!mu) return NULL;
    SDL_LockMutex(mu);
    if ((e = find(app)) && (e->state == E_READY || e->state == E_FAILED)) {
        e->used = frame;
        c = &e->cover;
    }
    SDL_UnlockMutex(mu);
    return c;
}
