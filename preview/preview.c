/* Desktop preview only: a pretend Steam provider with sample data that drives
 * the real UI in source/main.c through its screens and saves a screenshot of
 * each. Nothing here talks to Steam, and none of it is built into the NRO. */
#include <switch.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include "steam_provider.h"
#include "steam_storage.h"
#include "steam_cloud.h"
#include "self_update.h"
#include "autorun_setup.h"
#include "news.h"
#include <time.h>

#define GAME_DIR "sdmc:/switch/wine/drive_c/Steam/Quake 3 Arena"
static const char *font_path = "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf";

Result plGetSharedFontByType(PlFontData *f, PlSharedFontType t)
{
    static void *data;
    static long size;
    (void)t;
    if (!data) {
        FILE *fp = fopen(font_path, "rb");
        if (!fp) return 1;
        fseek(fp, 0, SEEK_END);
        size = ftell(fp);
        fseek(fp, 0, SEEK_SET);
        data = malloc((size_t)size);
        if (fread(data, 1, (size_t)size, fp) != (size_t)size) { fclose(fp); return 1; }
        fclose(fp);
    }
    f->address = data;
    f->size = (u32)size;
    return 0;
}

/* ---- pretend Steam state ---- */
static struct steam_status_view status = {STEAM_OFFLINE, 0, 0, 0, 0, 0, 0};
static struct steam_download_view download;
static int installed_q3;
static struct steam_game games[] = {
    {400, "Portal", "", 1, 0, 0, 0},
    {504230, "Celeste", "", 1, 0, 0, 0},
    {367520, "Hollow Knight", "", 1, 0, 0, 0},
    {413150, "Stardew Valley", "", 1, 1, 0, 0},
    {105600, "Terraria", "", 1, 0, 0, 0},
    {70, "Half-Life", "", 0, 0, 0, 0},
    {220, "Half-Life 2", "", 0, 0, 0, 0},
    {2200, "Quake III Arena", "", 0, 0, 0, 0},
    {1145360, "Hades", "", 2, 0, 0, 0},
    {440, "Team Fortress 2", "", 0, 0, 0, 0},
    {588650, "Dead Cells", "", 0, 0, 0, 0},
    {590380, "Into the Breach", "", 0, 0, 0, 0},
    {646570, "Slay the Spire", "", 0, 0, 0, 0},
    {2280, "DOOM (1993)", "", 0, 0, 0, 0},
    {620, "Portal 2", "", 0, 0, 0, 0},
    {268910, "Cuphead", "", 0, 0, 0, 0},
    {427520, "Factorio", "", 0, 0, 0, 0},
    {391540, "Undertale", "", 0, 0, 0, 0},
    {212680, "FTL: Faster Than Light", "", 0, 0, 0, 0},
    {9010, "Return to Castle Wolfenstein", "", 0, 0, 0, 0},
};
#define GAMES (sizeof(games) / sizeof(games[0]))

struct steam_provider { int unused; };
static struct steam_provider the_provider;
struct steam_provider *steam_provider_create(void) { return &the_provider; }
void steam_provider_destroy(struct steam_provider *p) { (void)p; }
int steam_provider_set_root(struct steam_provider *p, const char *r) { (void)p; (void)r; return 1; }
int steam_provider_login_qr(struct steam_provider *p) { (void)p; return 1; }
void steam_provider_challenge(struct steam_provider *p, char out[512])
{
    (void)p;
    /* A made-up sample in Steam's QR link format; not a real sign-in code. */
    snprintf(out, 512, "%s", status.state == STEAM_CONFIRM_DEVICE ? "https://s.team/q/1/1234567890123456789" : "");
}
int steam_provider_guard(struct steam_provider *p, const char *c) { (void)p; (void)c; return 1; }
void steam_provider_logout(struct steam_provider *p) { (void)p; }
void steam_provider_status(struct steam_provider *p, struct steam_status_view *o) { (void)p; *o = status; }
void steam_provider_session_status(struct steam_provider *p, struct steam_session_view *o)
{ (void)p; memset(o, 0, sizeof(*o)); o->automatic = status.state == STEAM_ONLINE; o->present = o->automatic; }
int steam_provider_save_automatic_session(struct steam_provider *p) { (void)p; return 1; }
int steam_provider_resume_session(struct steam_provider *p) { (void)p; return 1; }
int steam_provider_refresh_library(struct steam_provider *p) { (void)p; return 1; }
void steam_provider_library_status(struct steam_provider *p, struct steam_library_view *o)
{ (void)p; memset(o, 0, sizeof(*o)); o->state = STEAM_LIBRARY_READY; o->count = GAMES; o->generation = 1u + (unsigned)installed_q3; }
/* Goes through the real steam_library_page and steam_library_matches, so the
 * preview calls them with the same arguments as on the Switch. */
static size_t page(const char *s, size_t off, struct steam_game *out, size_t cap, size_t *total, int only)
{
    static struct steam_game copy[GAMES];
    struct steam_library l = {copy, 0, 0};
    size_t i;
    for (i = 0; i < GAMES; ++i) {
        struct steam_game g = games[i];
        if (g.app_id == 2200) g.installed = installed_q3;
        if (only && g.installed != 1) continue;
        copy[l.count++] = g;
    }
    return steam_library_page(&l, s, off, out, cap, total);
}
size_t steam_provider_library_page(struct steam_provider *p, const char *s, size_t off, struct steam_game *o, size_t c, size_t *t)
{ (void)p; return page(s, off, o, c, t, 0); }
size_t steam_provider_installed_page(struct steam_provider *p, const char *s, size_t off, struct steam_game *o, size_t c, size_t *t)
{ (void)p; return page(s, off, o, c, t, 1); }
static uint32_t inspected;
int steam_provider_inspect(struct steam_provider *p, uint32_t a) { (void)p; inspected = a; return 1; }
void steam_provider_app_status(struct steam_provider *p, struct steam_app_view *o)
{ (void)p; memset(o, 0, sizeof(*o)); o->app_id = inspected; o->state = 2; o->windows = 1; o->size = 503316480ull;
  /* Factorio as a game with only a 64-bit version, the others with both */
  o->has64 = 1; o->has32 = inspected != 427520; o->arch = o->has32 ? 32 : 64; }
void steam_app_prefer32(int on) { (void)on; }
/* no downloads in the preview */
#include "ports_fetch.h"
int port_fetch_start(const struct port *p, const char *nro) { (void)p; (void)nro; return 0; }
int port_fetch_poll(unsigned long long *d, unsigned long long *t, char *why, size_t cap) { (void)d; (void)t; if (why && cap) why[0] = 0; return -1; }
void port_fetch_cancel(void) {}
int steam_provider_install(struct steam_provider *p, uint32_t a) { (void)p; (void)a; return 1; }
void steam_provider_pause_download(struct steam_provider *p) { (void)p; }
void steam_provider_cancel_download(struct steam_provider *p) { (void)p; }
int steam_provider_restart_download(struct steam_provider *p) { (void)p; return 1; }
int steam_provider_restart_poll(struct steam_provider *p) { (void)p; return 0; }
void steam_provider_download_status(struct steam_provider *p, struct steam_download_view *o) { (void)p; *o = download; }
int steam_provider_uninstall(struct steam_provider *p, uint32_t a) { (void)p; (void)a; return 1; }
void steam_provider_remove_status(struct steam_provider *p, struct steam_remove_view *o) { (void)p; memset(o, 0, sizeof(*o)); }
int steam_provider_forget_install(struct steam_provider *p, uint32_t a) { (void)p; (void)a; return 1; }
/* Cloud saves, scripted. The dates are made up. */
static struct steam_cloud_view cloud;
int steam_provider_cloud_sync(struct steam_provider *p, uint32_t a, int c)
{
    (void)p; (void)c;
    cloud = (struct steam_cloud_view){.app_id = a, .state = STEAM_SYNC_WORKING, .done = 1, .total = 3};
    return 1;
}
void steam_provider_cloud_status(struct steam_provider *p, struct steam_cloud_view *o) { (void)p; *o = cloud; }
void steam_provider_cloud_forget(struct steam_provider *p) { (void)p; if (cloud.state != STEAM_SYNC_WORKING) memset(&cloud, 0, sizeof(cloud)); }
void steam_cloud_mark_played(const char *r, uint32_t a) { (void)r; (void)a; }
size_t steam_storage_installed(const char *r, struct steam_installed *o, size_t max)
{
    /* Sample games for the preview's pretend SD card. */
    static const struct steam_installed sample[] = {{504230, "Celeste"}, {2200, "Quake 3 Arena"}, {413150, "Stardew Valley"}};
    size_t n = 0;
    (void)r;
    for (; n < max && n < sizeof(sample) / sizeof(sample[0]); ++n) o[n] = sample[n];
    return n;
}
int steam_install_present(const char *r, uint32_t a) { (void)r; return a == 2200 && installed_q3; }
int steam_storage_directory(const char *r, uint32_t a, char out[512])
{ (void)r; if (a != 2200 || !installed_q3) return 0; snprintf(out, 512, "%s", GAME_DIR); return 1; }
int steam_install_executable(const char *r, uint32_t a, char out[512])
{ (void)r; if (a != 2200 || !installed_q3) return 0; snprintf(out, 512, "%s/quake3.exe", GAME_DIR); return 1; }
int steam_install_select_executable(const char *r, uint32_t a, const char *e) { (void)r; (void)a; (void)e; return 1; }

/* Autorun setup, scripted. The tag is a made-up sample, not a real release. */
static struct autorun_view arv = {.checked = 1, .latest = "sample-1", .published = "2026-12-16", .size = 187695104ull,
                                  .digest = "4f1c9a2e7b0d3e5a8c6f1b2d9e0a7c3b5d8f2e1a4c7b0e9d3f6a2c5b8e1d4f7a"};
void autorun_setup_start(const char *r) { (void)r; }
void autorun_setup_status(struct autorun_view *o) { *o = arv; }
int autorun_setup_check(void) { return 1; }
int autorun_setup_install(void) { return 1; }
void autorun_setup_cancel(void) { }
void autorun_setup_stop(void) { }

/* SteamNX's own updater, scripted. The newer version is a made-up sample. */
static struct self_update_view suv = {.checked = 1, .newer = 1, .latest = "v1.2.3", .published = "2026-12-20", .size = 9976005ull,
                                      .digest = "9b2e4c1a7d0f3e6b8a5c2d1f0e9b7a3c6d4e8f1a2b5c7d0e3f6a9b2c5d8e1f4a",
                                      .nro = "sdmc:/switch/SteamNX/SteamNX.nro"};
void self_update_start(const char *a) { (void)a; }
void self_update_status(struct self_update_view *o) { *o = suv; }
int self_update_check(void) { return 1; }
int self_update_install(void) { return 1; }
void self_update_cancel(void) { }
void self_update_stop(void) { }


/* News, scripted. Every post here is made-up sample text for the preview. */
int news_start(void) { return 1; }
void news_stop(void) { }
void news_want(const uint32_t *apps, size_t n) { (void)apps; (void)n; }
/* Friends and chat, made-up names and messages. */
#include "steam_chat.h"
static int chat_opened;
static struct steam_chat_view chatv;
static void chat_sample(struct steam_chat *c)
{
    static const char *const names[] = {"Rowan", "Mika", "Jules", "Sam", "Avery", "Kit"};
    static const uint32_t states[] = {1, 1, 3, 0, 1, 0};
    size_t i;
    steam_chat_reset(c, 76561190000000001ull);
    for (i = 0; i < 6; ++i) {
        struct steam_chat_friend *f = c->f + c->n++;
        f->id = 76561190000000100ull + i;
        snprintf(f->name, sizeof(f->name), "%s", names[i]);
        f->state = states[i];
        f->named = 1;
    }
    snprintf(c->f[1].game, sizeof(c->f[1].game), "Celeste");
    c->f[1].app = 504230;
    c->f[0].unread = 2;
    steam_chat_sent(c, c->f[0].id, "Did the new SteamNX build fix the crash?", 1797996000u);
    {
        struct steam_chat_conversation *v = steam_chat_conversation(c, c->f[0].id, 1);
        (void)v;
    }
    steam_chat_sent(c, c->f[0].id, "Yes, sign-in works now and the covers load fast.", 1797996300u);
    c->c[0].m[0].mine = 0;
    c->c[0].history = 1;
    c->generation = 7;
}
void steam_provider_chat_open(struct steam_provider *p) { (void)p; chat_opened = 1; chatv.active = chatv.online = 1; chatv.generation = 7; chatv.friends = 6; }
int steam_provider_chat_send(struct steam_provider *p, uint64_t to, const char *t) { (void)p; (void)to; (void)t; return 1; }
int steam_provider_chat_history(struct steam_provider *p, uint64_t id) { (void)p; (void)id; return 1; }
void steam_provider_chat_read(struct steam_provider *p, uint64_t id) { (void)p; (void)id; }
void steam_provider_chat_status(struct steam_provider *p, struct steam_chat_view *o) { (void)p; *o = chatv; }
int steam_provider_chat_copy(struct steam_provider *p, struct steam_chat *o) { (void)p; if (!chat_opened) return 0; chat_sample(o); return 1; }
/* Store details: none in the preview. */
#include "reqs.h"
void reqs_start(void) {}
void reqs_stop(void) {}
void reqs_want(uint32_t app) { (void)app; }
void reqs_get(uint32_t app, struct reqs_view *o) { (void)app; memset(o, 0, sizeof(*o)); }
unsigned news_generation(void) { return 1; }
enum news_state news_get(uint32_t app, struct news_item *out, size_t max, size_t *n)
{
    static const struct { uint32_t app; int days; const char *title, *text; } posts[] = {
        {367520, 1, "Sample post: controller fixes and a new map marker",
         "This is sample text made for the preview, not a real Steam post.\n\nIt shows how a post's text looks here: plain words in short paragraphs, with pictures, video and links left out.\n\n\xE2\x80\xA2 Fixed a rare crash when pausing during a cutscene.\n\xE2\x80\xA2 Added a marker for benches on the map.\n\xE2\x80\xA2 Controller buttons can now be remapped."},
        {504230, 3, "Sample post: speedrun timer settings",
         "Sample text for the preview. A small update adds options for the in-game timer and fixes a few typos in the menus."},
        {2200, 5, "Sample post: server list update",
         "Sample text for the preview. The server browser now remembers the last filter you used."},
        {1145360, 8, "Sample post: patch notes for the latest update",
         "Sample text for the preview. Balance changes for several weapons and a fix for a save issue on some systems."},
        {367520, 12, "Sample post: soundtrack now on sale",
         "Sample text for the preview. Nothing here comes from Steam."},
        {400, 20, "Sample post: anniversary",
         "Sample text for the preview."},
    };
    size_t i;
    *n = 0;
    for (i = 0; i < sizeof(posts) / sizeof(posts[0]) && *n < max; ++i) {
        struct news_item *it;
        if (posts[i].app != app) continue;
        it = out + (*n)++;
        memset(it, 0, sizeof(*it));
        it->app = app;
        it->date = (long long)time(NULL) - posts[i].days * 86400LL;
        snprintf(it->title, sizeof(it->title), "%s", posts[i].title);
        snprintf(it->label, sizeof(it->label), "Sample news");
        snprintf(it->text, sizeof(it->text), "%s", posts[i].text);
    }
    return NEWS_READY;
}

/* ---- the script: one step per frame ---- */
enum { WAIT, SAVE, PRESS, SET_QR, SET_LIBRARY, SET_INSTALLED, AR_INSTALLING, AR_DONE, CLOUD_CHOOSE, Q3_FIXED, QUIT };
struct step { int op; long arg; const char *name; };
#define W8 {WAIT, 0, 0}, {WAIT, 0, 0}, {WAIT, 0, 0}, {WAIT, 0, 0}, {WAIT, 0, 0}, {WAIT, 0, 0}, {WAIT, 0, 0}, {WAIT, 0, 0}
#define W24 W8, W8, W8
static const struct step script[] = {
    W8, {SAVE, 0, "01-autorun-setup"},
    {AR_INSTALLING, 0, 0}, W8, {SAVE, 0, "02-autorun-installing"},
    {AR_DONE, 0, 0}, W8, {SAVE, 0, "03-autorun-installed"},
    {PRESS, HidNpadButton_B, 0}, W8, {SAVE, 0, "04-sign-in"},
    {SET_QR, 0, 0}, W8, {PRESS, HidNpadButton_AnyDown, 0}, W8, {PRESS, HidNpadButton_AnyDown, 0}, W8, {SAVE, 0, "05-qr-code"},
    {PRESS, HidNpadButton_A, 0}, W24, {SAVE, 0, "05-qr-installed-games"}, {PRESS, HidNpadButton_B, 0}, W8,
    {SET_LIBRARY, 0, 0}, W24, {PRESS, HidNpadButton_AnyRight, 0}, W24, {SAVE, 0, "06-home"},
    {PRESS, HidNpadButton_AnyDown, 0}, W24, {SAVE, 0, "07-home-news"},
    {PRESS, HidNpadButton_Y, 0}, W8, {PRESS, HidNpadButton_AnyDown, 0}, W24, {SAVE, 0, "08-whats-new"},
    {PRESS, HidNpadButton_A, 0}, W24, {SAVE, 0, "09-news-post"},
    {PRESS, HidNpadButton_Minus, 0}, W24, {SAVE, 0, "10-menu"},
    {PRESS, HidNpadButton_AnyUp, 0}, W8, {PRESS, HidNpadButton_AnyUp, 0}, W8, {PRESS, HidNpadButton_A, 0}, W24, {PRESS, HidNpadButton_AnyRight, 0}, W24, {SAVE, 0, "11-library"},
    {PRESS, HidNpadButton_R, 0}, W8, {PRESS, HidNpadButton_AnyRight, 0}, W8, {PRESS, HidNpadButton_AnyRight, 0}, W8,
    {PRESS, HidNpadButton_A, 0}, W24, {SAVE, 0, "12-game-downloading"},
    {SET_INSTALLED, 0, 0}, W24, {SAVE, 0, "13-game-installed"},
    {PRESS, HidNpadButton_AnyDown, 0}, W24, {SAVE, 0, "14-game-updates-and-news"},
    {PRESS, HidNpadButton_AnyUp, 0}, W24, {PRESS, HidNpadButton_AnyRight, 0}, W8, {PRESS, HidNpadButton_A, 0}, W24, {SAVE, 0, "15-properties"},
    {PRESS, HidNpadButton_AnyDown, 0}, W8, {PRESS, HidNpadButton_AnyDown, 0}, W8, {PRESS, HidNpadButton_AnyDown, 0}, W8,
    {PRESS, HidNpadButton_A, 0}, W24, {PRESS, HidNpadButton_AnyDown, 0}, W24, {SAVE, 0, "16-performance"},
    {PRESS, HidNpadButton_B, 0}, W8,
    {PRESS, HidNpadButton_B, 0}, W8, {PRESS, HidNpadButton_AnyRight, 0}, W8,
    {PRESS, HidNpadButton_A, 0}, W24, {SAVE, 0, "17-verify-update"},
    {PRESS, HidNpadButton_B, 0}, W8, {PRESS, HidNpadButton_Minus, 0}, W24,
    {PRESS, HidNpadButton_AnyDown, 0}, W8, {PRESS, HidNpadButton_AnyDown, 0}, W8, {PRESS, HidNpadButton_AnyDown, 0}, W8,
    {PRESS, HidNpadButton_AnyDown, 0}, W8, {PRESS, HidNpadButton_AnyDown, 0}, W8, {PRESS, HidNpadButton_A, 0}, W24, {SAVE, 0, "18-update"},
    {PRESS, HidNpadButton_B, 0}, W8, {PRESS, HidNpadButton_AnyLeft, 0}, W8, {PRESS, HidNpadButton_AnyLeft, 0}, W8,
    {PRESS, HidNpadButton_AnyLeft, 0}, W8,
    {Q3_FIXED, 1, 0}, {PRESS, HidNpadButton_A, 0}, W24, {SAVE, 0, "19-needs-32-bit-forwarder"}, {PRESS, HidNpadButton_B, 0}, W8, {Q3_FIXED, 0, 0},
    {PRESS, HidNpadButton_A, 0}, W24, {SAVE, 0, "19-loading-cloud-saves"},
    {CLOUD_CHOOSE, 0, 0}, W24, {SAVE, 0, "20-cloud-choose"},
    {PRESS, HidNpadButton_B, 0}, W8, {PRESS, HidNpadButton_Minus, 0}, W24,
    {PRESS, HidNpadButton_AnyDown, 0}, W8, {PRESS, HidNpadButton_AnyDown, 0}, W8, {PRESS, HidNpadButton_AnyDown, 0}, W8,
    {PRESS, HidNpadButton_AnyDown, 0}, W8, {PRESS, HidNpadButton_AnyDown, 0}, W8, {PRESS, HidNpadButton_AnyDown, 0}, W8, {PRESS, HidNpadButton_A, 0}, W24, W24, {SAVE, 0, "21-crash-logs"},
    {PRESS, HidNpadButton_B, 0}, W8,
    {PRESS, HidNpadButton_Minus, 0}, W24, {PRESS, HidNpadButton_AnyUp, 0}, W8, {PRESS, HidNpadButton_AnyUp, 0}, W8,
    {PRESS, HidNpadButton_AnyUp, 0}, W8, {PRESS, HidNpadButton_AnyUp, 0}, W8, {PRESS, HidNpadButton_AnyUp, 0}, W8,
    {PRESS, HidNpadButton_AnyUp, 0}, W8, {PRESS, HidNpadButton_AnyUp, 0}, W8, {PRESS, HidNpadButton_AnyUp, 0}, W8,
    {PRESS, HidNpadButton_AnyDown, 0}, W8, {PRESS, HidNpadButton_AnyDown, 0}, W8, {PRESS, HidNpadButton_A, 0}, W24, {SAVE, 0, "23-friends"},
    {PRESS, HidNpadButton_AnyDown, 0}, W8, {PRESS, HidNpadButton_AnyDown, 0}, W8, {PRESS, HidNpadButton_AnyDown, 0}, W8,
    {PRESS, HidNpadButton_A, 0}, W24, {SAVE, 0, "24-chat"},
    {PRESS, HidNpadButton_B, 0}, W8, {PRESS, HidNpadButton_B, 0}, W8,
    {QUIT, 0, 0},
};
static size_t pc;
static u64 next_down, this_down;
static int quitting;

void padUpdate(PadState *p) { (void)p; this_down = next_down; next_down = 0; }
u64 padGetButtonsDown(PadState *p) { (void)p; return this_down; }
u64 padGetButtons(PadState *p) { (void)p; return this_down; }
bool appletMainLoop(void) { return !quitting; }

static void save(SDL_Renderer *r, const char *name)
{
    char path[256];
    SDL_Surface *s = SDL_CreateRGBSurfaceWithFormat(0, 1280, 720, 32, SDL_PIXELFORMAT_ARGB8888);
    if (!s) return;
    SDL_RenderReadPixels(r, NULL, SDL_PIXELFORMAT_ARGB8888, s->pixels, s->pitch);
    snprintf(path, sizeof(path), "%s/%s.bmp", getenv("SHOTS") ? getenv("SHOTS") : ".", name);
    SDL_SaveBMP(s, path);
    SDL_FreeSurface(s);
}

#undef SDL_RenderPresent
void preview_present(SDL_Renderer *r)
{
    const struct step *s = pc < sizeof(script) / sizeof(script[0]) ? &script[pc++] : NULL;
    if (!s) { quitting = 1; SDL_RenderPresent(r); return; }
    SDL_Delay(25); /* let animations and the cover thread move on */
    switch (s->op) {
    case SAVE: save(r, s->name); break;
    case PRESS: next_down = (u64)s->arg; break;
    case SET_QR: status.state = STEAM_CONFIRM_DEVICE; break;
    case SET_LIBRARY:
        status.state = STEAM_ONLINE;
        status.steam_id = 1;
        download = (struct steam_download_view){.state = STEAM_DOWNLOAD_FILES, .app_id = 2200,
                                                .downloaded = 211812352ull, .total = 503316480ull,
                                                .bytes_per_second = 6.4 * 1024 * 1024};
        snprintf(download.file, sizeof(download.file), "baseq3/pak0.pk3");
        break;
    case Q3_FIXED: {
        /* the Steam quake3.exe's header as its Autorun log describes it: no
         * relocations at 0x400000, the entry point in a last .bind section;
         * or back to a bare header that the checks let through */
        static const char *const path = "sdmc:/switch/wine/drive_c/Steam/Quake 3 Arena/quake3.exe";
        unsigned char h[1024] = {0};
        static const char *const names[] = {".text", ".rdata", ".data", ".rsrc", ".bind"};
        static const unsigned va[] = {0x1000, 0x9a000, 0xbd000, 0x85f000, 0x86d000};
        FILE *f = fopen(path, "wb");
        int i;
#define P32(o, v) do { unsigned v_ = (v); h[(o)] = (unsigned char)v_; h[(o) + 1] = (unsigned char)(v_ >> 8); h[(o) + 2] = (unsigned char)(v_ >> 16); h[(o) + 3] = (unsigned char)(v_ >> 24); } while (0)
        h[0] = 'M'; h[1] = 'Z'; P32(0x3c, 64); memcpy(h + 64, "PE\0\0", 4); h[68] = 0x4c; h[69] = 0x01;
        if (s->arg) {
            h[70] = 5; h[84] = 224; h[86] = 0x03; h[87] = 0x01;
            h[88] = 0x0b; h[89] = 0x01; P32(88 + 16, 0x86d000); P32(88 + 28, 0x400000); P32(88 + 56, 0x86e000); P32(88 + 92, 16);
            for (i = 0; i < 5; ++i) { memcpy(h + 88 + 224 + i * 40, names[i], strlen(names[i])); P32(88 + 224 + i * 40 + 8, 0x1000); P32(88 + 224 + i * 40 + 12, va[i]); }
        }
#undef P32
        if (f) { fwrite(h, 1, sizeof(h), f); fclose(f); }
        break;
    }
    case SET_INSTALLED:
        installed_q3 = 1;
        download = (struct steam_download_view){.state = STEAM_DOWNLOAD_COMPLETE, .app_id = 2200,
                                                .downloaded = 503316480ull, .total = 503316480ull};
        break;
    case AR_INSTALLING:
        arv.job = AUTORUN_INSTALLING;
        arv.committing = 1;
        snprintf(arv.phase, sizeof(arv.phase), "Installing - do not power off");
        arv.current = 121634816ull;
        arv.total = 402653184ull;
        break;
    case AR_DONE:
        memset(&arv.phase, 0, sizeof(arv.phase));
        arv.job = AUTORUN_IDLE;
        arv.committing = 0;
        arv.present = arv.installed_now = 1;
        snprintf(arv.installed, sizeof(arv.installed), "sample-1");
        break;
    case CLOUD_CHOOSE:
        cloud.state = STEAM_SYNC_CHOOSE;
        cloud.conflicts = 2;
        cloud.switch_time = (long long)time(NULL) - 2 * 86400LL;
        cloud.cloud_time = (long long)time(NULL) - 3600LL;
        break;
    case QUIT: quitting = 1; break;
    default: break;
    }
    SDL_RenderPresent(r);
}
