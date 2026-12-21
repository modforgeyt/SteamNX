/* SteamNX - every game the account owns, from its licenses. See steam_licenses.h.
 * Copyright (C) 2026 Modforge (SteamNX). LGPL-2.1-or-later, see LICENSE-LGPL-2.1. */
#include "steam_licenses.h"
#include "steplog.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

/* ELicenseFlags that mean the license doesn't give the game now:
 * pending, expired, cancelled by user or admin, fraud lock, not activated. */
#define LICENSE_UNUSABLE (0x04u | 0x08u | 0x10u | 0x20u | 0x400u | 0x800u)
#define LICENSE_SINGLE_PURCHASE 1u /* ELicenseType: bought or given to keep */
#define PACKAGE_BATCH 25 /* small requests: Steam answers each with less at once */
#define APP_BATCH 8

long steam_licenses_parse(const unsigned char *body, size_t size, uint32_t account_id,
                          struct steam_package *out, size_t capacity)
{
    struct steam_wire_reader r = {body, size, 0, 0};
    struct steam_wire_field f;
    long count = 0;
    int n;
    while ((n = steam_wire_next(&r, &f)) == 1) {
        if (f.number == 1) {
            if (f.type != 0) return -1;
            if (f.integer != 1) return -1; /* Steam's eresult: not OK */
        } else if (f.number == 2) {
            struct steam_wire_reader s;
            struct steam_wire_field v;
            uint64_t package = 0, flags = 0, type = 0, minutes = 0, owner = 0, token = 0;
            int m;
            if (f.type != 2) return -1;
            s = (struct steam_wire_reader){f.data, f.size, 0, 0};
            while ((m = steam_wire_next(&s, &v)) == 1) {
                uint64_t *slot = v.number == 1 ? &package : v.number == 4 ? &minutes : v.number == 7 ? &flags
                               : v.number == 9 ? &type : v.number == 12 ? &owner : v.number == 17 ? &token : NULL;
                if (!slot) continue;
                if (v.type != 0) return -1;
                *slot = v.integer;
            }
            if (m < 0) return -1;
            if (!package || package > UINT32_MAX || (flags & LICENSE_UNUSABLE) || type != LICENSE_SINGLE_PURCHASE ||
                minutes || (owner && owner != account_id))
                continue;
            if ((size_t)count < capacity) out[count++] = (struct steam_package){(uint32_t)package, token};
        }
    }
    return n < 0 ? -1 : count;
}

static int cstr(const unsigned char *b, size_t size, size_t *pos, const char **s)
{
    const unsigned char *z = memchr(b + *pos, 0, size - *pos);
    if (!z) return 0;
    *s = (const char *)b + *pos;
    *pos = (size_t)(z - b) + 1;
    return 1;
}

int steam_package_apps(const unsigned char *b, size_t size, uint32_t *out, size_t capacity, size_t *count)
{
    size_t pos = 4;
    int depth = 0, apps_depth = 0, opened = 0;
    *count = 0;
    if (size < 5) return 0;
    while (pos < size) {
        unsigned char t = b[pos++];
        const char *name;
        if (t == 8 || t == 11) {
            if (!depth) break; /* end of the document */
            if (depth == apps_depth) apps_depth = 0;
            --depth;
            continue;
        }
        if (!cstr(b, size, &pos, &name)) return 0;
        switch (t) {
        case 0:
            if (!depth && opened) return 0; /* one root only */
            if (depth == 1 && !strcmp(name, "appids")) apps_depth = 2;
            if (++depth > 32) return 0;
            opened = 1;
            break;
        case 1: {
            const char *value;
            if (!cstr(b, size, &pos, &value)) return 0;
            break;
        }
        case 2: case 3: case 4: case 6:
            if (size - pos < 4) return 0;
            if (t == 2 && depth && depth == apps_depth) {
                uint32_t v = (uint32_t)b[pos] | (uint32_t)b[pos + 1] << 8 | (uint32_t)b[pos + 2] << 16 | (uint32_t)b[pos + 3] << 24;
                if (v && v <= INT32_MAX && *count < capacity) out[(*count)++] = v;
            }
            pos += 4;
            break;
        case 7: case 10:
            if (size - pos < 8) return 0;
            pos += 8;
            break;
        default:
            return 0;
        }
        if (!depth) return 0; /* a value outside the root */
    }
    if (depth || !opened) return 0;
    while (pos < size) if (b[pos++] != 8) return 0;
    return 1;
}

/* Text KeyValues: quoted strings and braces. */
struct text { const unsigned char *p, *end; };
static void space(struct text *t)
{
    for (;;) {
        while (t->p < t->end && *t->p <= 32) ++t->p;
        if (t->end - t->p >= 2 && t->p[0] == '/' && t->p[1] == '/')
            while (t->p < t->end && *t->p != '\n') ++t->p;
        else return;
    }
}
/* Reads a quoted string, keeping at most cap-1 bytes. */
static int string(struct text *t, char *out, size_t cap)
{
    size_t n = 0;
    if (t->p == t->end || *t->p != '"') return 0;
    ++t->p;
    while (t->p < t->end) {
        unsigned char c = *t->p++;
        if (c == '"') { out[n] = 0; return 1; }
        if (c == '\\') {
            if (t->p == t->end) return 0;
            c = *t->p++;
            if (c == 'n') c = '\n';
            else if (c == 't') c = '\t';
        }
        if (!c) return 0;
        if (n + 1 < cap) out[n++] = (char)c;
    }
    return 0;
}

int steam_appinfo_kind(const unsigned char *data, size_t size, int *keep, char name[128])
{
    static const char *const play[] = {"game", "application", "demo", "beta", "mod"};
    struct text t = {data, data + size};
    char key[256], value[256], type[256] = "";
    int depth = 0, path = 0, have_key = 0;
    size_t i;
    /* path: bit 0 = inside "appinfo", bit 1 = inside its "common". */
    name[0] = 0;
    *keep = 0;
    if (!size || size > 4u * 1024 * 1024) return 0;
    if (data[size - 1] == 0) --t.end;
    space(&t);
    if (!string(&t, key, sizeof(key)) || strcmp(key, "appinfo")) return 0;
    have_key = 1;
    for (;;) {
        space(&t);
        if (t.p == t.end) break;
        if (*t.p == '{') {
            ++t.p;
            if (!have_key || ++depth > 64) return 0;
            if (depth == 1) path = 1;
            else if (depth == 2 && path == 1 && !strcmp(key, "common")) path = 3;
            have_key = 0;
        } else if (*t.p == '}') {
            ++t.p;
            if (have_key || !depth) return 0;
            if (depth == 2 && path == 3) path = 1;
            if (--depth == 0) { space(&t); if (t.p != t.end) return 0; break; }
        } else if (!have_key) {
            if (!string(&t, key, sizeof(key))) return 0;
            have_key = 1;
        } else {
            if (!string(&t, value, sizeof(value))) return 0;
            if (depth == 2 && path == 3) {
                if (!strcasecmp(key, "type")) snprintf(type, sizeof(type), "%s", value);
                else if (!strcasecmp(key, "name")) {
                    size_t n = strlen(value);
                    if (n > 127) {
                        n = 127;
                        while (n && ((unsigned char)value[n] & 0xc0) == 0x80) --n;
                    }
                    memcpy(name, value, n);
                    name[n] = 0;
                    for (i = 0; i < n; ++i) if ((unsigned char)name[i] < 32) name[i] = ' ';
                }
            }
            have_key = 0;
        }
    }
    if (depth || !type[0]) return 0;
    for (i = 0; i < sizeof(play) / sizeof(play[0]); ++i) if (!strcasecmp(type, play[i])) *keep = 1;
    return 1;
}

/* What each app is, kept on the card: "appid k name" or "appid x". */
struct known { uint32_t id; char keep; char name[128]; };
struct cache { struct known *e; size_t n, cap; int dirty; };
static int by_known(const void *a, const void *b)
{
    uint32_t x = ((const struct known *)a)->id, y = ((const struct known *)b)->id;
    return (x > y) - (x < y);
}
static struct known *find(struct cache *c, uint32_t id)
{
    struct known k = {.id = id};
    return c->n ? bsearch(&k, c->e, c->n, sizeof(*c->e), by_known) : NULL;
}
static void cache_load(struct cache *c, const char *path)
{
    FILE *f = path && path[0] ? fopen(path, "r") : NULL;
    char line[256];
    if (!f) return;
    while (fgets(line, sizeof(line), f) && c->n < STEAM_LICENSES_APPS_MAX) {
        char *end;
        unsigned long id = strtoul(line, &end, 10);
        struct known k = {0};
        size_t len;
        if (!id || id > INT32_MAX || *end != ' ' || (end[1] != 'k' && end[1] != 'x')) continue;
        k.id = (uint32_t)id;
        k.keep = end[1];
        if (k.keep == 'k') {
            if (end[2] != ' ') continue;
            len = strcspn(end + 3, "\r\n");
            if (!len || len > 127) continue;
            memcpy(k.name, end + 3, len);
        }
        if (c->n == c->cap) {
            size_t cap = c->cap ? c->cap * 2 : 256;
            struct known *e = realloc(c->e, cap * sizeof(*e));
            if (!e) break;
            c->e = e;
            c->cap = cap;
        }
        c->e[c->n++] = k;
    }
    fclose(f);
    qsort(c->e, c->n, sizeof(*c->e), by_known);
}
static int cache_add(struct cache *c, uint32_t id, int keep, const char *name)
{
    if (c->n >= STEAM_LICENSES_APPS_MAX) return 0;
    if (c->n == c->cap) {
        size_t cap = c->cap ? c->cap * 2 : 256;
        struct known *e = realloc(c->e, cap * sizeof(*e));
        if (!e) return 0;
        c->e = e;
        c->cap = cap;
    }
    c->e[c->n] = (struct known){.id = id, .keep = keep ? 'k' : 'x'};
    if (keep) snprintf(c->e[c->n].name, sizeof(c->e[c->n].name), "%s", name[0] ? name : "App");
    ++c->n;
    c->dirty = 1;
    return 1;
}
static void cache_save(struct cache *c, const char *path)
{
    char tmp[600];
    FILE *f;
    size_t i;
    int ok;
    if (!c->dirty || !path || !path[0] || snprintf(tmp, sizeof(tmp), "%s.tmp", path) >= (int)sizeof(tmp)) return;
    qsort(c->e, c->n, sizeof(*c->e), by_known);
    if (!(f = fopen(tmp, "w"))) return;
    ok = 1;
    for (i = 0; i < c->n && ok; ++i)
        ok = (c->e[i].keep == 'k' ? fprintf(f, "%u k %s\n", c->e[i].id, c->e[i].name)
                                  : fprintf(f, "%u x\n", c->e[i].id)) > 0;
    if (fclose(f)) ok = 0;
    if (ok) { unlink(path); ok = !rename(tmp, path); }
    if (!ok) unlink(tmp);
}

struct gather { uint32_t *apps; size_t n, cap; int bad; };
static int package_part(void *context, const struct steam_cm_message *m)
{
    struct gather *g = context;
    struct steam_wire_reader r = {m->body, m->body_size, 0, 0};
    struct steam_wire_field f;
    int n, pending = 0;
    if (m->type != 8904) return -1;
    while ((n = steam_wire_next(&r, &f)) == 1) {
        if (f.number == 6) { if (f.type != 0) return -1; pending = f.integer != 0; }
        if (f.number == 3) {
            struct steam_wire_reader s;
            struct steam_wire_field v;
            const unsigned char *buffer = NULL;
            size_t size = 0, got = 0;
            int k;
            if (f.type != 2) return -1;
            s = (struct steam_wire_reader){f.data, f.size, 0, 0};
            while ((k = steam_wire_next(&s, &v)) == 1)
                if (v.number == 5) { if (v.type != 2) return -1; buffer = v.data; size = v.size; }
            if (k < 0) return -1;
            if (!buffer) continue; /* no token for it: skipped */
            if (g->n >= g->cap || !steam_package_apps(buffer, size, g->apps + g->n, g->cap - g->n, &got)) {
                g->bad = 1;
                continue;
            }
            g->n += got;
        }
    }
    return n < 0 ? -1 : pending;
}

struct kinds { struct cache *cache; unsigned int answered; };
static int app_part(void *context, const struct steam_cm_message *m)
{
    struct kinds *k = context;
    struct steam_wire_reader r = {m->body, m->body_size, 0, 0};
    struct steam_wire_field f;
    int n, pending = 0;
    if (m->type != 8904) return -1;
    while ((n = steam_wire_next(&r, &f)) == 1) {
        if (f.number == 6) { if (f.type != 0) return -1; pending = f.integer != 0; }
        if (f.number == 1) {
            struct steam_wire_reader s;
            struct steam_wire_field v;
            const unsigned char *buffer = NULL;
            size_t size = 0;
            uint64_t id = 0;
            int keep, j;
            char name[128];
            if (f.type != 2) return -1;
            s = (struct steam_wire_reader){f.data, f.size, 0, 0};
            while ((j = steam_wire_next(&s, &v)) == 1) {
                if (v.number == 1) { if (v.type != 0) return -1; id = v.integer; }
                if (v.number == 5) { if (v.type != 2) return -1; buffer = v.data; size = v.size; }
            }
            if (j < 0) return -1;
            if (!id || id > INT32_MAX || !buffer || find(k->cache, (uint32_t)id)) continue;
            if (!steam_appinfo_kind(buffer, size, &keep, name)) continue; /* asked again next time */
            if (cache_add(k->cache, (uint32_t)id, keep, name)) ++k->answered;
        }
    }
    return n < 0 ? -1 : pending;
}

static int by_u32(const void *a, const void *b)
{
    uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b;
    return (x > y) - (x < y);
}
static int by_id(const void *a, const void *b)
{
    uint32_t x = ((const struct steam_game *)a)->app_id, y = ((const struct steam_game *)b)->app_id;
    return (x > y) - (x < y);
}
static int by_name(const void *a, const void *b)
{
    return strcmp(((const struct steam_game *)a)->name, ((const struct steam_game *)b)->name);
}

struct steam_licenses_result steam_licenses_extend(struct steam_backend *b, const unsigned char *list,
                                                   size_t list_size, struct steam_library *lib,
                                                   const char *cache_path, int (*more)(void *), void *context)
{
    struct steam_licenses_result res = {0};
    struct steam_package *packages = calloc(STEAM_LICENSES_MAX, sizeof(*packages));
    struct gather g = {calloc(STEAM_LICENSES_APPS_MAX, sizeof(uint32_t)), 0, STEAM_LICENSES_APPS_MAX, 0};
    struct cache cache = {0};
    struct steam_game *games = NULL;
    unsigned char body[8192];
    long count;
    size_t i, j, used, unique = 0, ask_n = 0;
    uint32_t *ask = NULL;
    size_t *owned = NULL, owned_n = 0;
    int stopped = 0;
    if (!packages || !g.apps) { res.error = 3401; goto out; }
    count = steam_licenses_parse(list, list_size, (uint32_t)(b->account & 0xffffffffu), packages, STEAM_LICENSES_MAX);
    steplog("licenses: %ld usable of %u bytes", count, (unsigned)list_size);
    if (count < 0) { res.error = 3402; goto out; }
    /* Apps of each package, in batches. */
    for (i = 0; i < (size_t)count && !stopped; i += PACKAGE_BATCH) {
        struct steam_wire_writer w = {body, sizeof(body), 0, 0};
        for (j = i; j < (size_t)count && j < i + PACKAGE_BATCH; ++j) {
            unsigned char one[32];
            struct steam_wire_writer p = {one, sizeof(one), 0, 0};
            steam_wire_uint(&p, 1, packages[j].id);
            if (packages[j].token) steam_wire_uint(&p, 2, packages[j].token);
            steam_wire_bytes(&w, 1, one, p.size);
            steam_secret_clear(one, sizeof(one));
        }
        steplog("licenses: asking for packages %u-%u", (unsigned)i, (unsigned)j);
        if (w.failed || !steam_cm_request_parts(b->cm, 8903, b->account, b->session, ++b->job, body, w.size, package_part, &g)) {
            steam_secret_clear(body, sizeof(body));
            res.error = 2000 + steam_cm_error(b->cm);
            if (!res.error || res.error == 2000) res.error = 3403;
            goto out;
        }
        steam_secret_clear(body, sizeof(body));
        steplog("licenses: packages answered, %u apps so far%s", (unsigned)g.n, g.bad ? ", some unreadable" : "");
        if (more && !more(context)) stopped = 1;
    }
    qsort(g.apps, g.n, sizeof(*g.apps), by_u32);
    for (i = 0; i < g.n; ++i) if (!unique || g.apps[unique - 1] != g.apps[i]) g.apps[unique++] = g.apps[i];
    /* Apps the library already has need nothing more. */
    if (lib->count) qsort(lib->games, lib->count, sizeof(*lib->games), by_id);
    ask = calloc(unique ? unique : 1, sizeof(*ask));
    owned = calloc(unique ? unique : 1, sizeof(*owned));
    if (!ask || !owned) { res.error = 3401; goto out; }
    cache_load(&cache, cache_path);
    for (i = 0; i < unique; ++i) {
        struct steam_game key = {.app_id = g.apps[i]}, *have;
        have = lib->count ? bsearch(&key, lib->games, lib->count, sizeof(key), by_id) : NULL;
        if (have) { if (have->shared) owned[owned_n++] = (size_t)(have - lib->games); continue; }
        g.apps[ask_n] = g.apps[i]; /* still to place in the library */
        if (!find(&cache, g.apps[i])) ask[ask_n] = g.apps[i];
        ++ask_n;
    }
    /* Ask Steam what each unknown app is, a few at a time. */
    {
        struct kinds k = {&cache, 0};
        size_t wanted = 0;
        for (i = 0; i < ask_n; ++i) if (ask[i]) ask[wanted++] = ask[i];
        steplog("licenses: %u apps, %u not in the library, %u to look up", (unsigned)unique, (unsigned)ask_n, (unsigned)wanted);
        for (i = 0; i < wanted && !stopped; i += APP_BATCH) {
            struct steam_wire_writer w = {body, sizeof(body), 0, 0};
            size_t before = cache.n;
            for (j = i; j < wanted && j < i + APP_BATCH; ++j) {
                unsigned char one[16];
                struct steam_wire_writer p = {one, sizeof(one), 0, 0};
                steam_wire_uint(&p, 1, ask[j]);
                steam_wire_bytes(&w, 2, one, p.size);
            }
            if (i % (APP_BATCH * 16) == 0) steplog("licenses: looking up apps %u of %u", (unsigned)i, (unsigned)wanted);
            if (w.failed || !steam_cm_request_parts(b->cm, 8903, b->account, b->session, ++b->job, body, w.size, app_part, &k)) {
                res.error = 2000 + steam_cm_error(b->cm);
                if (!res.error || res.error == 2000) res.error = 3404;
                break;
            }
            /* Lookups by id below need the new answers in order. */
            if (cache.n != before) qsort(cache.e, cache.n, sizeof(*cache.e), by_known);
            if (more && !more(context)) stopped = 1;
        }
    }
    steplog("licenses: lookups done, error %u", res.error);
    cache_save(&cache, cache_path);
    if (res.error) goto out;
    /* An app the account owns itself is no longer a family loan. */
    for (i = 0; i < owned_n; ++i) { lib->games[owned[i]].shared = 0; lib->games[owned[i]].lender = 0; }
    /* Build the new library: what it had, then each owned app to play. */
    games = calloc(lib->count + ask_n ? lib->count + ask_n : 1, sizeof(*games));
    if (!games) { res.error = 3401; goto out; }
    if (lib->count) memcpy(games, lib->games, lib->count * sizeof(*games));
    used = lib->count;
    for (i = 0; i < ask_n; ++i) {
        struct known *k = find(&cache, g.apps[i]);
        if (!k) { ++res.unchecked; continue; }
        if (k->keep != 'k') continue;
        if (used >= STEAM_LIBRARY_LIMIT) break;
        games[used] = (struct steam_game){.app_id = k->id};
        snprintf(games[used].name, sizeof(games[used].name), "%s", k->name);
        ++used;
        ++res.added;
    }
    qsort(games, used, sizeof(*games), by_name);
    free(lib->games);
    lib->games = games;
    lib->count = used;
    games = NULL;
    steplog("licenses: library now %u games, %u added", (unsigned)used, res.added);
out:
    if (res.error && lib->count) qsort(lib->games, lib->count, sizeof(*lib->games), by_name);
    if (packages) steam_secret_clear(packages, STEAM_LICENSES_MAX * sizeof(*packages));
    free(packages);
    free(g.apps);
    free(ask);
    free(owned);
    free(cache.e);
    free(games);
    return res;
}
