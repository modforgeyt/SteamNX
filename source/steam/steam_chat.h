/* SteamNX - Steam friends and one-to-one chat over the CM connection.
 * Copyright (C) 2026 Modforge (SteamNX). LGPL-2.1-or-later, see LICENSE-LGPL-2.1.
 *
 * Reads what Steam sends (the friends list, friends' names and status, and
 * incoming messages) and builds the requests SteamNX sends (going online,
 * asking for names, sending a message, recent history). Names and messages
 * are other people's text: they are cut to a fixed length, made valid UTF-8,
 * and control characters are replaced. No message text is ever logged. */
#ifndef STEAMNX_STEAM_CHAT_H
#define STEAMNX_STEAM_CHAT_H
#include <stddef.h>
#include <stdint.h>

#define STEAM_CHAT_FRIENDS 400
#define STEAM_CHAT_NAME 64
#define STEAM_CHAT_TEXT 512
#define STEAM_CHAT_KEEP 40     /* messages kept per conversation */
#define STEAM_CHAT_CONVERSATIONS 24

struct steam_chat_message { uint32_t time; int mine; char text[STEAM_CHAT_TEXT]; };
struct steam_chat_friend {
    uint64_t id;
    char name[STEAM_CHAT_NAME], game[STEAM_CHAT_NAME];
    uint32_t state;      /* 0 offline, 1 online, 2 busy, 3 away, 4 snooze, 5 trade, 6 play */
    uint32_t app;        /* game being played, 0 none */
    uint32_t last_seen;  /* Unix time */
    unsigned unread;
    int named;           /* Steam sent the name */
};
struct steam_chat_conversation {
    uint64_t friend_id;
    unsigned n, head;    /* ring of the newest STEAM_CHAT_KEEP */
    int history;         /* recent history was loaded */
    struct steam_chat_message m[STEAM_CHAT_KEEP];
};
struct steam_chat {
    uint64_t me;
    size_t n;
    struct steam_chat_friend f[STEAM_CHAT_FRIENDS];
    struct steam_chat_conversation c[STEAM_CHAT_CONVERSATIONS];
    unsigned generation; /* changes whenever anything shown changes */
};

void steam_chat_reset(struct steam_chat *, uint64_t me);
/* Steam's messages. 1 when read, 0 when it wasn't valid (nothing changed). */
int steam_chat_friends_list(struct steam_chat *, const unsigned char *body, size_t size);
int steam_chat_persona(struct steam_chat *, const unsigned char *body, size_t size);
/* An incoming message. 1 read; *from is the friend's id when it's theirs,
 * 0 when it's this account's own message echoed from another device. */
int steam_chat_incoming(struct steam_chat *, const unsigned char *body, size_t size, uint64_t *from);
/* The answer to GetRecentMessages for this friend. */
int steam_chat_recent(struct steam_chat *, uint64_t friend_id, const unsigned char *body, size_t size);
/* A message this Switch sent, once Steam accepted it. */
void steam_chat_sent(struct steam_chat *, uint64_t friend_id, const char *text, uint32_t time);

struct steam_chat_friend *steam_chat_find(struct steam_chat *, uint64_t id);
struct steam_chat_conversation *steam_chat_conversation(struct steam_chat *, uint64_t id, int create);
/* The i-th message, oldest first. */
const struct steam_chat_message *steam_chat_at(const struct steam_chat_conversation *, unsigned i);

/* Request bodies. Return the size, 0 on failure. */
size_t steam_chat_body_status(unsigned char *out, size_t cap, uint32_t state);
size_t steam_chat_body_friend_data(unsigned char *out, size_t cap, const struct steam_chat *);
size_t steam_chat_body_send(unsigned char *out, size_t cap, uint64_t to, const char *text);
size_t steam_chat_body_recent(unsigned char *out, size_t cap, uint64_t me, uint64_t friend_id);
/* Makes text safe to keep and show: valid UTF-8, no control characters, cut
 * at a whole character to fit cap. Returns the length. */
size_t steam_chat_clean(char *out, size_t cap, const unsigned char *in, size_t n);
#endif
