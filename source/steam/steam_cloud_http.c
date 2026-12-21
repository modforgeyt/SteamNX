/* HTTPS transfers to Steam Cloud's storage. See steam_cloud_http.h.
 *
 * Copyright (C) 2026 Modforge (SteamNX). LGPL-2.1-or-later.
 *
 * Always HTTPS with the certificate checked, never a redirect or a proxy.
 * The address and headers Steam hands out are signed and work for anyone
 * who has them, so they are never written to the log. */
#include "steam_cloud_http.h"
#include <curl/curl.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

struct sink { unsigned char *data; size_t size, max; int keep; };
struct ticker { int (*tick)(void *); void *context; curl_off_t last; int stopped; };

static size_t take(char *p, size_t s, size_t m, void *u)
{
    struct sink *k = u;
    size_t n = s * m;
    if (!k->keep) return n; /* an upload's answer is not needed */
    if (n > k->max - k->size) return 0;
    memcpy(k->data + k->size, p, n);
    k->size += n;
    return n;
}
static int keep_going(void *u, curl_off_t a, curl_off_t b, curl_off_t c, curl_off_t d)
{
    struct ticker *t = u;
    (void)a; (void)b; (void)c; (void)d;
    if (t->tick && !t->tick(t->context)) { t->stopped = 1; return 1; }
    return 0;
}

int steam_cloud_host_ok(const char *h)
{
    size_t n = strlen(h), i;
    if (!n || n > 253 || h[0] == '.' || h[0] == '-' || h[n - 1] == '.' || h[n - 1] == '-' || strstr(h, "..")) return 0;
    for (i = 0; i < n; ++i) {
        char c = h[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '-')) return 0;
    }
    return strchr(h, '.') != NULL;
}
int steam_cloud_path_ok(const char *p)
{
    size_t n = strlen(p), i;
    if (!n || n >= 2048 || p[0] != '/' || (n > 1 && p[1] == '/') || strchr(p, '#')) return 0;
    for (i = 0; i < n; ++i)
        if ((unsigned char)p[i] < 0x21 || (unsigned char)p[i] > 0x7e || p[i] == '\\') return 0;
    return 1;
}
static int header_ok(const struct steam_cloud_header *h)
{
    size_t i, n = strlen(h->name);
    static const char *const left_out[] = {"host", "content-length", "transfer-encoding", "connection", "expect"};
    if (!n) return 0;
    for (i = 0; i < n; ++i) {
        char c = h->name[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_')) return 0;
    }
    for (i = 0; h->value[i]; ++i)
        if (((unsigned char)h->value[i] < 0x20 && h->value[i] != '\t') || (unsigned char)h->value[i] == 0x7f) return 0;
    for (i = 0; i < sizeof(left_out) / sizeof(left_out[0]); ++i)
        if (!strcasecmp(h->name, left_out[i])) return -1; /* curl sets these itself */
    return 1;
}

int steam_cloud_https(int method, const char *host, const char *path, const struct steam_cloud_header *h, size_t nh,
                      const void *body, size_t size, unsigned char **out, size_t *out_size, size_t max,
                      int (*tick)(void *), void *context, const char *agent)
{
    char url[2400], line[sizeof(h->name) + sizeof(h->value) + 4];
    struct curl_slist *list = NULL, *more;
    struct sink sink = {NULL, 0, max, out != NULL};
    struct ticker t = {tick, context, 0, 0};
    CURL *c;
    CURLcode rc;
    long status = 0;
    size_t i;
    int has_type = 0, ok = 1;
    if (out) *out = NULL;
    if (out_size) *out_size = 0;
    if ((method != 1 && method != 3 && method != 4) || !steam_cloud_host_ok(host) || !steam_cloud_path_ok(path)) return -1;
    if (method == 1 && (!out || !out_size)) return -1;
    if ((size_t)snprintf(url, sizeof(url), "https://%s%s", host, path) >= sizeof(url)) return -1;
    for (i = 0; i < nh && ok; ++i) {
        int k = header_ok(h + i);
        if (k < 0) continue;
        if (!k) { ok = 0; break; }
        if (!strcasecmp(h[i].name, "content-type")) has_type = 1;
        snprintf(line, sizeof(line), "%s: %s", h[i].name, h[i].value);
        if (!(more = curl_slist_append(list, line))) ok = 0;
        else list = more;
    }
    /* curl would add a form's content type to a body Steam didn't type */
    if (ok && method != 1 && !has_type) { if (!(more = curl_slist_append(list, "Content-Type:"))) ok = 0; else list = more; }
    if (ok && method != 1) { if (!(more = curl_slist_append(list, "Expect:"))) ok = 0; else list = more; }
    if (!ok) { curl_slist_free_all(list); return -1; }
    if (out && !(sink.data = malloc(max ? max : 1))) { curl_slist_free_all(list); return -1; }
    if (!(c = curl_easy_init())) { free(sink.data); curl_slist_free_all(list); return -1; }
    curl_easy_setopt(c, CURLOPT_URL, url);
    curl_easy_setopt(c, CURLOPT_PROXY, "");
    curl_easy_setopt(c, CURLOPT_NETRC, (long)CURL_NETRC_IGNORED);
    curl_easy_setopt(c, CURLOPT_PROTOCOLS, (long)CURLPROTO_HTTPS);
    curl_easy_setopt(c, CURLOPT_REDIR_PROTOCOLS, (long)CURLPROTO_HTTPS);
    curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 0L);
    curl_easy_setopt(c, CURLOPT_SSL_VERIFYPEER, 1L);
    curl_easy_setopt(c, CURLOPT_SSL_VERIFYHOST, 2L);
    curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, 15L);
    curl_easy_setopt(c, CURLOPT_LOW_SPEED_LIMIT, 256L);
    curl_easy_setopt(c, CURLOPT_LOW_SPEED_TIME, 30L);
    curl_easy_setopt(c, CURLOPT_USERAGENT, agent ? agent : "SteamNX");
    curl_easy_setopt(c, CURLOPT_HTTPHEADER, list);
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, take);
    curl_easy_setopt(c, CURLOPT_WRITEDATA, &sink);
    curl_easy_setopt(c, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(c, CURLOPT_XFERINFOFUNCTION, keep_going);
    curl_easy_setopt(c, CURLOPT_XFERINFODATA, &t);
    if (out) curl_easy_setopt(c, CURLOPT_MAXFILESIZE_LARGE, (curl_off_t)max);
    if (method != 1) {
        curl_easy_setopt(c, CURLOPT_CUSTOMREQUEST, method == 3 ? "POST" : "PUT");
        curl_easy_setopt(c, CURLOPT_POSTFIELDSIZE_LARGE, (curl_off_t)size);
        curl_easy_setopt(c, CURLOPT_POSTFIELDS, size ? body : "");
    }
    rc = curl_easy_perform(c);
    curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &status);
    curl_easy_cleanup(c);
    curl_slist_free_all(list);
    if (rc != CURLE_OK || t.stopped) { free(sink.data); return -1; }
    if (out) { *out = sink.data; *out_size = sink.size; }
    return (int)status;
}
