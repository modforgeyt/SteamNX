/* SteamNX - Steam friends and one-to-one chat. See steam_chat.h.
 * Copyright (C) 2026 Modforge (SteamNX). LGPL-2.1-or-later, see LICENSE-LGPL-2.1. */
#include "steam_chat.h"
#include "steam_wire.h"
#include <string.h>

#define RELATION_FRIEND 3
#define FLAGS_WANTED (1u | 2u | 64u | 256u) /* status, name, last seen, game */

size_t steam_chat_clean(char *out, size_t cap, const unsigned char *in, size_t n)
{
    size_t i = 0, w = 0;
    if (!cap) return 0;
    while (i < n) {
        unsigned char c = in[i];
        size_t len = 1, k;
        uint32_t code;
        if (c < 0x80) code = c;
        else if ((c & 0xE0) == 0xC0) { len = 2; code = c & 0x1F; }
        else if ((c & 0xF0) == 0xE0) { len = 3; code = c & 0x0F; }
        else if ((c & 0xF8) == 0xF0) { len = 4; code = c & 0x07; }
        else { code = 0xFFFD; len = 1; goto put; }
        if (i + len > n) { code = 0xFFFD; len = 1; goto put; }
        for (k = 1; k < len; ++k) {
            if ((in[i + k] & 0xC0) != 0x80) { code = 0xFFFD; len = 1; goto put; }
            code = code << 6 | (in[i + k] & 0x3F);
        }
        /* overlong forms, surrogates and values past Unicode are refused */
        if ((len == 2 && code < 0x80) || (len == 3 && code < 0x800) || (len == 4 && (code < 0x10000 || code > 0x10FFFF)) ||
            (code >= 0xD800 && code <= 0xDFFF)) { code = 0xFFFD; len = 1; }
    put:
        /* control characters (line breaks and tabs too) and invisible
         * direction marks become a space, so a name can't fake the screen */
        if (code < 0x20 || code == 0x7F || (code >= 0x80 && code < 0xA0) || (code >= 0x200B && code <= 0x200F) ||
            (code >= 0x202A && code <= 0x202E) || (code >= 0x2066 && code <= 0x2069) || code == 0xFEFF) code = ' ';
        {
            unsigned char b[4];
            size_t m;
            if (code < 0x80) { b[0] = (unsigned char)code; m = 1; }
            else if (code < 0x800) { b[0] = (unsigned char)(0xC0 | code >> 6); b[1] = (unsigned char)(0x80 | (code & 0x3F)); m = 2; }
            else if (code < 0x10000) { b[0] = (unsigned char)(0xE0 | code >> 12); b[1] = (unsigned char)(0x80 | ((code >> 6) & 0x3F)); b[2] = (unsigned char)(0x80 | (code & 0x3F)); m = 3; }
            else { b[0] = (unsigned char)(0xF0 | code >> 18); b[1] = (unsigned char)(0x80 | ((code >> 12) & 0x3F)); b[2] = (unsigned char)(0x80 | ((code >> 6) & 0x3F)); b[3] = (unsigned char)(0x80 | (code & 0x3F)); m = 4; }
            if (w + m >= cap) break; /* full: cut at a whole character */
            if (!(code == ' ' && (!w || out[w - 1] == ' '))) { memcpy(out + w, b, m); w += m; } /* no runs of spaces */
        }
        i += len;
    }
    while (w && out[w - 1] == ' ') --w;
    out[w] = 0;
    return w;
}

void steam_chat_reset(struct steam_chat *c, uint64_t me)
{
    memset(c, 0, sizeof(*c));
    c->me = me;
}

struct steam_chat_friend *steam_chat_find(struct steam_chat *c, uint64_t id)
{
    size_t i;
    for (i = 0; i < c->n; ++i)
        if (c->f[i].id == id) return c->f + i;
    return NULL;
}

struct steam_chat_conversation *steam_chat_conversation(struct steam_chat *c, uint64_t id, int create)
{
    size_t i, old = 0;
    for (i = 0; i < STEAM_CHAT_CONVERSATIONS; ++i)
        if (c->c[i].friend_id == id) return c->c + i;
    if (!create || !id) return NULL;
    /* a free one, or the one whose newest message is oldest */
    for (i = 0; i < STEAM_CHAT_CONVERSATIONS; ++i) {
        const struct steam_chat_message *a, *b;
        if (!c->c[i].friend_id) { old = i; break; }
        a = c->c[i].n ? steam_chat_at(c->c + i, c->c[i].n - 1) : NULL;
        b = c->c[old].n ? steam_chat_at(c->c + old, c->c[old].n - 1) : NULL;
        if (!a || (b && a->time < b->time)) old = i;
    }
    memset(c->c + old, 0, sizeof(c->c[old]));
    c->c[old].friend_id = id;
    return c->c + old;
}

const struct steam_chat_message *steam_chat_at(const struct steam_chat_conversation *v, unsigned i)
{
    if (i >= v->n) return NULL;
    return v->m + (v->head + STEAM_CHAT_KEEP - v->n + i) % STEAM_CHAT_KEEP;
}

static void add(struct steam_chat_conversation *v, uint32_t time, int mine, const char *text)
{
    struct steam_chat_message *m = v->m + v->head;
    m->time = time;
    m->mine = mine;
    {
        size_t n = strlen(text);
        if (n >= sizeof(m->text)) n = sizeof(m->text) - 1;
        memcpy(m->text, text, n);
        m->text[n] = 0;
    }
    v->head = (v->head + 1) % STEAM_CHAT_KEEP;
    if (v->n < STEAM_CHAT_KEEP) ++v->n;
}

int steam_chat_friends_list(struct steam_chat *c, const unsigned char *body, size_t size)
{
    struct steam_wire_reader r = {body, size, 0, 0};
    struct steam_wire_field f;
    int next, incremental = 0;
    /* first pass: check it all reads, and whether it's a change or the whole list */
    while ((next = steam_wire_next(&r, &f)) == 1) {
        if (f.number == 1 && f.type == 0) incremental = f.integer != 0;
        if (f.number == 2 && f.type == 2) {
            struct steam_wire_reader e = {f.data, f.size, 0, 0};
            struct steam_wire_field g;
            int k;
            while ((k = steam_wire_next(&e, &g)) == 1) {}
            if (k < 0) return 0;
        }
    }
    if (next < 0) return 0;
    if (!incremental) c->n = 0;
    r = (struct steam_wire_reader){body, size, 0, 0};
    while (steam_wire_next(&r, &f) == 1) {
        struct steam_wire_reader e;
        struct steam_wire_field g;
        uint64_t id = 0;
        uint32_t rel = 0;
        struct steam_chat_friend *x;
        if (f.number != 2 || f.type != 2) continue;
        e = (struct steam_wire_reader){f.data, f.size, 0, 0};
        while (steam_wire_next(&e, &g) == 1) {
            if (g.number == 1 && g.type == 1) id = g.integer;
            if (g.number == 2 && g.type == 0) rel = (uint32_t)g.integer;
        }
        if (!id || id == c->me) continue;
        x = steam_chat_find(c, id);
        if (rel != RELATION_FRIEND) { /* removed or not a friend: out of the list */
            if (x) { *x = c->f[c->n - 1]; --c->n; }
            continue;
        }
        if (x || c->n == STEAM_CHAT_FRIENDS) continue;
        x = c->f + c->n++;
        memset(x, 0, sizeof(*x));
        x->id = id;
    }
    ++c->generation;
    return 1;
}

int steam_chat_persona(struct steam_chat *c, const unsigned char *body, size_t size)
{
    struct steam_wire_reader r = {body, size, 0, 0};
    struct steam_wire_field f;
    int next;
    while ((next = steam_wire_next(&r, &f)) == 1) {
        struct steam_wire_reader e;
        struct steam_wire_field g;
        struct steam_chat_friend t;
        int k, have_state = 0, have_name = 0, have_game = 0, have_app = 0, have_seen = 0;
        struct steam_chat_friend *x;
        if (f.number != 2 || f.type != 2) continue;
        memset(&t, 0, sizeof(t));
        e = (struct steam_wire_reader){f.data, f.size, 0, 0};
        while ((k = steam_wire_next(&e, &g)) == 1) {
            if (g.number == 1 && g.type == 1) t.id = g.integer;
            else if (g.number == 2 && g.type == 0 && g.integer <= 7) { t.state = (uint32_t)g.integer; have_state = 1; }
            else if (g.number == 3 && g.type == 0 && g.integer <= UINT32_MAX) { t.app = (uint32_t)g.integer; have_app = 1; }
            else if (g.number == 15 && g.type == 2) { steam_chat_clean(t.name, sizeof(t.name), g.data, g.size); have_name = 1; }
            else if (g.number == 55 && g.type == 2) { steam_chat_clean(t.game, sizeof(t.game), g.data, g.size); have_game = 1; }
            else if (g.number == 47 && g.type == 0 && g.integer <= UINT32_MAX) { t.last_seen = (uint32_t)g.integer; have_seen = 1; }
        }
        if (k < 0) return 0;
        if (!(x = steam_chat_find(c, t.id))) continue; /* only friends are kept */
        if (have_state) x->state = t.state;
        if (have_app) x->app = t.app;
        if (have_name && t.name[0]) { memcpy(x->name, t.name, sizeof(x->name)); x->named = 1; }
        if (have_game || have_app) memcpy(x->game, t.game, sizeof(x->game));
        if (have_seen) x->last_seen = t.last_seen;
    }
    if (next < 0) return 0;
    ++c->generation;
    return 1;
}

int steam_chat_incoming(struct steam_chat *c, const unsigned char *body, size_t size, uint64_t *from)
{
    struct steam_wire_reader r = {body, size, 0, 0};
    struct steam_wire_field f;
    int next, type = 0, echo = 0;
    uint64_t id = 0;
    uint32_t time = 0;
    const unsigned char *text = NULL, *plain = NULL;
    size_t tn = 0, pn = 0;
    char clean[STEAM_CHAT_TEXT];
    struct steam_chat_conversation *v;
    struct steam_chat_friend *x;
    while ((next = steam_wire_next(&r, &f)) == 1) {
        if (f.number == 1 && f.type == 1) id = f.integer;
        else if (f.number == 2 && f.type == 0) type = (int)f.integer;
        else if (f.number == 4 && f.type == 2) { text = f.data; tn = f.size; }
        else if (f.number == 5 && f.type == 5) time = (uint32_t)f.integer;
        else if (f.number == 7 && f.type == 0) echo = f.integer != 0;
        else if (f.number == 8 && f.type == 2) { plain = f.data; pn = f.size; }
    }
    if (next < 0 || !id || type != 1) return 0; /* only chat messages, not typing notices */
    if (!(x = steam_chat_find(c, id))) return 0;   /* only from friends */
    if (plain && pn) { text = plain; tn = pn; }     /* the text without Steam's [tags] */
    if (!text || !steam_chat_clean(clean, sizeof(clean), text, tn)) return 0;
    if (!(v = steam_chat_conversation(c, id, 1))) return 0;
    add(v, time, echo, clean); /* an echo is this account's own message from another device */
    if (!echo) ++x->unread;
    ++c->generation;
    if (from) *from = echo ? 0 : id; /* only someone else's message is new */
    return 1;
}

int steam_chat_recent(struct steam_chat *c, uint64_t friend_id, const unsigned char *body, size_t size)
{
    struct steam_wire_reader r = {body, size, 0, 0};
    struct steam_wire_field f;
    int next;
    struct steam_chat_message tmp[STEAM_CHAT_KEEP];
    size_t n = 0, i;
    uint32_t mine = (uint32_t)(c->me & 0xFFFFFFFFu);
    struct steam_chat_conversation *v;
    while ((next = steam_wire_next(&r, &f)) == 1) {
        struct steam_wire_reader e;
        struct steam_wire_field g;
        uint32_t account = 0, time = 0;
        const unsigned char *text = NULL;
        size_t tn = 0;
        int k;
        if (f.number != 1 || f.type != 2) continue;
        e = (struct steam_wire_reader){f.data, f.size, 0, 0};
        while ((k = steam_wire_next(&e, &g)) == 1) {
            if (g.number == 1 && g.type == 0) account = (uint32_t)g.integer;
            else if (g.number == 2 && g.type == 0) time = (uint32_t)g.integer;
            else if (g.number == 3 && g.type == 2) { text = g.data; tn = g.size; }
        }
        if (k < 0) return 0;
        if (!text || n == STEAM_CHAT_KEEP) continue;
        tmp[n].time = time;
        tmp[n].mine = account == mine;
        if (!steam_chat_clean(tmp[n].text, sizeof(tmp[n].text), text, tn)) continue;
        ++n;
    }
    if (next < 0) return 0;
    if (!(v = steam_chat_conversation(c, friend_id, 1))) return 0;
    {
        /* Steam sends the newest first: put them oldest first, before anything
         * that arrived while asking */
        struct steam_chat_conversation keep = *v;
        memset(v->m, 0, sizeof(v->m));
        v->n = v->head = 0;
        for (i = n; i-- > 0;) add(v, tmp[i].time, tmp[i].mine, tmp[i].text);
        for (i = 0; i < keep.n; ++i) {
            const struct steam_chat_message *m = steam_chat_at(&keep, (unsigned)i);
            if (m && (!n || m->time > tmp[0].time)) add(v, m->time, m->mine, m->text);
        }
        v->history = 1;
    }
    ++c->generation;
    return 1;
}

void steam_chat_sent(struct steam_chat *c, uint64_t friend_id, const char *text, uint32_t time)
{
    struct steam_chat_conversation *v = steam_chat_conversation(c, friend_id, 1);
    char clean[STEAM_CHAT_TEXT];
    if (!v || !steam_chat_clean(clean, sizeof(clean), (const unsigned char *)text, strlen(text))) return;
    add(v, time, 1, clean);
    ++c->generation;
}

size_t steam_chat_body_status(unsigned char *out, size_t cap, uint32_t state)
{
    struct steam_wire_writer w = {out, cap, 0, 0};
    steam_wire_uint(&w, 1, state);   /* persona_state */
    steam_wire_uint(&w, 10, 1);      /* persona_set_by_user */
    return w.failed ? 0 : w.size;
}

size_t steam_chat_body_friend_data(unsigned char *out, size_t cap, const struct steam_chat *c)
{
    struct steam_wire_writer w = {out, cap, 0, 0};
    size_t i;
    steam_wire_uint(&w, 1, FLAGS_WANTED);
    for (i = 0; i < c->n; ++i) steam_wire_fixed64(&w, 2, c->f[i].id);
    return w.failed ? 0 : w.size;
}

size_t steam_chat_body_send(unsigned char *out, size_t cap, uint64_t to, const char *text)
{
    struct steam_wire_writer w = {out, cap, 0, 0};
    size_t n = strlen(text);
    if (!n || n >= STEAM_CHAT_TEXT) return 0;
    steam_wire_fixed64(&w, 1, to);
    steam_wire_uint(&w, 2, 1);        /* chat_entry_type: a chat message */
    steam_wire_bytes(&w, 3, text, n);
    steam_wire_uint(&w, 4, 0);        /* contains_bbcode: no, sent as typed */
    return w.failed ? 0 : w.size;
}

size_t steam_chat_body_recent(unsigned char *out, size_t cap, uint64_t me, uint64_t friend_id)
{
    struct steam_wire_writer w = {out, cap, 0, 0};
    steam_wire_fixed64(&w, 1, me);
    steam_wire_fixed64(&w, 2, friend_id);
    steam_wire_uint(&w, 3, STEAM_CHAT_KEEP);
    steam_wire_uint(&w, 4, 0);        /* most_recent_conversation */
    steam_wire_uint(&w, 6, 0);        /* bbcode_format: plain text */
    return w.failed ? 0 : w.size;
}
