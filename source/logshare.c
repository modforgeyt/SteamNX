/* SteamNX - log sharing on the local network. See logshare.h.
 *
 * Copyright (C) 2026 Modforge (SteamNX). LGPL-2.1-or-later, see LICENSE-LGPL-2.1. */
#define _GNU_SOURCE /* memmem */
#include "logshare.h"
#include <SDL2/SDL.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/stat.h>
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

enum { F_ALL = 1, F_LOG, F_PREVIOUS, F_CRASH, F_AUTORUN, F_COUNT };
static const char *const names[F_COUNT] = {"", "steamnx-logs.txt", "log.txt", "log-previous.txt", "crash-report.txt", "autorun-log.txt"};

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

/* The first megabyte, or with tail the last one, starting at a whole line. */
static char *load_part(const char *path, size_t *size, int tail)
{
    FILE *f = fopen(path, "rb");
    char *buf;
    size_t n, skip = 0;
    long end;
    *size = 0;
    if (!f) return NULL;
    if (tail && !fseek(f, 0, SEEK_END) && (end = ftell(f)) > (long)FILE_MAX) {
        if (fseek(f, end - (long)FILE_MAX, SEEK_SET)) { fclose(f); return NULL; }
        skip = 1;
    } else rewind(f);
    if (!(buf = malloc(FILE_MAX + 1))) { fclose(f); return NULL; }
    n = fread(buf, 1, FILE_MAX, f);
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
static char *load(const char *path, size_t *size) { return load_part(path, size, 0); }

/* The newest .log in a folder: Atmosphère's crash_reports, or Autorun's logs. */
static int newest_report(const char *dir, char *out, size_t cap)
{
    DIR *d = opendir(dir);
    struct dirent *de;
    time_t best = 0;
    int found = 0, seen = 0;
    if (!d) return 0;
    while ((de = readdir(d)) && seen++ < 2000) {
        char p[600];
        struct stat st;
        size_t len = strlen(de->d_name);
        if (len < 5 || strcasecmp(de->d_name + len - 4, ".log")) continue;
        if ((size_t)snprintf(p, sizeof(p), "%s/%s", dir, de->d_name) >= sizeof(p) || stat(p, &st) || !S_ISREG(st.st_mode)) continue;
        if (!found || st.st_mtime > best || (st.st_mtime == best && strcmp(p, out) > 0)) {
            if (strlen(p) < cap) { strcpy(out, p); best = st.st_mtime; found = 1; }
        }
    }
    closedir(d);
    return found;
}

static int snapshot(const char *folder, const char *crash_dir, const char *autorun_dir)
{
    char p[600], report[600] = "", game_log[600] = "";
    size_t i, total = 0;
    static const char *const title[F_COUNT] = {"", "", "SteamNX log, this run (log.txt)", "SteamNX log, the run before (log-previous.txt)",
                                               "Newest Atmosphere crash report", "Newest Autorun log, the game's last run (end of it)"};
    snprintf(p, sizeof(p), "%s/log.txt", folder);
    S.file[F_LOG] = load(p, &S.size[F_LOG]);
    snprintf(p, sizeof(p), "%s/log-previous.txt", folder);
    S.file[F_PREVIOUS] = load(p, &S.size[F_PREVIOUS]);
    if (crash_dir && newest_report(crash_dir, report, sizeof(report))) S.file[F_CRASH] = load(report, &S.size[F_CRASH]);
    S.view.has_crash_report = S.file[F_CRASH] != NULL;
    /* the newest log in Autorun's logs folder: how the game's last start went */
    if (autorun_dir && newest_report(autorun_dir, game_log, sizeof(game_log))) S.file[F_AUTORUN] = load_part(game_log, &S.size[F_AUTORUN], 1);
    for (i = F_LOG; i < F_COUNT; ++i) total += S.size[i] + 200;
    if (!(S.file[F_ALL] = malloc(total + 200))) return 0;
    S.size[F_ALL] = (size_t)snprintf(S.file[F_ALL], 200, "SteamNX %s logs\n", STEAMNX_VERSION);
    for (i = F_LOG; i < F_COUNT; ++i) {
        int n = snprintf(S.file[F_ALL] + S.size[F_ALL], 200, "\n===== %s =====\n", title[i]);
        S.size[F_ALL] += (size_t)n;
        if (S.file[i]) { memcpy(S.file[F_ALL] + S.size[F_ALL], S.file[i], S.size[i]); S.size[F_ALL] += S.size[i]; }
        else { memcpy(S.file[F_ALL] + S.size[F_ALL], "(none)\n", 7); S.size[F_ALL] += 7; }
    }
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
    char req[REQUEST_MAX + 1], head[512], page[1024];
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
