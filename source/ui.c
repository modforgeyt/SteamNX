/* SteamNX - drawing helpers.
 * Copyright (C) 2026 Modforge (SteamNX). LGPL-2.1-or-later, see LICENSE-LGPL-2.1. */
#include "ui.h"
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

SDL_Renderer *ren;
TTF_Font *f_title, *f_big, *f_mid, *f_small, *f_tiny, *f_bold, *f_tile;
Uint32 frame_no;

const SDL_Color C_TEXT = {236, 238, 242, 255}, C_DIM = {158, 166, 178, 255}, C_FAINT = {110, 118, 132, 255},
                C_ACCENT = {26, 159, 255, 255}, C_WARN = {246, 190, 84, 255}, C_BAD = {240, 98, 98, 255},
                C_GOOD = {110, 214, 130, 255}, C_DARK = {18, 20, 26, 255}, C_WHITE = {255, 255, 255, 255};

SDL_Color with_alpha(SDL_Color c, int a) { c.a = (Uint8)(a < 0 ? 0 : a > 255 ? 255 : a); return c; }

/* ---------- text ---------- */
struct cached { TTF_Font *font; Uint32 color, hash; int wrap, maxw; char text[1600]; SDL_Texture *tex; int w, h; Uint32 used; };
#define CACHE_SIZE 256
static struct cached cache[CACHE_SIZE];

static Uint32 pack(SDL_Color c) { return (Uint32)c.r << 24 | (Uint32)c.g << 16 | (Uint32)c.b << 8 | c.a; }

/* FNV-1a, so a cache lookup compares one number before it compares strings. */
static Uint32 hash_str(const char *s)
{
    Uint32 h = 2166136261u;
    while (*s) h = (h ^ (unsigned char)*s++) * 16777619u;
    return h;
}

int text_width(TTF_Font *f, const char *s)
{
    int w = 0, h;
    if (TTF_SizeUTF8(f, s, &w, &h)) return 0;
    return w;
}

/* Cuts s to fit maxw, adding "...", without splitting a UTF-8 character. */
static void fit(TTF_Font *f, const char *s, int maxw, char *out, size_t size)
{
    size_t n = strlen(s);
    snprintf(out, size, "%s", s);
    if (maxw <= 0 || text_width(f, out) <= maxw) return;
    while (n > 0) {
        do --n; while (n > 0 && ((unsigned char)s[n] & 0xC0) == 0x80);
        while (n > 0 && s[n - 1] == ' ') --n;
        snprintf(out, size, "%.*s...", (int)n, s);
        if (text_width(f, out) <= maxw) return;
    }
    snprintf(out, size, "...");
}

static struct cached *render(TTF_Font *f, SDL_Color c, int wrap, int maxw, const char *s)
{
    size_t i, slot = 0;
    int empty = 0;
    char shown[1700];
    SDL_Surface *surf;
    struct cached *e;
    Uint32 h, col = pack(c);
    if (!s[0]) return NULL;
    h = hash_str(s);
    for (i = 0; i < CACHE_SIZE; ++i) {
        e = cache + i;
        if (e->tex && e->hash == h && e->font == f && e->color == col && e->wrap == wrap && e->maxw == maxw && !strcmp(e->text, s)) {
            e->used = frame_no;
            return e;
        }
        if (!empty && (!e->tex || e->used < cache[slot].used)) { slot = i; empty = !e->tex; }
    }
    e = cache + slot;
    if (e->tex) SDL_DestroyTexture(e->tex);
    memset(e, 0, sizeof(*e));
    if (maxw > 0) fit(f, s, maxw, shown, sizeof(shown));
    else snprintf(shown, sizeof(shown), "%s", s);
    surf = wrap > 0 ? TTF_RenderUTF8_Blended_Wrapped(f, shown, c, (Uint32)wrap) : TTF_RenderUTF8_Blended(f, shown, c);
    if (!surf) return NULL;
    e->tex = SDL_CreateTextureFromSurface(ren, surf);
    e->w = surf->w;
    e->h = surf->h;
    SDL_FreeSurface(surf);
    if (!e->tex) return NULL;
    e->font = f;
    e->color = col;
    e->hash = h;
    e->wrap = wrap;
    e->maxw = maxw;
    snprintf(e->text, sizeof(e->text), "%s", s);
    e->used = frame_no;
    return e;
}

int text(TTF_Font *f, int x, int y, SDL_Color c, int align, int maxw, const char *fmt, ...)
{
    char buf[1024];
    va_list ap;
    struct cached *e;
    SDL_Rect dst;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (!(e = render(f, c, 0, maxw, buf))) return 0;
    dst = (SDL_Rect){align == AL_CENTER ? x - e->w / 2 : align == AL_RIGHT ? x - e->w : x, y, e->w, e->h};
    SDL_RenderCopy(ren, e->tex, NULL, &dst);
    return e->w;
}

int text_wrap(TTF_Font *f, int x, int y, SDL_Color c, int wrap, const char *fmt, ...)
{
    char buf[1600];
    va_list ap;
    struct cached *e;
    SDL_Rect dst;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (!(e = render(f, c, wrap, 0, buf))) return 0;
    dst = (SDL_Rect){f == f_tile ? x - e->w / 2 : x, y, e->w, e->h};
    SDL_RenderCopy(ren, e->tex, NULL, &dst);
    return e->h;
}

/* ---------- shapes ---------- */
#define MAX_RADIUS 64
static SDL_Texture *corner[MAX_RADIUS + 1], *ramp_v_tex, *ramp_h_tex;

/* A quarter circle of radius r, white, with smooth (supersampled) edges. */
static SDL_Texture *corner_tex(int r)
{
    SDL_Surface *s;
    int x, y, i, j;
    if (r < 1 || r > MAX_RADIUS) return NULL;
    if (corner[r]) return corner[r];
    if (!(s = SDL_CreateRGBSurfaceWithFormat(0, r, r, 32, SDL_PIXELFORMAT_ARGB8888))) return NULL;
    for (y = 0; y < r; ++y)
        for (x = 0; x < r; ++x) {
            int inside = 0;
            for (j = 0; j < 4; ++j)
                for (i = 0; i < 4; ++i) {
                    double dx = r - (x + (i + 0.5) / 4.0), dy = r - (y + (j + 0.5) / 4.0);
                    inside += dx * dx + dy * dy <= (double)r * r;
                }
            ((Uint32 *)((Uint8 *)s->pixels + y * s->pitch))[x] = (Uint32)(inside * 255 / 16) << 24 | 0xFFFFFF;
        }
    corner[r] = SDL_CreateTextureFromSurface(ren, s);
    SDL_FreeSurface(s);
    if (corner[r]) SDL_SetTextureBlendMode(corner[r], SDL_BLENDMODE_BLEND);
    return corner[r];
}

void fill(int x, int y, int w, int h, SDL_Color c)
{
    SDL_Rect rc = {x, y, w, h};
    if (w <= 0 || h <= 0) return;
    SDL_SetRenderDrawBlendMode(ren, c.a == 255 ? SDL_BLENDMODE_NONE : SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(ren, c.r, c.g, c.b, c.a);
    SDL_RenderFillRect(ren, &rc);
}

void rrect(int x, int y, int w, int h, int r, SDL_Color c)
{
    SDL_Texture *t;
    SDL_Rect d;
    if (w <= 0 || h <= 0) return;
    if (r > w / 2) r = w / 2;
    if (r > h / 2) r = h / 2;
    if (r > MAX_RADIUS) r = MAX_RADIUS;
    if (r < 1 || !(t = corner_tex(r))) { fill(x, y, w, h, c); return; }
    fill(x, y + r, w, h - 2 * r, c);
    fill(x + r, y, w - 2 * r, r, c);
    fill(x + r, y + h - r, w - 2 * r, r, c);
    SDL_SetTextureColorMod(t, c.r, c.g, c.b);
    SDL_SetTextureAlphaMod(t, c.a);
    d = (SDL_Rect){x, y, r, r};
    SDL_RenderCopyEx(ren, t, NULL, &d, 0, NULL, SDL_FLIP_NONE);
    d.x = x + w - r;
    SDL_RenderCopyEx(ren, t, NULL, &d, 0, NULL, SDL_FLIP_HORIZONTAL);
    d.y = y + h - r;
    SDL_RenderCopyEx(ren, t, NULL, &d, 0, NULL, (SDL_RendererFlip)(SDL_FLIP_HORIZONTAL | SDL_FLIP_VERTICAL));
    d.x = x;
    SDL_RenderCopyEx(ren, t, NULL, &d, 0, NULL, SDL_FLIP_VERTICAL);
}

void shadow(int x, int y, int w, int h, int r, int strength)
{
    int i;
    for (i = 4; i >= 1; --i)
        rrect(x - i * 3, y - i * 3 + 6, w + i * 6, h + i * 6, r + i * 3, (SDL_Color){0, 0, 0, (Uint8)(strength / (i + 1))});
}

void ramp(int x, int y, int w, int h, SDL_Color c, int down, int reverse)
{
    SDL_Texture *t = down ? ramp_v_tex : ramp_h_tex;
    SDL_Rect d = {x, y, w, h};
    if (!t || w <= 0 || h <= 0) return;
    SDL_SetTextureColorMod(t, c.r, c.g, c.b);
    SDL_SetTextureAlphaMod(t, c.a);
    SDL_RenderCopyEx(ren, t, NULL, &d, 0, NULL, reverse ? (down ? SDL_FLIP_VERTICAL : SDL_FLIP_HORIZONTAL) : SDL_FLIP_NONE);
}

void progress(int x, int y, int w, int h, double frac, SDL_Color c)
{
    int fw;
    if (frac < 0) frac = 0;
    if (frac > 1) frac = 1;
    rrect(x, y, w, h, h / 2, (SDL_Color){255, 255, 255, 40});
    fw = (int)(w * frac);
    if (fw > 0) rrect(x, y, fw < h ? h : fw, h, h / 2, c);
}

int button_glyph(int x, int y, const char *b)
{
    int round = strlen(b) == 1 && strchr("ABXY", b[0]) != NULL;
    int w = round ? 30 : text_width(f_bold, b) + 20;
    if (w < 30) w = 30;
    rrect(x, y, w, 30, 15, (SDL_Color){236, 238, 242, 255});
    text(f_bold, x + w / 2, y + 15 - TTF_FontHeight(f_bold) / 2, C_DARK, AL_CENTER, 0, "%s", b);
    return w;
}

void hint_bar(const char *const *pairs, int n)
{
    int i, x = SW - 40;
    fill(0, SH - 62, SW, 62, (SDL_Color){14, 20, 27, 235});
    fill(0, SH - 62, SW, 1, (SDL_Color){255, 255, 255, 22});
    /* Right-aligned, like the Switch's own menus. */
    static const char *const order[] = {"A", "B", "X", "Y", "+", "-", "L", "R", "ZR"};
    for (i = n - 1; i >= 0; --i) {
        int lw = pairs[i * 2 + 1][0] ? text_width(f_small, pairs[i * 2 + 1]) : 0, right = x, k;
        x -= lw;
        if (lw) {
            text(f_small, x, SH - 31 - TTF_FontHeight(f_small) / 2, C_TEXT, AL_LEFT, 0, "%s", pairs[i * 2 + 1]);
            x -= 10;
        }
        {
            int round = strlen(pairs[i * 2]) == 1 && strchr("ABXY", pairs[i * 2][0]) != NULL;
            int gw = round ? 30 : text_width(f_bold, pairs[i * 2]) + 20;
            if (gw < 30) gw = 30;
            x -= gw;
            button_glyph(x, SH - 46, pairs[i * 2]);
        }
        /* a tap on a hint presses its button: ids 601 and up, in this order */
        for (k = 0; k < 9; ++k)
            if (!strcmp(pairs[i * 2], order[k])) hit(601 + k, x - 6, SH - 58, right - x + 12, 54);
        x -= lw ? 34 : 8;
    }
}

void spinner(int x, int y, int r)
{
    int i;
    double t = SDL_GetTicks() / 1000.0;
    for (i = 0; i < 8; ++i) {
        double a = i * M_PI / 4 + t * 4;
        int alpha = 60 + (int)(195 * fmod(i / 8.0 + t * 0.64, 1.0));
        rrect(x + (int)(cos(a) * r) - 5, y + (int)(sin(a) * r) - 5, 10, 10, 5, with_alpha(C_ACCENT, alpha));
    }
}

SDL_Color app_color(uint32_t app, int light)
{
    /* hue from the app id, low saturation so it sits behind white text */
    uint32_t h = app * 2654435761u;
    double hue = (h % 360) / 60.0, s = 0.45, v = light ? 0.42 : 0.22, f = hue - (int)hue;
    double p = v * (1 - s), q = v * (1 - s * f), t = v * (1 - s * (1 - f)), r, g, b;
    switch ((int)hue) {
    case 0: r = v; g = t; b = p; break;
    case 1: r = q; g = v; b = p; break;
    case 2: r = p; g = v; b = t; break;
    case 3: r = p; g = q; b = v; break;
    case 4: r = t; g = p; b = v; break;
    default: r = v; g = p; b = q; break;
    }
    return (SDL_Color){(Uint8)(r * 255), (Uint8)(g * 255), (Uint8)(b * 255), 255};
}

void copy_cover(SDL_Texture *tex, int x, int y, int w, int h, int alpha)
{
    int tw, th;
    SDL_Rect src, dst = {x, y, w, h};
    if (!tex || SDL_QueryTexture(tex, NULL, NULL, &tw, &th) || tw <= 0 || th <= 0 || w <= 0 || h <= 0) return;
    if ((double)tw / th > (double)w / h) { src.h = th; src.w = th * w / h; src.x = (tw - src.w) / 2; src.y = 0; }
    else { src.w = tw; src.h = tw * h / w; src.y = (th - src.h) / 2; src.x = 0; }
    if (src.w < 1) src.w = 1;
    if (src.h < 1) src.h = 1;
    SDL_SetTextureAlphaMod(tex, (Uint8)alpha);
    SDL_RenderCopy(ren, tex, &src, &dst);
    SDL_SetTextureAlphaMod(tex, 255);
}

/* ---------- touch ---------- */
#define MAX_HITS 96
static struct { int id; SDL_Rect r; } hits[2][MAX_HITS];
static int hit_n[2], cur;

void hits_begin(void) { cur ^= 1; hit_n[cur] = 0; }
void hit(int id, int x, int y, int w, int h)
{
    if (hit_n[cur] < MAX_HITS) {
        hits[cur][hit_n[cur]].id = id;
        hits[cur][hit_n[cur]++].r = (SDL_Rect){x, y, w, h};
    }
}
int hit_test(int x, int y)
{
    int i, last = cur ^ 1;
    SDL_Point pt = {x, y};
    /* last drawn wins: dialogs are drawn after what they cover */
    for (i = hit_n[last] - 1; i >= 0; --i)
        if (SDL_PointInRect(&pt, &hits[last][i].r)) return hits[last][i].id;
    return -1;
}

/* ---------- setup ---------- */
static TTF_Font *open_font(const void *data, int size, int px, int bold)
{
    TTF_Font *f = TTF_OpenFontRW(SDL_RWFromConstMem(data, size), 1, px);
    if (f && bold) TTF_SetFontStyle(f, TTF_STYLE_BOLD);
    return f;
}

int ui_init(SDL_Renderer *r, const void *font, int size)
{
    SDL_Surface *s;
    int i;
    ren = r;
    f_title = open_font(font, size, 40, 1);
    f_big = open_font(font, size, 28, 1);
    f_mid = open_font(font, size, 23, 0);
    f_small = open_font(font, size, 19, 0);
    f_tiny = open_font(font, size, 16, 0);
    f_bold = open_font(font, size, 18, 1);
    f_tile = open_font(font, size, 20, 1);
    if (!f_title || !f_big || !f_mid || !f_small || !f_tiny || !f_bold || !f_tile) return 0;
    TTF_SetFontWrappedAlign(f_tile, TTF_WRAPPED_ALIGN_CENTER);
    if ((s = SDL_CreateRGBSurfaceWithFormat(0, 1, 256, 32, SDL_PIXELFORMAT_ARGB8888))) {
        for (i = 0; i < 256; ++i) ((Uint32 *)((Uint8 *)s->pixels + i * s->pitch))[0] = (Uint32)i << 24 | 0xFFFFFF;
        ramp_v_tex = SDL_CreateTextureFromSurface(ren, s);
        SDL_FreeSurface(s);
    }
    if ((s = SDL_CreateRGBSurfaceWithFormat(0, 256, 1, 32, SDL_PIXELFORMAT_ARGB8888))) {
        for (i = 0; i < 256; ++i) ((Uint32 *)s->pixels)[i] = (Uint32)i << 24 | 0xFFFFFF;
        ramp_h_tex = SDL_CreateTextureFromSurface(ren, s);
        SDL_FreeSurface(s);
    }
    if (ramp_v_tex) SDL_SetTextureBlendMode(ramp_v_tex, SDL_BLENDMODE_BLEND);
    if (ramp_h_tex) SDL_SetTextureBlendMode(ramp_h_tex, SDL_BLENDMODE_BLEND);
    return ramp_v_tex && ramp_h_tex;
}

void ui_quit(void)
{
    int i;
    for (i = 0; i < CACHE_SIZE; ++i)
        if (cache[i].tex) SDL_DestroyTexture(cache[i].tex);
    for (i = 0; i <= MAX_RADIUS; ++i)
        if (corner[i]) SDL_DestroyTexture(corner[i]);
    if (ramp_v_tex) SDL_DestroyTexture(ramp_v_tex);
    if (ramp_h_tex) SDL_DestroyTexture(ramp_h_tex);
    TTF_CloseFont(f_title); TTF_CloseFont(f_big); TTF_CloseFont(f_mid); TTF_CloseFont(f_small);
    TTF_CloseFont(f_tiny); TTF_CloseFont(f_bold); TTF_CloseFont(f_tile);
}
