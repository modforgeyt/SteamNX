/* Steam Cloud saves. See steam_cloud.h.
 *
 * Copyright (C) 2026 Modforge (SteamNX). LGPL-2.1-or-later.
 *
 * Message shapes follow steammessages_cloud.steamclient.proto (SteamDatabase
 * Protobufs). The sync compares each file's SHA-1 on the Switch, in the cloud
 * and at the last sync (kept in <root>/steam/cloud/<app>.state):
 *   same on both sides             nothing to do
 *   only the cloud changed         download (the Switch copy is kept first)
 *   only the Switch changed        upload (the cloud copy is kept first)
 *   both changed                   the player chooses; nothing changes until then
 * Copies go to <root>/steam/cloud-backups/<app>/<date-time>/{switch,cloud}/. */
#define _POSIX_C_SOURCE 200809L
#include "steam_cloud.h"
#include "steam_hash.h"
#include "steam_wire.h"
#include "../steplog.h"
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <zlib.h>

#define BODY_MAX 7000 /* a CM request body must fit in 8 KB with its header */

/* ---------- names and places ---------- */

static const struct { const char *token, *folder; } roots[] = {
    {"WinMyDocuments", "drive_c/users/steamuser/Documents"},
    {"WinAppDataLocal", "drive_c/users/steamuser/AppData/Local"},
    {"WinAppDataLocalLow", "drive_c/users/steamuser/AppData/LocalLow"},
    {"WinAppDataRoaming", "drive_c/users/steamuser/AppData/Roaming"},
    {"WinSavedGames", "drive_c/users/steamuser/Saved Games"},
    {"GameInstall", NULL}, /* the game's own folder */
};

/* A relative path Steam named: '/'-separated, no empty, "." or ".." part, no
 * drive, no character a FAT or Windows name can't hold, no part ending in a
 * space or dot, at most 16 parts. */
int steam_cloud_relative_ok(const char *s, int allow_empty)
{
    size_t len = 0, parts = 0;
    const char *p = s;
    if (!s) return 0;
    if (!*s) return allow_empty;
    if (strlen(s) > 300) return 0;
    for (;;) {
        unsigned char c = (unsigned char)*p;
        if (c == '/' || !c) {
            if (!len) return 0;
            if (len == 1 && p[-1] == '.') return 0;
            if (len == 2 && p[-1] == '.' && p[-2] == '.') return 0;
            if (p[-1] == ' ' || p[-1] == '.') return 0;
            if (len > 255 || ++parts > 16) return 0;
            if (!c) return 1;
            len = 0;
        } else {
            if (c < 0x20 || c == 0x7f || strchr("\\:*?\"<>|", c)) return 0;
            ++len;
        }
        ++p;
    }
}

static const char *root_folder(const struct steam_cloud_job *j, const char *token, size_t n, char *out, size_t cap)
{
    size_t i;
    for (i = 0; i < sizeof(roots) / sizeof(roots[0]); ++i)
        if (strlen(roots[i].token) == n && !strncasecmp(roots[i].token, token, n)) {
            int w;
            if (!roots[i].folder) {
                if (!j->install_dir || !j->install_dir[0]) return NULL;
                w = snprintf(out, cap, "%s", j->install_dir);
            } else w = snprintf(out, cap, "%s/%s", j->root, roots[i].folder);
            return w > 0 && (size_t)w < cap ? roots[i].token : NULL;
        }
    return NULL;
}

/* "%WinAppDataLocalLow%Studio/Game/save.dat" -> its place on the SD card. */
int steam_cloud_local_path(const struct steam_cloud_job *j, const char *name, char *out, size_t cap)
{
    const char *close;
    char base[512];
    int w;
    if (!name || name[0] != '%' || !(close = strchr(name + 1, '%')) || close == name + 1) return 0;
    if (!root_folder(j, name + 1, (size_t)(close - name - 1), base, sizeof(base))) return 0;
    if (!steam_cloud_relative_ok(close + 1, 0)) return 0;
    w = snprintf(out, cap, "%s/%s", base, close + 1);
    return w > 0 && (size_t)w < cap;
}

/* '*' and '?' as in Steam's patterns, letters in either case (FAT ignores it). */
int steam_cloud_glob(const char *pat, const char *name)
{
    const char *star = NULL, *mark = NULL;
    while (*name) {
        unsigned char a = (unsigned char)*pat, b = (unsigned char)*name;
        if (a >= 'A' && a <= 'Z') a += 32;
        if (b >= 'A' && b <= 'Z') b += 32;
        if (*pat == '*') { star = pat++; mark = name; continue; }
        if (*pat && (*pat == '?' || a == b)) { ++pat; ++name; continue; }
        if (!star) return 0;
        pat = star + 1;
        name = ++mark;
    }
    while (*pat == '*') ++pat;
    return !*pat;
}

/* {64BitSteamID} and {Steam3AccountID} in a rule's folder. */
static int expand(const char *in, uint64_t steam_id, char *out, size_t cap)
{
    size_t n = 0;
    while (*in) {
        char num[24];
        const char *add = NULL;
        size_t k;
        if (*in == '{') {
            if (!strncmp(in, "{64BitSteamID}", 14)) { snprintf(num, sizeof(num), "%llu", (unsigned long long)steam_id); in += 14; }
            else if (!strncmp(in, "{Steam3AccountID}", 17)) { snprintf(num, sizeof(num), "%u", (unsigned)(steam_id & 0xffffffffu)); in += 17; }
            else return 0;
            add = num;
        }
        if (add) {
            k = strlen(add);
            if (n + k >= cap) return 0;
            memcpy(out + n, add, k);
            n += k;
        } else {
            if (n + 1 >= cap) return 0;
            out[n++] = *in++;
        }
    }
    out[n] = 0;
    /* "./x", "x/" and "." mean the same folder */
    while (out[0] == '.' && out[1] == '/') memmove(out, out + 2, strlen(out + 2) + 1);
    if (!strcmp(out, ".")) out[0] = 0;
    n = strlen(out);
    while (n && out[n - 1] == '/') out[--n] = 0;
    return 1;
}

/* ---------- files ---------- */

static int mkdirs(const char *name)
{
    char buf[1024], *p;
    struct stat st;
    size_t n = strlen(name);
    if (n >= sizeof(buf)) return 0;
    memcpy(buf, name, n + 1);
    p = strchr(buf, ':');
    p = p && p[1] == '/' ? p + 2 : buf + 1;
    for (;; ++p)
        if (*p == '/' || !*p) {
            char c = *p;
            *p = 0;
            if (lstat(buf, &st)) {
                if (errno != ENOENT || mkdir(buf, 0777)) return 0;
            } else if (!S_ISDIR(st.st_mode)) return 0;
            *p = c;
            if (!c) break;
        }
    return 1;
}
static int parents(const char *name)
{
    char p[1024], *end;
    if (strlen(name) >= sizeof(p)) return 0;
    strcpy(p, name);
    if (!(end = strrchr(p, '/'))) return 0;
    *end = 0;
    return mkdirs(p);
}
static int regular(const char *path, uint64_t *size, int64_t *mtime)
{
    struct stat st;
    if (lstat(path, &st) || !S_ISREG(st.st_mode)) return 0;
    if (size) *size = (uint64_t)st.st_size;
    if (mtime) *mtime = (int64_t)st.st_mtime;
    return 1;
}
static int file_sha(const char *path, unsigned char out[20], uint64_t expect)
{
    unsigned char buf[16384];
    struct steam_sha1 s;
    uint64_t total = 0;
    size_t n;
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    steam_sha1_begin(&s);
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) { steam_sha1_update(&s, buf, n); total += n; }
    steam_sha1_end(&s, out);
    n = ferror(f);
    fclose(f);
    return !n && total == expect;
}
static int write_all(const char *path, const void *data, size_t size)
{
    char tmp[1100];
    FILE *f;
    int ok;
    if ((size_t)snprintf(tmp, sizeof(tmp), "%s.steamnx-part", path) >= sizeof(tmp) || !parents(path)) return 0;
    if (!(f = fopen(tmp, "wb"))) return 0;
    ok = fwrite(data, 1, size, f) == size;
    ok = !fclose(f) && ok;
    if (ok) {
        /* the copy kept first is in the backup folder */
        if (regular(path, NULL, NULL)) remove(path);
        ok = !rename(tmp, path);
    }
    if (!ok) remove(tmp);
    return ok;
}
static int copy_file(const char *from, const char *to)
{
    unsigned char buf[16384];
    char tmp[1100];
    FILE *in, *out;
    size_t n;
    int ok = 1;
    if ((size_t)snprintf(tmp, sizeof(tmp), "%s.steamnx-part", to) >= sizeof(tmp) || !parents(to)) return 0;
    if (!(in = fopen(from, "rb"))) return 0;
    if (!(out = fopen(tmp, "wb"))) { fclose(in); return 0; }
    while ((n = fread(buf, 1, sizeof(buf), in)) > 0)
        if (fwrite(buf, 1, n, out) != n) { ok = 0; break; }
    if (ferror(in)) ok = 0;
    fclose(in);
    if (fclose(out)) ok = 0;
    if (ok) { if (regular(to, NULL, NULL)) remove(to); ok = !rename(tmp, to); }
    if (!ok) remove(tmp);
    return ok;
}

/* ---------- the zip a compressed cloud file comes in ---------- */

static uint32_t le16(const unsigned char *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8; }
static uint32_t le32(const unsigned char *p) { return le16(p) | le16(p + 2) << 16; }

/* One file in a zip, stored or deflated, exactly raw bytes when unpacked. */
int steam_cloud_unzip(const unsigned char *z, size_t size, size_t raw, unsigned char **out)
{
    size_t i, start, cd, data, method, comp, plain, local, nlen, elen;
    unsigned char *buf;
    *out = NULL;
    if (size < 22 || raw > STEAM_CLOUD_FILE_MAX) return 0;
    start = size > 22 + 65535 ? size - 22 - 65535 : 0;
    for (i = size - 22 + 1; i-- > start;)
        if (!memcmp(z + i, "PK\5\6", 4)) break;
    if (i < start || i == (size_t)-1 || memcmp(z + i, "PK\5\6", 4)) return 0;
    if (le16(z + i + 4) || le16(z + i + 6) || le16(z + i + 8) != 1 || le16(z + i + 10) != 1) return 0;
    cd = le32(z + i + 16);
    if (cd > i || i - cd < 46 || memcmp(z + cd, "PK\1\2", 4)) return 0;
    if (le16(z + cd + 8) & 1) return 0; /* encrypted */
    method = le16(z + cd + 10);
    comp = le32(z + cd + 20);
    plain = le32(z + cd + 24);
    local = le32(z + cd + 42);
    if (plain != raw || (method != 0 && method != 8)) return 0;
    if (local > size || size - local < 30 || memcmp(z + local, "PK\3\4", 4)) return 0;
    nlen = le16(z + local + 26);
    elen = le16(z + local + 28);
    data = local + 30 + nlen + elen;
    if (data > size || comp > size - data) return 0;
    if (!(buf = malloc(raw ? raw : 1))) return 0;
    if (method == 0) {
        if (comp != raw) { free(buf); return 0; }
        memcpy(buf, z + data, raw);
    } else {
        z_stream s;
        int r;
        memset(&s, 0, sizeof(s));
        if (inflateInit2(&s, -15) != Z_OK) { free(buf); return 0; }
        s.next_in = (Bytef *)(z + data);
        s.avail_in = (uInt)comp;
        s.next_out = buf;
        s.avail_out = (uInt)raw;
        r = inflate(&s, Z_FINISH);
        if (r != Z_STREAM_END || s.total_out != raw) { inflateEnd(&s); free(buf); return 0; }
        inflateEnd(&s);
    }
    *out = buf;
    return 1;
}

/* ---------- the sync ---------- */

enum action { ACT_NONE, ACT_SAME, ACT_DOWN, ACT_UP, ACT_CONFLICT, ACT_SKIP };
struct entry {
    char name[STEAM_CLOUD_NAME_MAX], path[640];
    int local, remote, base, action, unreadable;
    unsigned char lsha[20], rsha[20], bsha[20];
    uint64_t lsize, rsize;
    int64_t ltime, rtime;
};
struct sync {
    const struct steam_cloud_io *io;
    const struct steam_cloud_job *job;
    struct steam_cloud_result *r;
    struct entry *e;
    size_t n;
    unsigned int done, total;
    uint64_t bytes;
    int backup_made, refused;
};

static struct entry *find(struct sync *s, const char *name)
{
    size_t i;
    for (i = 0; i < s->n; ++i)
        if (!strcasecmp(s->e[i].name, name)) return s->e + i;
    return NULL;
}
static struct entry *add(struct sync *s, const char *name)
{
    struct entry *e = find(s, name);
    if (e) return e;
    if (s->n == STEAM_CLOUD_FILES_MAX || strlen(name) >= STEAM_CLOUD_NAME_MAX) return NULL;
    e = s->e + s->n;
    memset(e, 0, sizeof(*e));
    strcpy(e->name, name);
    if (!steam_cloud_local_path(s->job, name, e->path, sizeof(e->path))) return NULL;
    ++s->n;
    return e;
}
static void step(struct sync *s)
{
    ++s->done;
    if (s->io->progress) s->io->progress(s->io->context, s->done, s->total);
}
static int going(struct sync *s) { return !s->io->tick || s->io->tick(s->io->context); }

static int hexval(int c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; }
static int sha_from(const unsigned char *d, size_t n, unsigned char out[20])
{
    size_t i;
    if (n == 20) { memcpy(out, d, 20); return 1; }
    if (n != 40) return 0;
    for (i = 0; i < 20; ++i) {
        int a = hexval(d[2 * i]), b = hexval(d[2 * i + 1]);
        if (a < 0 || b < 0) return 0;
        out[i] = (unsigned char)(a << 4 | b);
    }
    return 1;
}

static void state_path(const struct steam_cloud_job *j, char *out, size_t cap)
{
    snprintf(out, cap, "%s/steam/cloud/%u.state", j->root, (unsigned)j->app_id);
}
static void load_state(struct sync *s)
{
    char path[400], line[STEAM_CLOUD_NAME_MAX + 64];
    unsigned long long id = 0;
    FILE *f;
    state_path(s->job, path, sizeof(path));
    if (!(f = fopen(path, "r"))) return;
    if (!fgets(line, sizeof(line), f) || sscanf(line, "steamnx_cloud_v1 %llu", &id) != 1 || id != s->job->steam_id) {
        fclose(f); /* another account's record means nothing here */
        return;
    }
    while (fgets(line, sizeof(line), f)) {
        size_t len = strlen(line);
        unsigned char sha[20];
        struct entry *e;
        if (!len || line[len - 1] != '\n') break; /* too long or cut short */
        line[--len] = 0;
        if (len < 42 || line[40] != ' ' || !sha_from((unsigned char *)line, 40, sha)) continue;
        if (!(e = add(s, line + 41))) continue;
        memcpy(e->bsha, sha, 20);
        e->base = 1;
    }
    fclose(f);
}
static int save_state(struct sync *s)
{
    char path[400], tmp[420];
    FILE *f;
    size_t i, k;
    int ok;
    state_path(s->job, path, sizeof(path));
    snprintf(tmp, sizeof(tmp), "%s.part", path);
    if (!parents(path) || !(f = fopen(tmp, "w"))) return 0;
    ok = fprintf(f, "steamnx_cloud_v1 %llu\n", (unsigned long long)s->job->steam_id) > 0;
    for (i = 0; ok && i < s->n; ++i) {
        if (!s->e[i].base) continue;
        for (k = 0; k < 20; ++k) fprintf(f, "%02x", s->e[i].bsha[k]);
        ok = fprintf(f, " %s\n", s->e[i].name) > 0;
    }
    ok = !fclose(f) && ok;
    if (ok) { remove(path); ok = !rename(tmp, path); }
    if (!ok) remove(tmp);
    return ok;
}

/* A Cloud call with a reply that has to be read. */
static int call(struct sync *s, enum steam_cloud_call c, const struct steam_wire_writer *w, unsigned char **reply, size_t *size)
{
    unsigned int result = 0;
    *reply = NULL;
    *size = 0;
    if (w->failed || !going(s)) return 0;
    if (!s->io->call(s->io->context, c, w->data, w->size, &result, reply, size)) return 0;
    if (result != 1) { free(*reply); *reply = NULL; s->refused = (int)result; return 0; }
    return 1;
}

static int read_changelist(struct sync *s)
{
    unsigned char body[64], *reply, *prefix_data[256];
    size_t size, prefix_size[256], prefixes = 0;
    struct steam_wire_writer w = {body, sizeof(body), 0, 0};
    struct steam_wire_reader r;
    struct steam_wire_field f;
    int n, ok = 1;
    steam_wire_uint(&w, 1, s->job->app_id);
    steam_wire_uint(&w, 2, 0); /* the whole list, not changes since a number */
    if (!call(s, STEAM_CLOUD_CHANGELIST, &w, &reply, &size)) return 0;
    /* the folder prefixes first: files name theirs by number */
    r = (struct steam_wire_reader){reply, size, 0, 0};
    while ((n = steam_wire_next(&r, &f)) == 1)
        if (f.number == 4) {
            if (f.type != 2 || prefixes == 256) { ok = 0; break; }
            prefix_data[prefixes] = (unsigned char *)f.data;
            prefix_size[prefixes++] = f.size;
        }
    if (n < 0) ok = 0;
    r = (struct steam_wire_reader){reply, size, 0, 0};
    while (ok && (n = steam_wire_next(&r, &f)) == 1) {
        struct steam_wire_reader q;
        struct steam_wire_field g;
        const unsigned char *fname = NULL;
        size_t flen = 0;
        unsigned char sha[20];
        int has_sha = 0, m;
        uint64_t when = 0, rawsize = 0, persist = 0, index = 0;
        char name[STEAM_CLOUD_NAME_MAX];
        struct entry *e;
        if (f.number != 2) continue;
        if (f.type != 2) { ok = 0; break; }
        q = (struct steam_wire_reader){f.data, f.size, 0, 0};
        while ((m = steam_wire_next(&q, &g)) == 1) {
            if (g.number == 1 && g.type == 2) { fname = g.data; flen = g.size; }
            else if (g.number == 2 && g.type == 2) has_sha = sha_from(g.data, g.size, sha);
            else if (g.number == 3 && g.type == 0) when = g.integer;
            else if (g.number == 4 && g.type == 0) rawsize = g.integer;
            else if (g.number == 5 && g.type == 0) persist = g.integer;
            else if (g.number == 7 && g.type == 0) index = g.integer;
        }
        if (m < 0) { ok = 0; break; }
        if (persist != 0) continue; /* deleted or forgotten in the cloud */
        if (!fname || !has_sha || index >= prefixes || prefix_size[index] + flen >= sizeof(name) ||
            memchr(fname, 0, flen) || memchr(prefix_data[index], 0, prefix_size[index])) {
            ++s->r->skipped;
            continue;
        }
        memcpy(name, prefix_data[index], prefix_size[index]);
        memcpy(name + prefix_size[index], fname, flen);
        name[prefix_size[index] + flen] = 0;
        /* a name with no %Root% is a file the game keeps through steam_api */
        if (!(e = add(s, name))) { ++s->r->skipped; continue; }
        if (rawsize > STEAM_CLOUD_FILE_MAX) { ok = 0; s->r->error = STEAM_CLOUD_E_TOO_BIG; break; }
        e->remote = 1;
        memcpy(e->rsha, sha, 20);
        e->rsize = rawsize;
        e->rtime = (int64_t)when;
    }
    if (n < 0) ok = 0;
    free(reply);
    return ok;
}

static void scan_dir(struct sync *s, const char *dir, const char *cloud_prefix, const char *pattern, int recursive, int depth)
{
    DIR *d;
    struct dirent *de;
    if (depth > 8 || !(d = opendir(dir))) return;
    while ((de = readdir(d))) {
        char path[640], name[STEAM_CLOUD_NAME_MAX];
        struct stat st;
        if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
        if (strstr(de->d_name, ".steamnx-part")) continue;
        if ((size_t)snprintf(path, sizeof(path), "%s/%s", dir, de->d_name) >= sizeof(path)) continue;
        if ((size_t)snprintf(name, sizeof(name), "%s%s", cloud_prefix, de->d_name) >= sizeof(name)) continue;
        if (lstat(path, &st)) continue;
        if (S_ISDIR(st.st_mode)) {
            if (recursive) {
                char sub[STEAM_CLOUD_NAME_MAX];
                if ((size_t)snprintf(sub, sizeof(sub), "%s/", name) < sizeof(sub)) scan_dir(s, path, sub, pattern, recursive, depth + 1);
            }
        } else if (S_ISREG(st.st_mode) && steam_cloud_glob(pattern, de->d_name)) {
            struct entry *e = add(s, name);
            if (!e) ++s->r->skipped;
        }
    }
    closedir(d);
}

static void scan_rules(struct sync *s)
{
    size_t i;
    for (i = 0; i < s->job->rule_count; ++i) {
        const struct steam_cloud_rule *rule = s->job->rules + i;
        char sub[300], base[512], dir[900], prefix[STEAM_CLOUD_NAME_MAX];
        const char *token;
        if (rule->bad || !rule->root[0] || !rule->pattern[0]) continue;
        if (rule->platforms && !rule->windows) continue;
        if (strchr(rule->pattern, '/') || strchr(rule->pattern, '\\')) continue;
        if (!expand(rule->path, s->job->steam_id, sub, sizeof(sub)) || !steam_cloud_relative_ok(sub, 1)) continue;
        if (!(token = root_folder(s->job, rule->root, strlen(rule->root), base, sizeof(base)))) continue;
        if ((size_t)snprintf(dir, sizeof(dir), "%s%s%s", base, sub[0] ? "/" : "", sub) >= sizeof(dir)) continue;
        if ((size_t)snprintf(prefix, sizeof(prefix), "%%%s%%%s%s", token, sub, sub[0] ? "/" : "") >= sizeof(prefix)) continue;
        scan_dir(s, dir, prefix, rule->pattern, rule->recursive, 0);
    }
}

/* The Switch copy of each file the cloud, the record or the rules name. */
static int read_local(struct sync *s)
{
    size_t i;
    for (i = 0; i < s->n; ++i) {
        struct entry *e = s->e + i;
        if (!regular(e->path, &e->lsize, &e->ltime)) continue;
        if (e->lsize > STEAM_CLOUD_FILE_MAX) { s->r->error = STEAM_CLOUD_E_TOO_BIG; return 0; }
        if (!file_sha(e->path, e->lsha, e->lsize)) { e->unreadable = 1; continue; } /* never written over */
        e->local = 1;
        if ((i & 15) == 15 && !going(s)) return 0;
    }
    return 1;
}

static void decide(struct sync *s)
{
    size_t i;
    for (i = 0; i < s->n; ++i) {
        struct entry *e = s->e + i;
        if (e->local && e->remote) {
            if (!memcmp(e->lsha, e->rsha, 20)) e->action = ACT_SAME;
            else if (e->base && !memcmp(e->bsha, e->rsha, 20)) e->action = ACT_UP;
            else if (e->base && !memcmp(e->bsha, e->lsha, 20)) e->action = ACT_DOWN;
            else e->action = ACT_CONFLICT;
        } else if (e->remote) e->action = ACT_DOWN;   /* new in the cloud, or gone here */
        else if (e->local) e->action = ACT_UP;        /* new here, or gone from the cloud */
        else e->action = ACT_NONE;
        if (e->unreadable) { e->action = ACT_SKIP; ++s->r->skipped; continue; }
        if (e->action == ACT_CONFLICT) {
            ++s->r->conflicts;
            if (e->ltime > s->r->switch_time) s->r->switch_time = e->ltime;
            if (e->rtime > s->r->cloud_time) s->r->cloud_time = e->rtime;
            if (s->job->choice == STEAM_CLOUD_KEEP_SWITCH) e->action = ACT_UP;
            else if (s->job->choice == STEAM_CLOUD_KEEP_CLOUD) e->action = ACT_DOWN;
        }
    }
}

struct download { unsigned char *data; size_t size; };

/* One cloud file, checked against the SHA-1 the cloud's list gave. */
static int fetch(struct sync *s, const struct entry *e, struct download *out)
{
    unsigned char body[STEAM_CLOUD_NAME_MAX + 64], *reply = NULL, *got = NULL;
    size_t size, got_size = 0, nh = 0;
    struct steam_wire_writer w = {body, sizeof(body), 0, 0};
    struct steam_wire_reader r;
    struct steam_wire_field f;
    struct steam_cloud_header *h = NULL;
    char host[256] = "", path[2048] = "";
    uint64_t file_size = 0, raw = 0;
    int encrypted = 0, n, status;
    unsigned char sha[20];
    out->data = NULL;
    out->size = 0;
    steam_wire_uint(&w, 1, s->job->app_id);
    steam_wire_bytes(&w, 2, e->name, strlen(e->name));
    steam_wire_uint(&w, 3, 1); /* the global realm */
    if (!call(s, STEAM_CLOUD_DOWNLOAD, &w, &reply, &size)) return 0;
    if (!(h = calloc(16, sizeof(*h)))) { free(reply); return 0; }
    r = (struct steam_wire_reader){reply, size, 0, 0};
    while ((n = steam_wire_next(&r, &f)) == 1) {
        if (f.number == 2 && f.type == 0) file_size = f.integer;
        else if (f.number == 3 && f.type == 0) raw = f.integer;
        else if (f.number == 7 && f.type == 2 && f.size < sizeof(host)) { memcpy(host, f.data, f.size); host[f.size] = 0; }
        else if (f.number == 8 && f.type == 2 && f.size < sizeof(path)) { memcpy(path, f.data, f.size); path[f.size] = 0; }
        else if (f.number == 11 && f.type == 0) encrypted = f.integer != 0;
        else if (f.number == 10 && f.type == 2) {
            struct steam_wire_reader q = {f.data, f.size, 0, 0};
            struct steam_wire_field g;
            if (nh == 16) { n = -1; break; }
            while (steam_wire_next(&q, &g) == 1) {
                if (g.number == 1 && g.type == 2 && g.size < sizeof(h[nh].name)) { memcpy(h[nh].name, g.data, g.size); h[nh].name[g.size] = 0; }
                if (g.number == 2 && g.type == 2 && g.size < sizeof(h[nh].value)) { memcpy(h[nh].value, g.data, g.size); h[nh].value[g.size] = 0; }
            }
            if (q.failed) { n = -1; break; }
            ++nh;
        }
    }
    free(reply);
    if (n < 0 || encrypted || !host[0] || !path[0] || raw != e->rsize || file_size > STEAM_CLOUD_FILE_MAX || raw > STEAM_CLOUD_FILE_MAX) {
        if (encrypted) steplog("cloud: a file is encrypted in the cloud, left alone");
        free(h);
        return encrypted ? -1 : 0;
    }
    status = s->io->http(s->io->context, 1, host, path, h, nh, NULL, 0, &got, &got_size, (size_t)file_size);
    free(h);
    if (status != 200 || got_size != file_size) {
        steplog("cloud: download answered %d", status);
        free(got);
        return 0;
    }
    if (file_size != raw) {
        unsigned char *plain;
        if (!steam_cloud_unzip(got, got_size, (size_t)raw, &plain)) { free(got); return 0; }
        free(got);
        got = plain;
        got_size = (size_t)raw;
    }
    steam_sha1(got, got_size, sha);
    if (memcmp(sha, e->rsha, 20)) { steplog("cloud: a downloaded file didn't match its SHA-1"); free(got); return 0; }
    out->data = got;
    out->size = got_size;
    return 1;
}

static void backup_name(const struct entry *e, char *out, size_t cap)
{
    /* "%WinAppDataLocal%Game/save.dat" -> "WinAppDataLocal/Game/save.dat" */
    const char *close = strchr(e->name + 1, '%');
    snprintf(out, cap, "%.*s/%s", (int)(close - e->name - 1), e->name + 1, close + 1);
}

static int is_stamp(const char *n)
{
    size_t i;
    if (strlen(n) < 15) return 0;
    for (i = 0; i < 15; ++i)
        if (i == 8 ? n[i] != '-' : (n[i] < '0' || n[i] > '9')) return 0;
    for (i = 15; n[i]; ++i)
        if (!(i == 15 ? n[i] == '-' : (n[i] >= '0' && n[i] <= '9'))) return 0;
    return 1;
}
/* Removes one old backup folder: files and folders only, at most 20 deep. */
static int remove_tree(const char *path, int depth)
{
    DIR *d;
    struct dirent *de;
    int ok = 1;
    if (depth > 20 || !(d = opendir(path))) return 0;
    while ((de = readdir(d))) {
        char sub[1100];
        struct stat st;
        if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
        if ((size_t)snprintf(sub, sizeof(sub), "%s/%s", path, de->d_name) >= sizeof(sub) || lstat(sub, &st)) { ok = 0; continue; }
        if (S_ISDIR(st.st_mode)) ok = remove_tree(sub, depth + 1) && ok;
        else if (remove(sub)) ok = 0;
    }
    closedir(d);
    return !rmdir(path) && ok;
}
static int stamp_order(const void *a, const void *b) { return strcmp((const char *)a, (const char *)b); }
static void prune(struct sync *s)
{
    char dir[400], (*names)[64] = NULL;
    size_t n = 0, cap = 0, i;
    DIR *d;
    struct dirent *de;
    snprintf(dir, sizeof(dir), "%s/steam/cloud-backups/%u", s->job->root, (unsigned)s->job->app_id);
    if (!(d = opendir(dir))) return;
    while ((de = readdir(d))) {
        if (!is_stamp(de->d_name) || strlen(de->d_name) >= 64) continue;
        if (n == cap) {
            void *more = realloc(names, (cap ? cap * 2 : 16) * sizeof(*names));
            if (!more) break;
            names = more;
            cap = cap ? cap * 2 : 16;
        }
        strcpy(names[n++], de->d_name);
    }
    closedir(d);
    if (names) qsort(names, n, sizeof(*names), stamp_order);
    for (i = 0; n > STEAM_CLOUD_BACKUPS_KEPT && i < n - STEAM_CLOUD_BACKUPS_KEPT; ++i) {
        char path[500];
        if ((size_t)snprintf(path, sizeof(path), "%s/%s", dir, names[i]) < sizeof(path)) remove_tree(path, 0);
    }
    free(names);
}

/* Keeps a copy of everything this sync will replace, on either side. Nothing
 * is changed if any copy can't be made. */
static int backup(struct sync *s)
{
    char stamp[32], dir[512];
    time_t now = time(NULL);
    struct tm tmv, *tm = localtime_r(&now, &tmv);
    size_t i;
    int k, need = 0;
    for (i = 0; i < s->n; ++i) {
        const struct entry *e = s->e + i;
        if ((e->action == ACT_DOWN && e->local) || (e->action == ACT_UP && e->remote)) need = 1;
    }
    if (!need) return 1;
    if (!tm || !strftime(stamp, sizeof(stamp), "%Y%m%d-%H%M%S", tm)) return 0;
    for (k = 1; k < 100; ++k) {
        struct stat st;
        if (k == 1) snprintf(dir, sizeof(dir), "%s/steam/cloud-backups/%u/%s", s->job->root, (unsigned)s->job->app_id, stamp);
        else snprintf(dir, sizeof(dir), "%s/steam/cloud-backups/%u/%s-%d", s->job->root, (unsigned)s->job->app_id, stamp, k);
        if (lstat(dir, &st)) break;
    }
    if (k == 100 || !mkdirs(dir)) return 0;
    snprintf(s->r->backup, sizeof(s->r->backup), "%s", dir);
    s->backup_made = 1;
    for (i = 0; i < s->n; ++i) {
        struct entry *e = s->e + i;
        char rel[STEAM_CLOUD_NAME_MAX], to[1000];
        backup_name(e, rel, sizeof(rel));
        if (e->action == ACT_DOWN && e->local) {
            if ((size_t)snprintf(to, sizeof(to), "%s/switch/%s", dir, rel) >= sizeof(to) || !copy_file(e->path, to)) return 0;
            step(s);
        }
        if (e->action == ACT_UP && e->remote) {
            struct download got;
            if ((size_t)snprintf(to, sizeof(to), "%s/cloud/%s", dir, rel) >= sizeof(to)) return 0;
            k = fetch(s, e, &got);
            if (k < 0) { e->action = ACT_SKIP; ++s->r->skipped; step(s); step(s); continue; } /* encrypted: no copy, so left alone */
            if (!k) return 0;
            k = write_all(to, got.data, got.size);
            free(got.data);
            if (!k) return 0;
            step(s);
        }
        if (!going(s)) return 0;
    }
    return 1;
}

static void downloads(struct sync *s)
{
    size_t i;
    for (i = 0; i < s->n && going(s); ++i) {
        struct entry *e = s->e + i;
        struct download got;
        int k;
        if (e->action != ACT_DOWN) continue;
        k = fetch(s, e, &got);
        if (k < 0) { ++s->r->skipped; step(s); continue; }
        if (!k || !write_all(e->path, got.data, got.size)) { ++s->r->failed; free(got.data); step(s); continue; }
        free(got.data);
        memcpy(e->bsha, e->rsha, 20);
        e->base = 1;
        ++s->r->downloaded;
        step(s);
    }
}

static void read_headers(struct steam_wire_reader *q, struct steam_cloud_header *h, size_t *nh, int *bad)
{
    struct steam_wire_field g;
    struct steam_wire_reader r = *q;
    if (*nh == 16) { *bad = 1; return; }
    memset(h + *nh, 0, sizeof(*h));
    while (steam_wire_next(&r, &g) == 1) {
        if (g.number == 1 && g.type == 2 && g.size < sizeof(h->name)) { memcpy(h[*nh].name, g.data, g.size); h[*nh].name[g.size] = 0; }
        if (g.number == 2 && g.type == 2 && g.size < sizeof(h->value)) { memcpy(h[*nh].value, g.data, g.size); h[*nh].value[g.size] = 0; }
    }
    if (r.failed) *bad = 1;
    else ++*nh;
}

/* One file up: begin, the blocks Steam asks for, commit. */
static int upload_one(struct sync *s, struct entry *e, uint64_t batch)
{
    unsigned char body[STEAM_CLOUD_NAME_MAX + 128], *reply = NULL, *chunk = NULL;
    size_t size;
    struct steam_wire_writer w = {body, sizeof(body), 0, 0};
    struct steam_wire_reader r;
    struct steam_wire_field f;
    struct steam_cloud_header *h = NULL;
    uint64_t now_size;
    int64_t now_time;
    unsigned char now_sha[20];
    int ok = 1, n, blocks = 0;
    FILE *in = NULL;
    /* the file must still be what was compared */
    if (!regular(e->path, &now_size, &now_time) || now_size != e->lsize || !file_sha(e->path, now_sha, now_size) ||
        memcmp(now_sha, e->lsha, 20)) return 0;
    steam_wire_uint(&w, 1, s->job->app_id);
    steam_wire_uint(&w, 2, e->lsize);
    steam_wire_uint(&w, 3, e->lsize);
    steam_wire_bytes(&w, 4, e->lsha, 20);
    steam_wire_uint(&w, 5, (uint64_t)(e->ltime > 0 ? e->ltime : 0));
    steam_wire_bytes(&w, 6, e->name, strlen(e->name));
    steam_wire_uint(&w, 7, 0xFFFFFFFFu);
    steam_wire_uint(&w, 10, 0); /* SteamNX can't encrypt */
    steam_wire_uint(&w, 13, batch);
    if (!call(s, STEAM_CLOUD_BEGIN_UPLOAD, &w, &reply, &size)) ok = 0;
    if (ok && !(h = calloc(16, sizeof(*h)))) ok = 0;
    if (ok) {
        r = (struct steam_wire_reader){reply, size, 0, 0};
        while (ok && (n = steam_wire_next(&r, &f)) == 1) {
            struct steam_wire_reader q;
            struct steam_wire_field g;
            char host[256] = "", path[2048] = "";
            const unsigned char *explicit_body = NULL;
            size_t explicit_size = 0, nh = 0;
            uint64_t offset = 0, length = 0, method = 4;
            int bad = 0, status;
            if (f.number == 1 && f.type == 0 && f.integer) { ok = 0; break; } /* wants encryption */
            if (f.number != 2) continue;
            if (f.type != 2) { ok = 0; break; }
            q = (struct steam_wire_reader){f.data, f.size, 0, 0};
            while (steam_wire_next(&q, &g) == 1) {
                if (g.number == 1 && g.type == 2 && g.size < sizeof(host)) { memcpy(host, g.data, g.size); host[g.size] = 0; }
                else if (g.number == 2 && g.type == 2 && g.size < sizeof(path)) { memcpy(path, g.data, g.size); path[g.size] = 0; }
                else if (g.number == 4 && g.type == 0) method = g.integer;
                else if (g.number == 5 && g.type == 2) { struct steam_wire_reader hq = {g.data, g.size, 0, 0}; read_headers(&hq, h, &nh, &bad); }
                else if (g.number == 6 && g.type == 0) offset = g.integer;
                else if (g.number == 7 && g.type == 0) length = g.integer;
                else if (g.number == 8 && g.type == 2) { explicit_body = g.data; explicit_size = g.size; }
            }
            if (q.failed || bad || !host[0] || !path[0] || (method != 3 && method != 4) ||
                offset > e->lsize || length > e->lsize - offset) { ok = 0; break; }
            if (length) {
                free(chunk);
                if (!(chunk = malloc((size_t)length)) || (!in && !(in = fopen(e->path, "rb"))) ||
                    fseek(in, (long)offset, SEEK_SET) || fread(chunk, 1, (size_t)length, in) != (size_t)length) { ok = 0; break; }
                status = s->io->http(s->io->context, (int)method, host, path, h, nh, chunk, (size_t)length, NULL, NULL, 0);
            } else status = s->io->http(s->io->context, (int)method, host, path, h, nh, explicit_body, explicit_size, NULL, NULL, 0);
            if (status < 200 || status > 299) { steplog("cloud: upload block answered %d", status); ok = 0; break; }
            ++blocks;
            if (!going(s)) { ok = 0; break; }
        }
        if (n < 0) ok = 0;
        free(h);
    }
    free(chunk);
    if (in) fclose(in);
    free(reply);
    reply = NULL;
    if (!blocks && e->lsize) ok = 0;
    /* commit, also to tell Steam a failed transfer is over */
    w = (struct steam_wire_writer){body, sizeof(body), 0, 0};
    steam_wire_uint(&w, 1, ok ? 1 : 0);
    steam_wire_uint(&w, 2, s->job->app_id);
    steam_wire_bytes(&w, 3, e->lsha, 20);
    steam_wire_bytes(&w, 4, e->name, strlen(e->name));
    {
        int committed = 0;
        if (call(s, STEAM_CLOUD_COMMIT_UPLOAD, &w, &reply, &size)) {
            r = (struct steam_wire_reader){reply, size, 0, 0};
            while (steam_wire_next(&r, &f) == 1)
                if (f.number == 1 && f.type == 0) committed = f.integer != 0;
        }
        free(reply);
        return ok && committed;
    }
}

static void uploads(struct sync *s)
{
    size_t i = 0;
    while (i < s->n && going(s)) {
        unsigned char body[BODY_MAX + 512], *reply = NULL;
        size_t size, first, j, count = 0;
        struct steam_wire_writer w = {body, BODY_MAX, 0, 0};
        struct steam_wire_reader r;
        struct steam_wire_field f;
        uint64_t batch = 0;
        int all = 1;
        const char *machine = s->job->machine && s->job->machine[0] ? s->job->machine : "SteamNX";
        while (i < s->n && s->e[i].action != ACT_UP) ++i;
        if (i == s->n) break;
        /* as many names as fit in one request */
        steam_wire_uint(&w, 1, s->job->app_id);
        steam_wire_bytes(&w, 2, machine, strlen(machine));
        first = i;
        for (; i < s->n; ++i) {
            size_t before = w.size;
            if (s->e[i].action != ACT_UP) continue;
            steam_wire_bytes(&w, 3, s->e[i].name, strlen(s->e[i].name));
            if (w.failed) { w.failed = 0; w.size = before; break; }
            ++count;
        }
        if (!count) { ++i; continue; }
        if (!call(s, STEAM_CLOUD_BEGIN_BATCH, &w, &reply, &size)) {
            for (j = first; j < i; ++j) if (s->e[j].action == ACT_UP) { ++s->r->failed; step(s); }
            continue;
        }
        r = (struct steam_wire_reader){reply, size, 0, 0};
        while (steam_wire_next(&r, &f) == 1)
            if (f.number == 1 && f.type == 0) batch = f.integer;
        free(reply);
        for (j = first; j < i; ++j) {
            struct entry *e = s->e + j;
            if (e->action != ACT_UP) continue;
            if (going(s) && upload_one(s, e, batch)) {
                memcpy(e->bsha, e->lsha, 20);
                e->base = 1;
                ++s->r->uploaded;
            } else { ++s->r->failed; all = 0; }
            step(s);
        }
        w = (struct steam_wire_writer){body, sizeof(body), 0, 0};
        steam_wire_uint(&w, 1, s->job->app_id);
        steam_wire_uint(&w, 2, batch);
        steam_wire_uint(&w, 3, all ? 1 : 2);
        if (call(s, STEAM_CLOUD_COMPLETE_BATCH, &w, &reply, &size)) free(reply);
    }
}

int steam_cloud_sync(const struct steam_cloud_io *io, const struct steam_cloud_job *job, struct steam_cloud_result *r)
{
    struct sync s = {io, job, r, NULL, 0, 0, 0, 0, 0, 0};
    size_t i;
    int changes = 0;
    memset(r, 0, sizeof(*r));
    if (!io || !io->call || !io->http || !job || !job->root || !job->app_id || !job->steam_id) return r->error = STEAM_CLOUD_E_LIST;
    if (!(s.e = calloc(STEAM_CLOUD_FILES_MAX, sizeof(*s.e)))) return r->error = STEAM_CLOUD_E_MEMORY;
    load_state(&s);
    if (!read_changelist(&s)) {
        size_t k, usable = 0;
        for (k = 0; k < job->rule_count; ++k) usable += !job->rules[k].bad && job->rules[k].root[0] && (!job->rules[k].platforms || job->rules[k].windows);
        /* a game without Steam Cloud: Steam says no, and there are no save rules */
        if (s.refused && !usable && !r->error) { steplog("cloud: app %u has no cloud saves (%d)", (unsigned)job->app_id, s.refused); goto out; }
        if (!r->error) r->error = going(&s) ? STEAM_CLOUD_E_LIST : STEAM_CLOUD_E_STOPPED;
        goto out;
    }
    scan_rules(&s);
    if (!read_local(&s)) { if (!r->error) r->error = STEAM_CLOUD_E_STOPPED; goto out; }
    decide(&s);
    for (i = 0; i < s.n; ++i) {
        struct entry *e = s.e + i;
        if (e->action == ACT_SAME) {
            ++r->same;
            if (!e->base || memcmp(e->bsha, e->lsha, 20)) { memcpy(e->bsha, e->lsha, 20); e->base = 1; changes = 1; }
        }
        if (e->action == ACT_NONE && e->base) { e->base = 0; changes = 1; } /* gone from both sides */
        if (e->action == ACT_DOWN || e->action == ACT_UP) {
            uint64_t add = e->action == ACT_DOWN ? e->rsize : e->lsize;
            if (s.bytes > STEAM_CLOUD_TOTAL_MAX - add) { r->error = STEAM_CLOUD_E_TOO_BIG; goto out; }
            s.bytes += add;
            s.total += 1 + ((e->action == ACT_DOWN && e->local) || (e->action == ACT_UP && e->remote));
        }
    }
    steplog("cloud: app %u, %u files, %u same, %u conflicts", (unsigned)job->app_id, (unsigned)s.n, r->same, r->conflicts);
    if (r->conflicts && job->choice == STEAM_CLOUD_ASK) {
        r->error = STEAM_CLOUD_E_CONFLICT;
        if (changes) save_state(&s);
        goto out;
    }
    if (!backup(&s)) {
        steplog("cloud: couldn't keep a copy first, nothing changed");
        r->error = going(&s) ? STEAM_CLOUD_E_BACKUP : STEAM_CLOUD_E_STOPPED;
        goto out;
    }
    downloads(&s);
    uploads(&s);
    if (!save_state(&s)) r->error = STEAM_CLOUD_E_STATE;
    else if (!going(&s) && (r->failed || s.done < s.total)) r->error = STEAM_CLOUD_E_STOPPED;
    else if (r->failed) {
        size_t down_failed = 0;
        for (i = 0; i < s.n; ++i) if (s.e[i].action == ACT_DOWN && (!s.e[i].base || memcmp(s.e[i].bsha, s.e[i].rsha, 20))) ++down_failed;
        r->error = down_failed ? STEAM_CLOUD_E_DOWNLOAD : STEAM_CLOUD_E_UPLOAD;
    }
    steplog("cloud: app %u done, down %u up %u failed %u skipped %u error %u", (unsigned)job->app_id, r->downloaded, r->uploaded,
            r->failed, r->skipped, r->error);
out:
    if (s.backup_made) prune(&s);
    free(s.e);
    return r->error;
}

/* ---------- played markers ---------- */

void steam_cloud_mark_played(const char *root, uint32_t app)
{
    char path[400];
    FILE *f;
    if (!root || !app || (size_t)snprintf(path, sizeof(path), "%s/steam/cloud/%u.played", root, (unsigned)app) >= sizeof(path)) return;
    if (!parents(path)) return;
    if ((f = fopen(path, "w"))) fclose(f);
}
void steam_cloud_clear_played(const char *root, uint32_t app)
{
    char path[400];
    if ((size_t)snprintf(path, sizeof(path), "%s/steam/cloud/%u.played", root, (unsigned)app) < sizeof(path)) remove(path);
}
size_t steam_cloud_played(const char *root, uint32_t *apps, size_t max)
{
    char dir[400];
    DIR *d;
    struct dirent *de;
    size_t n = 0;
    snprintf(dir, sizeof(dir), "%s/steam/cloud", root);
    if (!(d = opendir(dir))) return 0;
    while (n < max && (de = readdir(d))) {
        const char *p = de->d_name;
        unsigned long v = 0;
        size_t digits = 0;
        while (*p >= '0' && *p <= '9' && digits < 10) { v = v * 10 + (unsigned long)(*p++ - '0'); ++digits; }
        if (!digits || strcmp(p, ".played") || !v || v > 0x7fffffffUL) continue;
        apps[n++] = (uint32_t)v;
    }
    closedir(d);
    return n;
}
