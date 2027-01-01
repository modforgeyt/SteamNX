/* SteamNX - log sharing on the local network. See logshare.h.
 *
 * Copyright (C) 2026 Modforge (SteamNX). LGPL-2.1-or-later, see LICENSE-LGPL-2.1. */
#define _GNU_SOURCE /* memmem */
#include "logshare.h"
#include "autorun_env.h"
#include "pe_scan.h"
#include <time.h>
#include <SDL2/SDL.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/time.h>
#include <unistd.h>
#ifdef __SWITCH__
#include <switch.h>
#endif
#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif

#define FILE_MAX (1024u * 1024u)
#define REQUEST_MAX 2048
#define PORT_FIRST 8080
#define PORT_LAST 8089
#define BAD_MAX 64 /* wrong addresses before sharing stops by itself */

enum { F_ALL = 1, F_SETUP, F_LOG, F_PREVIOUS, F_GAME, F_PROGRAM, F_AUTORUN, F_CRASH, F_COUNT };
static const char *const names[F_COUNT] = {"", "steamnx-logs.txt", "setup.txt", "log.txt", "log-previous.txt", "game-log.txt",
                                           "other-program-logs.txt", "autorun-log.txt", "crash-report.txt"};

static struct {
    SDL_Thread *thread;
    SDL_mutex *mu;
    SDL_atomic_t stop;
    int listener;
    char secret[24];
    char *file[F_COUNT];
    size_t size[F_COUNT];
    struct logshare_view view;
} S = {.listener = -1};

/* ---------- what is handed out ---------- */

static int hex2(const char *p) { return ((p[0] >= '0' && p[0] <= '9') || (p[0] >= 'a' && p[0] <= 'f') || (p[0] >= 'A' && p[0] <= 'F')) &&
                                       ((p[1] >= '0' && p[1] <= '9') || (p[1] >= 'a' && p[1] <= 'f') || (p[1] >= 'A' && p[1] <= 'F')); }
static int tokenish(char c) { return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '+' || c == '/' || c == '=' || c == '.'; }

/* One line: a memory dump row (8 or more two-digit hex bytes) is dropped;
 * a token-like run (a JWT, or 32+ characters mixing upper and lower case
 * letters and digits) is replaced. Addresses and build ids (hex only) stay. */
static size_t clean_line(char *s, size_t n, int *in_dump)
{
    size_t i, bytes = 0, w = 0;
    for (i = 0; i + 1 < n; ++i)
        if (hex2(s + i) && (i == 0 || s[i - 1] == ' ' || s[i - 1] == '\t' || s[i - 1] == ':') && (i + 2 == n || s[i + 2] == ' ' || s[i + 2] == '\r')) ++bytes, ++i;
    if (bytes >= 8) {
        static const char gone[] = "[memory dump left out]"; /* 22 bytes: a dump row is at least 23 */
        if (*in_dump) return (size_t)-1; /* one note for the whole dump */
        *in_dump = 1;
        if (n < sizeof(gone) - 1) return (size_t)-1;
        memcpy(s, gone, sizeof(gone) - 1);
        return sizeof(gone) - 1;
    }
    *in_dump = 0;
    for (i = 0; i < n;) {
        size_t j = i;
        int upper = 0, lower = 0, digit = 0, jwt;
        if (!tokenish(s[i])) { s[w++] = s[i++]; continue; }
        while (j < n && tokenish(s[j])) {
            upper |= s[j] >= 'A' && s[j] <= 'Z';
            lower |= s[j] >= 'a' && s[j] <= 'z';
            digit |= s[j] >= '0' && s[j] <= '9';
            ++j;
        }
        jwt = j - i >= 20 && memmem(s + i, j - i, "eyJ", 3) != NULL;
        if (jwt || (j - i >= 32 && upper && lower && digit)) {
            static const char gone[] = "[left out]";
            memcpy(s + w, gone, sizeof(gone) - 1); /* never longer than the run */
            w += sizeof(gone) - 1;
        } else {
            memmove(s + w, s + i, j - i);
            w += j - i;
        }
        i = j;
    }
    return w;
}
size_t logshare_clean(char *text, size_t n)
{
    size_t r = 0, w = 0;
    int dump = 0;
    while (r < n) {
        size_t e = r, len;
        while (e < n && text[e] != '\n') ++e;
        len = clean_line(text + r, e - r, &dump);
        if (len != (size_t)-1) {
            memmove(text + w, text + r, len);
            w += len;
            if (e < n) text[w++] = '\n';
        }
        r = e < n ? e + 1 : e;
    }
    return w;
}

/* The first cap bytes, or with tail the last ones, starting at a whole line. */
static char *load_cap(const char *path, size_t *size, int tail, size_t cap)
{
    FILE *f = fopen(path, "rb");
    char *buf;
    size_t n, skip = 0;
    long end;
    *size = 0;
    if (!f) return NULL;
    if (tail && !fseek(f, 0, SEEK_END) && (end = ftell(f)) > (long)cap) {
        if (fseek(f, end - (long)cap, SEEK_SET)) { fclose(f); return NULL; }
        skip = 1;
    } else rewind(f);
    if (!(buf = malloc(cap + 1))) { fclose(f); return NULL; }
    n = fread(buf, 1, cap, f);
    fclose(f);
    if (skip) { /* drop the cut first line */
        size_t k = 0;
        while (k < n && buf[k] != '\n') ++k;
        if (k < n) ++k;
        memmove(buf, buf + k, n - k);
        n -= k;
    }
    for (size_t i = 0; i < n; ++i)
        if (!buf[i]) buf[i] = ' '; /* text only */
    n = logshare_clean(buf, n);
    buf[n] = 0;
    *size = n;
    return buf;
}
static char *load_part(const char *path, size_t *size, int tail) { return load_cap(path, size, tail, FILE_MAX); }
static char *load(const char *path, size_t *size) { return load_part(path, size, 0); }

/* A part made of a few lines that say what it is, then the text (which may be NULL). */
static char *with_head(const char *head, char *body, size_t body_n, size_t *size)
{
    size_t h = strlen(head);
    char *out = malloc(h + body_n + 1);
    if (!out) { free(body); *size = 0; return NULL; }
    memcpy(out, head, h);
    if (body) memcpy(out + h, body, body_n);
    out[h + body_n] = 0;
    free(body);
    *size = h + body_n;
    return out;
}

struct found { char path[600]; time_t mtime; };
static int newer(const void *a, const void *b)
{
    const struct found *x = a, *y = b;
    return x->mtime < y->mtime ? 1 : x->mtime > y->mtime ? -1 : strcmp(y->path, x->path);
}
/* The .log files in a folder, newest first; skip (if not NULL) is left out. */
static int list_logs(const char *dir, const char *skip, struct found *out, int cap)
{
    DIR *d = opendir(dir);
    struct dirent *de;
    int n = 0, seen = 0;
    if (!d) return 0;
    while ((de = readdir(d)) && seen++ < 4000) {
        struct stat st;
        size_t len = strlen(de->d_name);
        struct found f;
        if (len < 5 || strcasecmp(de->d_name + len - 4, ".log") || (skip && !strcasecmp(de->d_name, skip))) continue;
        if ((size_t)snprintf(f.path, sizeof(f.path), "%s/%s", dir, de->d_name) >= sizeof(f.path) || stat(f.path, &st) || !S_ISREG(st.st_mode)) continue;
        f.mtime = st.st_mtime;
        if (n < cap) out[n++] = f;
        else { /* keep the newest cap of them */
            int k, old = 0;
            for (k = 1; k < n; ++k) if (newer(&out[k], &out[old]) > 0) old = k;
            if (newer(&f, &out[old]) < 0) out[old] = f;
        }
    }
    closedir(d);
    qsort(out, (size_t)n, sizeof(*out), newer);
    return n;
}

/* Which program an Atmosphère crash report is about: the name of its first
 * module (SteamNX, tinfoil, ...). "" when the report doesn't say. */
int logshare_crash_module(const char *report, size_t n, char *out, size_t cap)
{
    const char *m = memmem(report, n, "Module Info:", 12), *name, *end;
    size_t k;
    if (cap) out[0] = 0;
    if (!m || !cap || !(name = memmem(m, n - (size_t)(m - report), "Name:", 5))) return 0;
    name += 5;
    end = report + n;
    while (name < end && (*name == ' ' || *name == '\t')) ++name;
    for (k = 0; name + k < end && name[k] != '\n' && name[k] != '\r' && k + 1 < cap && k < 63; ++k) {
        char c = name[k];
        out[k] = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == ' ' ? c : '?';
    }
    while (k && out[k - 1] == ' ') --k;
    out[k] = 0;
    return k > 0;
}
/* 1 SteamNX, 2 Autorun (the program that runs the games), 0 another app. */
int logshare_crash_owner(const char *module)
{
    if (strcasestr(module, "steamnx")) return 1;
    if (strcasestr(module, "wine-nx") || strcasestr(module, "autorun")) return 2;
    return 0;
}

/* SteamNX's own builds, by the build id a crash report names as Module Id,
 * so an old report can't pass for a new crash. This build reads its own. */
static const struct { const char *id, *version; } builds_known[] = {
    {"d868b07bd0b157eb72fe40440495ebc236eb970c", "1.0.0 beta"}, {"92f9dcd05016eec55d8980e7f9985bb41f8c791b", "1.0.0 beta 2"},
    {"b5a467b0a7f122052a75c4e6cfa18b0da43ecb02", "1.0.0"}, {"8e74906daf762f5ed25efe28403d96268878b590", "1.1.0"},
    {"7ae54080b5be2ee66d831c20fcdadb7b5a25ee7d", "1.2.0"}, {"d5246ea32cac95b698f2447c41df02debe54f0e0", "1.2.1"},
    {"d38dcfda3aaf170fb3f2629d5c4b4adb41862bfe", "1.2.2"}, {"e737a876cfb2911ad28e91b31ccae61307d1af56", "1.2.3"},
    {"4737cfef66bcedf3b55d890c9dce4944839c90d3", "1.2.4"}, {"c24e077b1e8cd7eb8c4e00b70b431b2d0bcedce1", "1.2.5"},
    {"61770fb8a45805527457e2716798ff1729121815", "1.2.6"},
    {"c40e1fa4adbbb76d5d17efc11720384c31b94f3d", "1.2.7"},
    {"4f87a51ca566b819204550c725247aa623844b3a", "1.3.0"},
};
static char self_id[41];
static int self_bits;
void logshare_self_bits(int bits) { self_bits = bits; }
void logshare_self(const char *nro)
{
    unsigned char h[0x60];
    FILE *f = fopen(nro, "rb");
    size_t i;
    self_id[0] = 0;
    if (!f) return;
    if (fread(h, 1, sizeof(h), f) == sizeof(h) && !memcmp(h + 0x10, "NRO0", 4))
        for (i = 0; i < 20; ++i) snprintf(self_id + i * 2, 3, "%02x", h[0x40 + i]);
    fclose(f);
}
/* When a crash report was written (Atmosphère names it after the time, in
 * seconds) and, for SteamNX, which build it is from. */
void logshare_crash_detail(const char *file, const char *report, size_t n, char *out, size_t cap)
{
    char when[48] = "unknown time", id[41] = "";
    const char *m = memmem(report, n, "Module Id:", 10);
    unsigned long long t = 0;
    size_t i, k = 0;
    for (i = 0; file[i] >= '0' && file[i] <= '9' && i < 20; ++i) t = t * 10 + (unsigned)(file[i] - '0');
    if (i >= 9 && t > 1500000000ull && t < 4000000000ull) {
        time_t tt = (time_t)t;
        struct tm tm;
        if (gmtime_r(&tt, &tm)) strftime(when, sizeof(when), "%Y-%m-%d %H:%M UTC", &tm);
    }
    if (m) {
        m += 10;
        while (m < report + n && (*m == ' ' || *m == '\t')) ++m;
        for (; m < report + n && k < 40; ++m) {
            char c = *m >= 'A' && *m <= 'F' ? (char)(*m + 32) : *m;
            if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) break;
            id[k++] = c;
        }
        id[k] = 0;
    }
    if (k == 40 && self_id[0] && !strcmp(id, self_id)) { snprintf(out, cap, "Written %s, by this SteamNX (%s)", when, STEAMNX_VERSION); return; }
    for (i = 0; k == 40 && i < sizeof(builds_known) / sizeof(builds_known[0]); ++i)
        if (!strcmp(id, builds_known[i].id)) { snprintf(out, cap, "Written %s, by SteamNX %s, an older version than this one (%s)", when, builds_known[i].version, STEAMNX_VERSION); return; }
    snprintf(out, cap, "Written %s", when);
}

/* The last game SteamNX handed to Autorun (logshare.h). */
static char played_engine_log[600];
static int read_played(const char *folder, char *exe, size_t cap, long long *mtime, long long *size)
{
    char p[600], line[600];
    FILE *f;
    int got = 0;
    exe[0] = 0;
    played_engine_log[0] = 0;
    *mtime = *size = -1;
    if ((size_t)snprintf(p, sizeof(p), "%s/last-played.txt", folder) >= sizeof(p) || !(f = fopen(p, "r"))) return 0;
    while (fgets(line, sizeof(line), f)) {
        line[strcspn(line, "\r\n")] = 0;
        if (!strncmp(line, "exe=", 4) && strlen(line + 4) < cap) { strcpy(exe, line + 4); got = 1; }
        else if (!strncmp(line, "log-mtime=", 10)) *mtime = strtoll(line + 10, NULL, 10);
        else if (!strncmp(line, "log-size=", 9)) *size = strtoll(line + 9, NULL, 10);
        else if (!strncmp(line, "engine-log=", 11) && strlen(line + 11) < sizeof(played_engine_log)) strcpy(played_engine_log, line + 11);
    }
    fclose(f);
    return got && exe[0];
}

/* Autorun's open_game_log names: quake3.log, or with _verbose and _profiler. */
static int game_log(const char *dir, const char *exe, char *out, size_t cap, char *base, size_t bcap)
{
    static const char *const tails[] = {"", "_verbose", "_profiler", "_verbose_profiler"};
    time_t best = 0;
    size_t i;
    int found = 0;
    if (!autorun_log_name(exe, base, bcap)) return 0;
    for (i = 0; i < sizeof(tails) / sizeof(tails[0]); ++i) {
        char p[600];
        struct stat st;
        if ((size_t)snprintf(p, sizeof(p), "%s/%s%s.log", dir, base, tails[i]) >= sizeof(p) || stat(p, &st) || !S_ISREG(st.st_mode)) continue;
        if ((!found || st.st_mtime > best) && strlen(p) < cap) { strcpy(out, p); best = st.st_mtime; found = 1; }
    }
    return found;
}

/* A growing text buffer for setup.txt. */
struct text { char *p; size_t n, cap; };
static void addf(struct text *t, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void addf(struct text *t, const char *fmt, ...)
{
    va_list ap;
    int w;
    if (!t->p) return;
    va_start(ap, fmt);
    w = vsnprintf(t->p + t->n, t->cap - t->n, fmt, ap);
    va_end(ap);
    if (w > 0) t->n += (size_t)w < t->cap - t->n ? (size_t)w : t->cap - t->n - 1;
}
/* A small text file, cut at cap and cleaned like the logs. */
static void add_file(struct text *t, const char *label, const char *path, size_t cap)
{
    size_t n;
    char *b = load_cap(path, &n, 0, cap);
    if (!b) { addf(t, "%s (%s): none\n", label, strrchr(path, '/') ? strrchr(path, '/') + 1 : path); return; }
    addf(t, "%s (%s):\n%.*s%s\n", label, strrchr(path, '/') ? strrchr(path, '/') + 1 : path, (int)n, b, n && b[n - 1] != '\n' ? "\n" : "");
    free(b);
}
/* Names and sizes in a folder, two levels down. */
static void add_listing(struct text *t, const char *dir, int depth, int *left)
{
    DIR *d = opendir(dir);
    struct dirent *e;
    if (!d) { if (!depth) addf(t, "  (can't open the folder)\n"); return; }
    while (*left > 0 && (e = readdir(d))) {
        char p[700];
        struct stat st;
        if (e->d_name[0] == '.' || (size_t)snprintf(p, sizeof(p), "%s/%s", dir, e->d_name) >= sizeof(p) || stat(p, &st)) continue;
        --*left;
        addf(t, "  %*s%s%s %lld\n", depth * 2, "", e->d_name, S_ISDIR(st.st_mode) ? "/" : "", S_ISDIR(st.st_mode) ? 0LL : (long long)st.st_size);
        if (S_ISDIR(st.st_mode) && depth < 1) add_listing(t, p, depth + 1, left);
    }
    if (*left <= 0) addf(t, "  (more not listed)\n");
    closedir(d);
}
static void side(char *out, size_t cap, const char *exe, const char *suffix)
{
    size_t n = strlen(exe);
    if (n > 4 && !strcasecmp(exe + n - 4, ".exe") && n - 4 + strlen(suffix) < cap) {
        memcpy(out, exe, n - 4);
        strcpy(out + n - 4, suffix);
    } else out[0] = 0;
}

/* What the card holds for the last start: which Autorun, its Windows files,
 * the game's folder and the files SteamNX and Autorun keep beside it. */
static char *setup_part(const char *folder, const char *root, const char *exe, int played, size_t *size)
{
    struct text t = {malloc(96 * 1024), 0, 96 * 1024};
    char p[700], name[64], why[300];
    struct statvfs vf;
    int kind, left = 300;
    if (!t.p) { *size = 0; return NULL; }
    t.p[0] = 0;
    addf(&t, "SteamNX %s\n", STEAMNX_VERSION);
    {
        char cache[700];
        snprintf(cache, sizeof(cache), "%s/autorun-build.txt", folder);
        snprintf(p, sizeof(p), "%s/wine-nx-runtime.nro", root);
        kind = autorun_build(p, cache, name, sizeof(name));
    }
    addf(&t, "Autorun build: %s (%s)\n", name[0] ? name : "not found",
         kind == AUTORUN_BOX64 ? "Box64" : kind == AUTORUN_FEX ? "FEX" : kind == AUTORUN_NONE ? "no runtime NRO" : "unknown kind");
    addf(&t, "Windows files for 32-bit games: %s\n", autorun_ready(root, 32, AUTORUN_BOX64, 1, why, sizeof(why)) ? "all there" : why);
    addf(&t, "Windows files for 64-bit games: %s\n", autorun_ready(root, 64, AUTORUN_BOX64, 1, why, sizeof(why)) ? "all there" : why);
    addf(&t, "Components setup still to run: %s\n", autorun_components_pending(root) ? "yes" : "no");
    if (!statvfs("sdmc:/", &vf)) addf(&t, "Free on the SD card: %llu MB\n", (unsigned long long)vf.f_bavail * vf.f_frsize >> 20);
    snprintf(p, sizeof(p), "%s/run-next.txt", root);
    add_file(&t, "Autorun's queue", p, 4096);
    snprintf(p, sizeof(p), "%s/target.txt", root);
    add_file(&t, "Autorun's last choice", p, 4096);
    snprintf(p, sizeof(p), "%s/config/settings.json", root);
    add_file(&t, "Autorun's settings", p, 16384);
    snprintf(p, sizeof(p), "%s/last-played.txt", folder);
    add_file(&t, "Last hand-over from SteamNX", p, 4096);
    if (played) {
        char dir[600];
        const char *slash = strrchr(exe, '/');
        static const char *const suffix[] = {".wine-nx.txt", ".box64.txt", ".args.txt", ".keys.txt"};
        size_t k;
        for (k = 0; k < sizeof(suffix) / sizeof(suffix[0]); ++k) {
            side(p, sizeof(p), exe, suffix[k]);
            if (p[0]) add_file(&t, "Beside the game", p, 8192);
        }
        {
            struct pe_info pi;
            if (pe_info_read(exe, &pi))
                addf(&t, "The game's program: %d-bit, linked for 0x%llx, image 0x%x, relocations %s%s%s, %s; entry 0x%x in %s%s%s\n",
                     pi.machine, pi.image_base, pi.image_size, pi.relocs ? "listed" : "none", pi.relocs_stripped ? " (stripped)" : "",
                     pi.dynamic_base ? ", may be moved" : "", pi.needs_low ? "needs the low 4 GB at that address" : "can be moved",
                     pi.entry_rva, pi.entry_section[0] ? pi.entry_section : "no section", pi.entry_last ? " (the last section)" : "",
                     pi.steam_wrapped ? ", wrapped by Steam's copy protection" : "");
            else addf(&t, "The game's program: couldn't be read as a Windows program\n");
            if (self_bits) addf(&t, "SteamNX's address space (Autorun gets the same): %d-bit\n", self_bits);
            else addf(&t, "SteamNX's address space: unknown\n");
        }
        if (slash && (size_t)(slash - exe) < sizeof(dir)) {
            memcpy(dir, exe, (size_t)(slash - exe));
            dir[slash - exe] = 0;
            snprintf(p, sizeof(p), "%s/dxvk.conf", dir);
            add_file(&t, "Beside the game", p, 8192);
            addf(&t, "The game's folder, %s:\n", dir);
            add_listing(&t, dir, 0, &left);
        }
    }
    *size = t.n;
    return t.p;
}

static int snapshot(const char *folder, const char *crash_dir, const char *autorun_dir)
{
    char p[600], head[1024], exe[512], base[128] = "", glog[600] = "", root[600] = "";
    struct found logs[24];
    long long was_mtime, was_size;
    time_t played_at = 0;
    size_t i, total = 0;
    int n, k, played;
    char *body;
    size_t body_n;
    struct stat pst;
    static const char *const title[F_COUNT] = {"", "", "What is on the card (setup.txt)", "SteamNX log, this run (log.txt)",
                                               "SteamNX log, the run before (log-previous.txt)",
                                               "The last game's own log, from Autorun (game-log.txt)",
                                               "Autorun's other program logs (other-program-logs.txt)",
                                               "Autorun's own log, its last run (autorun-log.txt)", "Crash reports (crash-report.txt)"};
    S.view.crash_from = 0;
    snprintf(p, sizeof(p), "%s/log.txt", folder);
    S.file[F_LOG] = load(p, &S.size[F_LOG]);
    snprintf(p, sizeof(p), "%s/log-previous.txt", folder);
    S.file[F_PREVIOUS] = load(p, &S.size[F_PREVIOUS]);
    if (autorun_dir) {
        const char *slash = strrchr(autorun_dir, '/');
        if (slash && (size_t)(slash - autorun_dir) < sizeof(root)) { memcpy(root, autorun_dir, (size_t)(slash - autorun_dir)); root[slash - autorun_dir] = 0; }
    }

    /* The game's own log: Autorun opens it as the game is about to start, so
     * none, or the same one as before Play, means the game never started. */
    played = read_played(folder, exe, sizeof(exe), &was_mtime, &was_size);
    snprintf(p, sizeof(p), "%s/last-played.txt", folder);
    if (played && !stat(p, &pst)) played_at = pst.st_mtime;
    if (root[0]) S.file[F_SETUP] = setup_part(folder, root, exe, played, &S.size[F_SETUP]);
    if (!played)
        S.file[F_GAME] = with_head("No game has been started from SteamNX yet.\n", NULL, 0, &S.size[F_GAME]);
    else if (played_engine_log[0]) {
        /* a game SteamNX started with its own engine build, not through Autorun */
        body = load_part(played_engine_log, &body_n, 1);
        snprintf(head, sizeof(head), "Last game started from SteamNX: %s, with Q3ArenaNX\n%s\n\n", exe,
                 body ? "Q3ArenaNX's console log (end of it):" : "No console log from Q3ArenaNX: it didn't get as far as writing one.");
        S.file[F_GAME] = with_head(head, body, body_n, &S.size[F_GAME]);
    }
    else if (!autorun_dir || !game_log(autorun_dir, exe, glog, sizeof(glog), base, sizeof(base))) {
        snprintf(head, sizeof(head), "Last game started from SteamNX: %s\nNo log named %s.log in switch/wine/logs. Autorun writes it "
                 "just before a game starts, so the game never got that far.\n", exe, base[0] ? base : "?");
        S.file[F_GAME] = with_head(head, NULL, 0, &S.size[F_GAME]);
    } else {
        struct stat st;
        int same = !stat(glog, &st) && was_mtime >= 0 && (long long)st.st_mtime == was_mtime && (long long)st.st_size == was_size;
        snprintf(head, sizeof(head), "Last game started from SteamNX: %s\nIts log: %s%s\n\n", exe, strrchr(glog, '/') + 1,
                 same ? "\nThis log hasn't changed since before the last Play, so it is from an earlier start: "
                        "the last time, the game never got as far as its log." : " (end of it)");
        body = load_part(glog, &body_n, 1);
        S.file[F_GAME] = with_head(head, body, body_n, &S.size[F_GAME]);
    }
    /* Autorun's own log: its last run, which is its menu when it opened again after the game */
    if (autorun_dir && (size_t)snprintf(p, sizeof(p), "%s/autorun_runtime.log", autorun_dir) < sizeof(p)) {
        body = load_part(p, &body_n, 1);
        if (body) S.file[F_AUTORUN] = with_head("autorun_runtime.log, Autorun's last run (end of it). After a game ends, Autorun "
                                                "opens its menu again and this log is that menu's.\n\n", body, body_n, &S.size[F_AUTORUN]);
    }
    /* every other program log written since the last Play (such as the components
     * setup run first), or else the newest one; 256 KB of the end of each */
    n = autorun_dir ? list_logs(autorun_dir, "autorun_runtime.log", logs, 24) : 0;
    {
        struct text t = {malloc(6 * 256 * 1024 + 4096), 0, 6 * 256 * 1024 + 4096};
        int sent = 0;
        if (t.p) t.p[0] = 0;
        for (k = 0; k < n && sent < 6; ++k) {
            if (glog[0] && !strcmp(logs[k].path, glog)) continue;
            if (sent && (!played_at || logs[k].mtime < played_at)) break;
            body = load_cap(logs[k].path, &body_n, 1, 256 * 1024);
            addf(&t, "%s----- %s%s (end of it)\n%.*s", sent ? "\n" : "", strrchr(logs[k].path, '/') + 1,
                 played_at && logs[k].mtime >= played_at ? ", written since the last Play" : ", the newest, from before the last Play",
                 (int)body_n, body ? body : "");
            free(body);
            ++sent;
        }
        if (t.p && sent) { S.file[F_PROGRAM] = t.p; S.size[F_PROGRAM] = t.n; }
        else free(t.p);
    }

    /* Crash reports: every one since the last Play, from any app, named; else
     * the newest from SteamNX or Autorun. Older ones from other apps are named, not sent. */
    n = crash_dir ? list_logs(crash_dir, NULL, logs, 24) : 0;
    {
        struct text t = {malloc(3 * FILE_MAX + 8192), 0, 3 * FILE_MAX + 8192};
        char others[256] = "", module[64];
        size_t on = 0;
        int sent = 0, ours = 0;
        if (t.p) t.p[0] = 0;
        for (k = 0; k < n && sent < 3 && !ours; ++k) {
            int owner, since = played_at && logs[k].mtime >= played_at;
            body = load(logs[k].path, &body_n);
            if (!body) continue;
            logshare_crash_module(body, body_n, module, sizeof(module));
            owner = logshare_crash_owner(module);
            if (owner || since) {
                char detail[160];
                logshare_crash_detail(strrchr(logs[k].path, '/') + 1, body, body_n, detail, sizeof(detail));
                addf(&t, "%s----- %s\nFrom: %s (%s)%s\n%s\n%.*s", sent ? "\n" : "", strrchr(logs[k].path, '/') + 1,
                     owner == 1 ? "SteamNX" : owner == 2 ? "Autorun, the program that runs the games" : "another app",
                     module[0] ? module : "no module name", since ? ", written since the last Play" : ", from before the last Play",
                     detail, (int)body_n, body);
                if (owner && !S.view.crash_from) S.view.crash_from = owner;
                if (owner) ours = 1;
                ++sent;
            } else if (on < sizeof(others) - 70 && !strstr(others, module[0] ? module : "an unnamed app")) {
                int w = snprintf(others + on, sizeof(others) - on, "%s%s", on ? ", " : "", module[0] ? module : "an unnamed app");
                if (w > 0) on += (size_t)w;
            }
            free(body);
        }
        if (t.p && others[0]) addf(&t, "\nOlder crash reports on the card from other apps, left out: %s\n", others);
        if (t.p && t.n) { S.file[F_CRASH] = t.p; S.size[F_CRASH] = t.n; }
        else free(t.p);
    }
    S.view.has_crash_report = S.view.crash_from > 0;

    for (i = F_SETUP; i < F_COUNT; ++i) total += S.size[i] + 200;
    if (!(S.file[F_ALL] = malloc(total + 200))) return 0;
    S.size[F_ALL] = (size_t)snprintf(S.file[F_ALL], 200, "SteamNX %s logs\n", STEAMNX_VERSION);
    for (i = F_SETUP; i < F_COUNT; ++i) {
        int w = snprintf(S.file[F_ALL] + S.size[F_ALL], 200, "\n===== %s =====\n", title[i]);
        S.size[F_ALL] += (size_t)w;
        if (S.file[i]) { memcpy(S.file[F_ALL] + S.size[F_ALL], S.file[i], S.size[i]); S.size[F_ALL] += S.size[i]; }
        else { memcpy(S.file[F_ALL] + S.size[F_ALL], "(none)\n", 7); S.size[F_ALL] += 7; }
    }
    S.file[F_ALL][S.size[F_ALL]] = 0;
    return 1;
}

/* ---------- the server ---------- */

int logshare_route(const char *req, size_t n, const char *secret, int *head)
{
    size_t m, k = strlen(secret), plen;
    const char *path, *sp;
    int i;
    *head = 0;
    if (n >= 4 && !memcmp(req, "GET ", 4)) m = 4;
    else if (n >= 5 && !memcmp(req, "HEAD ", 5)) m = 5, *head = 1;
    else return -1;
    path = req + m;
    if (!(sp = memchr(path, ' ', n - m))) return -1;
    plen = (size_t)(sp - path);
    if ((size_t)(req + n - sp) < 9 || memcmp(sp, " HTTP/1.", 8)) return -1;
    if (!k || plen < k + 2 || path[0] != '/' || memcmp(path + 1, secret, k) || path[k + 1] != '/') return -1;
    path += k + 2;
    plen -= k + 2;
    if (!plen) return 0;
    for (i = 1; i < F_COUNT; ++i)
        if (strlen(names[i]) == plen && !memcmp(path, names[i], plen)) return i;
    return -1;
}

static int send_all(int fd, const char *p, size_t n)
{
    while (n) {
        ssize_t w = send(fd, p, n, MSG_NOSIGNAL);
        if (w < 0 && errno == EINTR) continue;
        if (w <= 0) return 0;
        p += w;
        n -= (size_t)w;
    }
    return 1;
}

static void answer(int fd, int *bad)
{
    char req[REQUEST_MAX + 1], head[512], page[2048];
    size_t got = 0;
    int route, is_head = 0, h;
    const char *body;
    size_t body_n;
    struct timeval tv = {5, 0};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    /* the request line and headers, at most 2 KB */
    while (got < REQUEST_MAX) {
        ssize_t r = recv(fd, req + got, REQUEST_MAX - got, 0);
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) break;
        got += (size_t)r;
        req[got] = 0;
        if (strstr(req, "\r\n\r\n") || strstr(req, "\n\n")) break;
    }
    req[got] = 0;
    {
        char *eol = memchr(req, '\n', got);
        size_t line = eol ? (size_t)(eol - req) : got;
        if (line && req[line - 1] == '\r') --line;
        route = got ? logshare_route(req, line, S.secret, &is_head) : -1;
    }
    if (route < 0) {
        static const char nf[] = "HTTP/1.1 404 Not Found\r\nContent-Type: text/plain\r\nContent-Length: 10\r\nConnection: close\r\n\r\nNot found\n";
        ++*bad;
        send_all(fd, nf, sizeof(nf) - 1);
        return;
    }
    if (route == 0) {
        size_t i;
        int n = snprintf(page, sizeof(page), "<!DOCTYPE html><html><head><meta charset=\"utf-8\"><meta name=\"viewport\" content=\"width=device-width\">"
                         "<title>SteamNX logs</title></head><body style=\"font-family:sans-serif;font-size:18px\"><h2>SteamNX logs</h2><ul>");
        for (i = 1; i < F_COUNT; ++i)
            n += snprintf(page + n, sizeof(page) - (size_t)n, "<li><a href=\"%s\" download>%s</a>%s</li>", names[i], names[i],
                          S.file[i] ? "" : " (none)");
        n += snprintf(page + n, sizeof(page) - (size_t)n, "</ul><p>steamnx-logs.txt has all of them in one file.</p></body></html>");
        body = page;
        body_n = (size_t)n < sizeof(page) ? (size_t)n : sizeof(page) - 1;
        h = snprintf(head, sizeof(head), "HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\nContent-Length: %u\r\n"
                     "Cache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\nReferrer-Policy: no-referrer\r\n"
                     "Content-Security-Policy: default-src 'none'\r\nConnection: close\r\n\r\n", (unsigned)body_n);
    } else {
        body = S.file[route] ? S.file[route] : "(none)\n";
        body_n = S.file[route] ? S.size[route] : 7;
        h = snprintf(head, sizeof(head), "HTTP/1.1 200 OK\r\nContent-Type: text/plain; charset=utf-8\r\nContent-Length: %u\r\n"
                     "Content-Disposition: attachment; filename=\"%s\"\r\nCache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\n"
                     "Connection: close\r\n\r\n", (unsigned)body_n, names[route]);
    }
    if (h <= 0 || (size_t)h >= sizeof(head)) return;
    if (send_all(fd, head, (size_t)h) && !is_head && send_all(fd, body, body_n) && route > 0) {
        SDL_LockMutex(S.mu);
        S.view.served++;
        SDL_UnlockMutex(S.mu);
    }
}

static int worker(void *unused)
{
    int bad = 0;
    (void)unused;
    while (!SDL_AtomicGet(&S.stop) && bad < BAD_MAX) {
        struct pollfd pf = {S.listener, POLLIN, 0};
        int r = poll(&pf, 1, 250), fd;
        if (r <= 0 || !(pf.revents & POLLIN)) continue;
        if ((fd = accept(S.listener, NULL, NULL)) < 0) continue;
        answer(fd, &bad);
        shutdown(fd, SHUT_RDWR);
        close(fd);
    }
    SDL_LockMutex(S.mu);
    S.view.running = 0;
    SDL_UnlockMutex(S.mu);
    return 0;
}

static void make_secret(void)
{
    static const char abc[] = "abcdefghijkmnpqrstuvwxyz23456789"; /* 32 letters and digits, none that look alike */
    unsigned char r[16];
    size_t i;
#ifdef __SWITCH__
    randomGet(r, sizeof(r));
#else
    {
        FILE *f = fopen("/dev/urandom", "rb");
        if (!f || fread(r, 1, sizeof(r), f) != sizeof(r)) memset(r, 0, sizeof(r));
        if (f) fclose(f);
    }
#endif
    for (i = 0; i < sizeof(r); ++i) S.secret[i] = abc[r[i] & 31]; /* 80 bits */
    S.secret[sizeof(r)] = 0;
    memset(r, 0, sizeof(r));
}

int logshare_start(const char *folder, const char *crash_dir, const char *autorun_dir, uint32_t ip)
{
    struct sockaddr_in a;
    int port, one = 1;
    logshare_stop();
    if (!S.mu && !(S.mu = SDL_CreateMutex())) return 0;
    memset(&S.view, 0, sizeof(S.view));
    if (!ip) { S.view.error = 1; return 0; }
    if (!snapshot(folder, crash_dir, autorun_dir)) { logshare_stop(); S.view.error = 3; return 0; }
    if ((S.listener = socket(AF_INET, SOCK_STREAM, 0)) < 0) { logshare_stop(); S.view.error = 2; return 0; }
    setsockopt(S.listener, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    for (port = PORT_FIRST; port <= PORT_LAST; ++port) {
        memset(&a, 0, sizeof(a));
        a.sin_family = AF_INET;
        a.sin_port = htons((uint16_t)port);
        a.sin_addr.s_addr = ip; /* only the Wi-Fi address, not every interface */
        if (!bind(S.listener, (struct sockaddr *)&a, sizeof(a))) break;
    }
    if (port > PORT_LAST || listen(S.listener, 4)) { logshare_stop(); S.view.error = 2; return 0; }
    make_secret();
    {
        const unsigned char *b = (const unsigned char *)&ip;
        snprintf(S.view.url, sizeof(S.view.url), "http://%u.%u.%u.%u:%d/%s/", b[0], b[1], b[2], b[3], port, S.secret);
    }
    SDL_AtomicSet(&S.stop, 0);
    S.view.running = 1;
    if (!(S.thread = SDL_CreateThreadWithStackSize(worker, "logshare", 128 * 1024, NULL))) { logshare_stop(); S.view.error = 3; return 0; }
    return 1;
}

void logshare_status(struct logshare_view *out)
{
    if (!S.mu) { memset(out, 0, sizeof(*out)); return; }
    SDL_LockMutex(S.mu);
    *out = S.view;
    SDL_UnlockMutex(S.mu);
}

void logshare_stop(void)
{
    size_t i;
    SDL_AtomicSet(&S.stop, 1);
    if (S.thread) { SDL_WaitThread(S.thread, NULL); S.thread = NULL; }
    if (S.listener >= 0) { close(S.listener); S.listener = -1; }
    for (i = 0; i < F_COUNT; ++i) { free(S.file[i]); S.file[i] = NULL; S.size[i] = 0; }
    memset(S.secret, 0, sizeof(S.secret));
    if (S.mu) {
        SDL_LockMutex(S.mu);
        S.view.running = 0;
        S.view.url[0] = 0;
        SDL_UnlockMutex(S.mu);
    }
}
