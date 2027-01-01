/* SteamNX - an unofficial Steam library, downloader and Autorun
 * launcher for Nintendo Switch homebrew (Atmosphere, no Linux).
 *
 * Copyright (C) 2026 Modforge (SteamNX).
 * This program is free software; you can redistribute it and/or modify it
 * under the terms of the GNU Lesser General Public License as published by
 * the Free Software Foundation; either version 2.1 of the License, or (at
 * your option) any later version. See LICENSE.
 *
 * The Steam sign-in and download engine in source/steam is taken from
 * CorkDeck (https://github.com/plv890/CorkDeck, LGPL-2.1-or-later). Games
 * are started with Autorun (https://github.com/autorunhq/autorun), which this
 * app installs and updates itself (source/autorun_setup.c). This file
 * is the user interface only: it never sees a password, and the sign-in
 * challenge and tokens are never written to any log. */
#include <switch.h>
#include <SDL2/SDL.h>
#include <SDL2/SDL_ttf.h>
#include <curl/curl.h>
#include <dirent.h>
#include <errno.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <time.h>
#include <unistd.h>
#include "autorun_setup.h"
#include "autorun_env.h"
#include "pe_scan.h"
#include "ports.h"
#include "ports_fetch.h"
#include "perf.h"
#include "logshare.h"
#include "covers.h"
#include "reqs.h"
#include "steam_chat.h"
#include "steam_wire.h"
#include "news.h"
#include "qrcodegen.h"
#include "self_update.h"
#include "steam_provider.h"
#include "steam_app.h"
#include "steam_cloud.h"
#include "steam_storage.h"
#include "ui.h"
#include "steplog.h"

#define ROOT "sdmc:/switch/wine"
#define RUNTIME ROOT "/wine-nx-runtime.nro"
#define DRIVE_C ROOT "/drive_c/"
#define RUN_MARKER "sdmc:/switch/SteamNX/running.txt"
#define QUAKE3_APP 2200u
#define QUAKE3_ARGS "+set r_mode -1 +set r_customwidth 1280 +set r_customheight 720 +set r_fullscreen 1"

/* Library grid */
#define COLS 7
#define TILE_W 144
#define TILE_H 216
#define GAP_X 24
#define PITCH 260 /* row height, with room for the name above the chosen game */
#define GRID_X ((SW - (COLS * TILE_W + (COLS - 1) * GAP_X)) / 2)
#define VIEW_TOP 134
#define VIEW_BOTTOM (SH - 62)
#define FIRST_ROW (VIEW_TOP + 42)

/* Touch targets */
enum { H_TAB = 100, H_ACT = 200, H_DLG = 300, H_ROW = 400, H_SIGNIN = 500, H_TOGGLE = 501, H_BACK = 502, H_MENU = 503, H_MENU_CLOSE = 504, H_AR = 700,
       H_MENU_ITEM = 800, H_SHELF = 850, H_CARD = 900, H_NEWS = 950, H_TILE = 1000, H_CHAT_WRITE = 560, H_FRIEND = 600 };

/* Colours of the Deck-style look */
static const SDL_Color C_BG = {14, 20, 27, 255}, C_PANEL = {30, 38, 48, 235}, C_PLAY = {84, 186, 64, 255};

/* QR code of the sign-in link Steam sends. The link is drawn, never stored. */
static void draw_qr(const char *payload, int x, int y, int size)
{
    static uint8_t qr[qrcodegen_BUFFER_LEN_MAX], tmp[qrcodegen_BUFFER_LEN_MAX];
    int n, scale, i, j, off;
    if (!payload[0] || !qrcodegen_encodeText(payload, tmp, qr, qrcodegen_Ecc_MEDIUM, qrcodegen_VERSION_MIN,
                                             qrcodegen_VERSION_MAX, qrcodegen_Mask_AUTO, true))
        return;
    n = qrcodegen_getSize(qr);
    scale = size / (n + 8);
    if (scale < 1) scale = 1;
    off = (size - scale * n) / 2;
    rrect(x, y, size, size, 18, C_WHITE);
    SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_NONE);
    SDL_SetRenderDrawColor(ren, 0, 0, 0, 255);
    for (j = 0; j < n; ++j)
        for (i = 0; i < n; ++i)
            if (qrcodegen_getModule(qr, i, j)) {
                SDL_Rect rc = {x + off + i * scale, y + off + j * scale, scale, scale};
                SDL_RenderFillRect(ren, &rc);
            }
    memset(tmp, 0, sizeof(tmp));
    memset(qr, 0, sizeof(qr));
}

/* ---------- helpers ---------- */
static void human(uint64_t b, char out[32])
{
    if (b >= 1024ull * 1024 * 1024) snprintf(out, 32, "%.2f GB", b / (1024.0 * 1024 * 1024));
    else if (b >= 1024ull * 1024) snprintf(out, 32, "%.1f MB", b / (1024.0 * 1024));
    else snprintf(out, 32, "%llu KB", (unsigned long long)(b / 1024));
}

static uint64_t free_space(void)
{
    struct statvfs v;
    if (statvfs("sdmc:/", &v)) return 0;
    return (uint64_t)v.f_bavail * (uint64_t)v.f_frsize;
}

static int is_file(const char *p)
{
    struct stat st;
    return !lstat(p, &st) && S_ISREG(st.st_mode);
}

static int is_dir(const char *p)
{
    struct stat st;
    return !lstat(p, &st) && S_ISDIR(st.st_mode);
}

static int keyboard(const char *title, const char *initial, char *out, size_t size)
{
    SwkbdConfig k;
    Result rc;
    char result[512] = {0};
    if (size > sizeof(result)) size = sizeof(result);
    if (R_FAILED(swkbdCreate(&k, 0))) return 0;
    swkbdConfigMakePresetDefault(&k);
    swkbdConfigSetHeaderText(&k, title);
    swkbdConfigSetGuideText(&k, title);
    if (initial && initial[0]) swkbdConfigSetInitialText(&k, initial);
    swkbdConfigSetStringLenMax(&k, (u32)(size - 1));
    rc = swkbdShow(&k, result, size);
    swkbdClose(&k);
    if (R_FAILED(rc)) return 0;
    result[strcspn(result, "\r\n")] = 0;
    snprintf(out, size, "%s", result);
    memset(result, 0, sizeof(result));
    return 1;
}

static const char *sign_in_error(unsigned int code)
{
    switch (code) {
    case 2: case 102: return "No connection to Steam. Check the Switch's Wi-Fi and try again.";
    case 103: return "Secure connection to Steam failed. Check the Switch's date and time.";
    case 104: case 106: case 4: case 6: return "Steam isn't answering right now. Try again later.";
    case 1027: return "The QR code expired. Choose Try again for a new one.";
    case 1084: return "Steam's rate limit was reached. Wait a while, then try again.";
    case 1015: return "Steam denied this sign-in.";
    case 1065: case 1088: return "Wrong Steam Guard code. Try again.";
    case 3401: return "Can't read or save the saved sign-in on the SD card.";
    case 3402: case 3403: return "The saved sign-in can't be used any more. Sign in again.";
    default: return "Sign-in failed. Choose Try again.";
    }
}

static const char *download_error(unsigned int code, int shared)
{
    if (code >= 2000 && code < 3000) return "The connection to Steam dropped. It retries by itself, or press A to resume.";
    /* Steam's own refusal for a game lent through Steam Families: SteamNX
     * doesn't get around it */
    if (shared && (code == 1015 || code == 3005))
        return "Steam won't give this family-shared game's files right now. Its owner may be playing it, or its maker doesn't allow sharing. Try again later.";
    switch (code) {
    case 3005: return "Steam won't give this account the game's details.";
    case 1015: return "Steam says this account has no licence for these files.";
    case 3001: case 3002: return "Steam's information about this game is missing or invalid.";
    case 3004: return "No Steam download server could be used.";
    case 3101: return "SD card error. Check the SD card.";
    case 3102: return "Not enough free space on the SD card.";
    case 3103: return "A file failed its check. Press A to resume and repair it.";
    case 3104: return "Unsafe or unsupported install path.";
    case 3105: return "Steam has no Windows files for this game, or it's already installed.";
    case 3106: return "Steam download server or network error. Press A to resume.";
    case 3107: return "Paused. Downloaded files are kept.";
    case 3110: return "A partial download from another game version is in the way. Delete the download first.";
    case 3111: return "This game has no files in your language.";
    case 3112: return "Couldn't remove all partial files. Press X to try again.";
    default: return "Download failed. Details are in sdmc:/switch/wine/logs/steam-download-failures.log";
    }
}

static const char *download_state_name(enum steam_download_state s)
{
    switch (s) {
    case STEAM_DOWNLOAD_PLANNING: return "Preparing";
    case STEAM_DOWNLOAD_MANIFESTS: return "Getting file list";
    case STEAM_DOWNLOAD_FILES: return "Downloading";
    case STEAM_DOWNLOAD_VERIFYING: return "Verifying";
    case STEAM_DOWNLOAD_COMMITTING: return "Finishing install";
    case STEAM_DOWNLOAD_COMPLETE: return "Installed";
    case STEAM_DOWNLOAD_CANCELLED: return "Paused";
    case STEAM_DOWNLOAD_ERROR: return "Stopped";
    case STEAM_DOWNLOAD_CLEANING: return "Deleting partial download";
    case STEAM_DOWNLOAD_DISCARDED: return "Download deleted";
    default: return "";
    }
}

static int partial_download(uint32_t app)
{
    char p[256];
    struct stat st;
    snprintf(p, sizeof(p), ROOT "/steam/staging/%u", app);
    return !lstat(p, &st) && S_ISDIR(st.st_mode);
}

/* Size recorded at install time in the game's own install marker. */
static uint64_t installed_size(const char *dir)
{
    char p[640], line[256];
    unsigned long long size = 0;
    FILE *f;
    if (!dir[0] || snprintf(p, sizeof(p), "%s/autorun-steam-install.ini", dir) >= (int)sizeof(p) || !(f = fopen(p, "r"))) return 0;
    while (fgets(line, sizeof(line), f))
        if (!strncmp(line, "size=", 5)) size = strtoull(line + 5, NULL, 10);
    fclose(f);
    return size;
}

/* quake3.exe -> quake3<suffix>, beside it. Autorun reads a program's own
 * files there: .args.txt (command line), .box64.txt (Box64 options) and
 * .wine-nx.txt (its settings, such as d3d=dxvk). */
static int side_path(const char *exe, const char *suffix, char out[600])
{
    size_t n = strlen(exe), k = strlen(suffix);
    if (n < 4 || n - 4 + k >= 600 || strcasecmp(exe + n - 4, ".exe")) return 0;
    memcpy(out, exe, n - 4);
    strcpy(out + n - 4, suffix);
    return 1;
}

/* quake3.exe -> quake3.args.txt, which Autorun reads as the command line. */
static int args_path(const char *exe, char out[600])
{
    return side_path(exe, ".args.txt", out);
}

static void read_args(const char *exe, char out[256])
{
    char p[600];
    FILE *f;
    out[0] = 0;
    if (!args_path(exe, p) || !(f = fopen(p, "r"))) return;
    if (!fgets(out, 256, f)) out[0] = 0;
    fclose(f);
    out[strcspn(out, "\r\n")] = 0;
}

static int write_args(const char *exe, const char *args)
{
    char p[600], tmp[610];
    FILE *f;
    int ok;
    if (!args_path(exe, p) || strpbrk(args, "\r\n")) return 0;
    if (!args[0]) return !unlink(p) || errno == ENOENT;
    snprintf(tmp, sizeof(tmp), "%s.tmp", p);
    if (!(f = fopen(tmp, "w"))) return 0;
    ok = fprintf(f, "%s\n", args) > 0;
    if (fclose(f)) ok = 0;
    if (ok) { unlink(p); ok = !rename(tmp, p); }
    if (!ok) unlink(tmp);
    return ok;
}

/* How a game uses Steam's steam_api.dll: STEAM_API_NONE when it doesn't ship one,
 * STEAM_API_OPTIONAL when it ships one but the .exe doesn't import it (it may load
 * it itself and carry on without it), STEAM_API_REQUIRED when the .exe imports it,
 * so Windows won't start it without the Steam client. Remembered per file, since
 * the game page asks every second. */
enum { STEAM_API_NONE, STEAM_API_OPTIONAL, STEAM_API_REQUIRED };
static int steam_api_use(const char *exe)
{
    static char last[512];
    static struct stat last_st;
    static int last_r;
    char dir[600], p[640];
    char *slash;
    struct stat st;
    int ships, imp;
    if (stat(exe, &st)) return STEAM_API_NONE;
    if (!strcmp(last, exe) && st.st_size == last_st.st_size && st.st_mtime == last_st.st_mtime) return last_r;
    snprintf(dir, sizeof(dir), "%s", exe);
    if (!(slash = strrchr(dir, '/'))) return STEAM_API_NONE;
    *slash = 0;
    snprintf(p, sizeof(p), "%s/steam_api.dll", dir);
    ships = is_file(p);
    snprintf(p, sizeof(p), "%s/steam_api64.dll", dir);
    ships = ships || is_file(p);
    imp = pe_imports_steam_api(exe);
    snprintf(last, sizeof(last), "%s", exe);
    last_st = st;
    /* An .exe that can't be read is judged by the DLL alone, as before. */
    last_r = imp > 0 ? STEAM_API_REQUIRED : ships ? STEAM_API_OPTIONAL : STEAM_API_NONE;
    return last_r;
}

static int full_memory(void)
{
    AppletType t = appletGetAppletType();
    return t == AppletType_Application || t == AppletType_SystemApplication;
}

/* Exe files in the game folder, up to two folders deep, for picking what to start. */
#define MAX_EXES 48
static char exes[MAX_EXES][512];
static int exe_count;
static void find_exes(const char *dir, int depth)
{
    DIR *d;
    struct dirent *e;
    if (depth > 2 || exe_count >= MAX_EXES || !(d = opendir(dir))) return;
    while ((e = readdir(d)) && exe_count < MAX_EXES) {
        char p[512];
        struct stat st;
        size_t n = strlen(e->d_name);
        if (e->d_name[0] == '.' || snprintf(p, sizeof(p), "%s/%s", dir, e->d_name) >= (int)sizeof(p) || lstat(p, &st)) continue;
        if (S_ISDIR(st.st_mode)) find_exes(p, depth + 1);
        else if (S_ISREG(st.st_mode) && n > 4 && !strcasecmp(e->d_name + n - 4, ".exe"))
            snprintf(exes[exe_count++], sizeof(exes[0]), "%s", p);
    }
    closedir(d);
}

/* Which Autorun is on the card (autorun_env.h); the speed presets follow it. */
static char autorun_name[64];
static int autorun_kind_get(void)
{
    /* looked up at most every two seconds: screens ask for it every frame */
    static int kind = AUTORUN_NONE, known;
    static Uint32 at;
    Uint32 now = SDL_GetTicks();
    if (known && (Sint32)(now - at) < 2000) return kind;
    kind = autorun_build(RUNTIME, "sdmc:/switch/SteamNX/autorun-build.txt", autorun_name, sizeof(autorun_name));
    perf_set_box64_only(kind == AUTORUN_BOX64);
    /* its WoW64 builds (nx-wow64-...) run 32-bit Windows programs only, so
     * games are downloaded in their 32-bit version where they have one; so
     * too while no Autorun is on the card yet, as its release that SteamNX
     * installs is such a build. Only a build that names itself 64-bit
     * (nx-amd64-...) gets the 64-bit version, as Steam gives it. */
    steam_app_prefer32(strncmp(autorun_name, "nx-amd64-", 9) != 0);
    known = 1;
    at = now;
    return kind;
}

/* The address space this process has. Autorun's runtime, loaded into this
 * same process after SteamNX closes, gets the same one. */
static int address_bits(void)
{
#ifdef __SWITCH__
    u64 base = 0, size = 0, limit;
    if (R_FAILED(svcGetInfo(&base, InfoType_AslrRegionAddress, CUR_PROCESS_HANDLE, 0)) ||
        R_FAILED(svcGetInfo(&size, InfoType_AslrRegionSize, CUR_PROCESS_HANDLE, 0))) return 0;
    limit = base + size;
    return limit <= 0x100000000ull ? 32 : limit <= 0x1000000000ull ? 36 : 39;
#else
    return 36; /* the desktop preview pretends to be a usual Homebrew Menu start */
#endif
}

/* Autorun's 32-bit forwarder, as its Settings named it (launcher.txt beside the
 * runtime), when the console still has that application. 0 when there is none. */
static u64 forwarder32(char *name, size_t cap)
{
    char text[8192], v[64];
    size_t n;
    u64 id;
    FILE *f = fopen(ROOT "/launcher.txt", "rb");
    if (cap) name[0] = 0;
    if (!f) return 0;
    n = fread(text, 1, sizeof(text) - 1, f);
    fclose(f);
    text[n] = 0;
    if (!perf_kv_get(text, "forwarder-32bit", v, sizeof(v)) || !(id = strtoull(v, NULL, 16))) return 0;
    if (cap && (!perf_kv_get(text, "forwarder-32bit-name", name, cap) || !name[0])) snprintf(name, cap, "%016llX", (unsigned long long)id);
#ifdef __SWITCH__
    {
        NsApplicationRecord rec[64];
        s32 offset = 0, got = 0;
        int found = 0, i;
        if (R_FAILED(nsInitialize())) return 0;
        do {
            got = 0;
            if (R_FAILED(nsListApplicationRecord(rec, 64, offset, &got))) break;
            for (i = 0; i < got && !found; ++i) found = rec[i].application_id == id;
            offset += got;
        } while (!found && got == 64 && offset < 4096);
        nsExit();
        return found ? id : 0;
    }
#else
    return 0;
#endif
}

/* Checks a game's program before Play. Fills title and msg, and returns
 * 0 when nothing stands in the way, 1 when it can't start in this address
 * space and a 32-bit forwarder could start it (*fwd), 2 when it can't and
 * there is no forwarder, 3 when Steam's copy protection wraps it. */
/* An anti-cheat that ships with the game's files, in the folder of the program
 * or the one above it; its name, or NULL. Only looked for, never touched. */
static const char *anticheat_files(const char *exe)
{
    static const char *const names[][2] = {
        {"EasyAntiCheat", "Easy Anti-Cheat"}, {"EasyAntiCheat_EOS", "Easy Anti-Cheat"}, {"start_protected_game.exe", "Easy Anti-Cheat"},
        {"BattlEye", "BattlEye"}, {"BEService.exe", "BattlEye"}, {"XignCode", "XIGNCODE3"}, {"GameGuard", "nProtect GameGuard"},
    };
    char dir[512], probe[640];
    struct stat st;
    int up, i;
    snprintf(dir, sizeof(dir), "%s", exe);
    for (up = 0; up < 2; ++up) {
        char *slash = strrchr(dir, '/');
        if (!slash || slash == dir) return NULL;
        *slash = 0;
        for (i = 0; i < (int)(sizeof(names) / sizeof(names[0])); ++i) {
            if (snprintf(probe, sizeof(probe), "%s/%s", dir, names[i][0]) >= (int)sizeof(probe)) continue;
            if (!stat(probe, &st)) return names[i][1];
        }
    }
    return NULL;
}

static int play_problem(const char *exe, const char *game_name, char *title, size_t tcap, char *msg, size_t mcap, u64 *fwd)
{
    struct pe_info pi;
    int bits = address_bits(), low, set;
    char fname[96];
    const char *drm = "";
    *fwd = 0;
    if (!pe_info_read(exe, &pi)) return 0;
    set = perf_address_space(exe);
    low = set >= 0 ? set : pi.needs_low;
    if (pi.steam_wrapped) drm = " This program is also wrapped by Steam's own copy protection, so it probably needs Steam running and would still close.";
    steplog("launch: program base 0x%llx, %s, entry in %s, %d-bit address space%s", pi.image_base,
            pi.needs_low ? "can't be moved" : "can be moved", pi.entry_section[0] ? pi.entry_section : "no section", bits,
            pi.steam_wrapped ? ", wrapped by Steam" : "");
    if (pi.machine == 64 && (autorun_kind_get(), !strncmp(autorun_name, "nx-wow64-", 9))) {
        snprintf(title, tcap, "Autorun here runs 32-bit games only");
        snprintf(msg, mcap, "This copy of %s is its 64-bit version, and the Autorun on this Switch (%s) starts 32-bit Windows programs only. "
                 "If the game also has a 32-bit version, uninstall it and install it again: SteamNX now downloads the 32-bit one for this Autorun.",
                 game_name, autorun_name);
        return 2;
    }
    if (low && bits && bits != 32) {
        if ((*fwd = forwarder32(fname, sizeof(fname)))) {
            snprintf(title, tcap, "Start through the 32-bit forwarder?");
            snprintf(msg, mcap, "%s's program has to load at a fixed place in the low 4 GB of memory, which Autorun here (%d-bit) can't give it. "
                     "Your %s can. SteamNX closes, and the console opens the forwarder, which starts the game.%s", game_name, bits, fname, drm);
            return 1;
        }
        snprintf(title, tcap, "Needs Autorun's 32-bit forwarder");
        snprintf(msg, mcap, "%s's program has to load at a fixed place in the low 4 GB of memory, and Autorun here (%d-bit) starts above it, so it would close at once. "
                 "In Autorun's Settings, Make a 32-bit forwarder starts Autorun where it fits. Autorun warns that it installs as an application, "
                 "and consoles have been banned for homebrew in that list: use emuMMC only.%s", game_name, bits, drm);
        return 2;
    }
    {
        const char *ac = anticheat_files(exe);
        if (ac) {
            snprintf(title, tcap, "Uses %s", ac);
            snprintf(msg, mcap, "%s comes with %s, which checks for a real Windows PC and usually needs the Steam client, so it will probably refuse to start here. "
                     "SteamNX doesn't get around it. Try anyway?", game_name, ac);
            return 3;
        }
    }
    if (pi.steam_wrapped) {
        snprintf(title, tcap, "This game needs Steam");
        snprintf(msg, mcap, "%s's program is wrapped by Steam's own copy protection, which starts only with the Steam client running. "
                 "The Steam client can't run here, so the game will probably close at once. Try anyway?", game_name);
        return 3;
    }
    return 0;
}

/* For the Crash logs screen: which game went to Autorun, and how its own log
 * looked just before, so a log the start never touched is told apart. */
static void note_played(const char *exe)
{
    static const char *const tails[] = {"", "_verbose", "_profiler", "_verbose_profiler"};
    char base[128], p[600];
    long long mtime = -1, size = -1;
    struct stat st;
    size_t i;
    FILE *f;
    if (autorun_log_name(exe, base, sizeof(base)))
        for (i = 0; i < sizeof(tails) / sizeof(tails[0]); ++i)
            if ((size_t)snprintf(p, sizeof(p), ROOT "/logs/%s%s.log", base, tails[i]) < sizeof(p) && !stat(p, &st) &&
                S_ISREG(st.st_mode) && (long long)st.st_mtime > mtime) {
                mtime = (long long)st.st_mtime;
                size = (long long)st.st_size;
            }
    if ((f = fopen("sdmc:/switch/SteamNX/last-played.txt", "w"))) {
        fprintf(f, "exe=%s\nlog-mtime=%lld\nlog-size=%lld\n", exe, mtime, size);
        fclose(f);
    }
}

/* Hands the game to Autorun. Returns 1 when this app should now exit. */
static int launch(const char *exe, char *why, size_t whylen)
{
    char argv[1024];
    if (!is_file(RUNTIME)) {
        snprintf(why, whylen, "Autorun isn't installed yet. Install it from the Autorun screen.");
        return 0;
    }
    if (strncmp(exe, DRIVE_C, strlen(DRIVE_C)) || strchr(exe, '"') || strlen(exe) > 480 || !is_file(exe)) {
        snprintf(why, whylen, "The game's program file is missing or in an unsupported place.");
        return 0;
    }
    if (!envHasNextLoad()) {
        snprintf(why, whylen, "This loader can't start another program. Open the app from the Homebrew Menu.");
        return 0;
    }
    if (snprintf(argv, sizeof(argv), "%s \"%s\"", RUNTIME, exe) >= (int)sizeof(argv) ||
        R_FAILED(envSetNextLoad(RUNTIME, argv))) {
        snprintf(why, whylen, "Couldn't hand the game to Autorun.");
        return 0;
    }
    note_played(exe);
    return 1;
}

/* The game goes to Autorun's run-next.txt, which Autorun started from its
 * 32-bit forwarder picks up (as its own launcher does). */
static int forwarder_handover(const char *exe, char *why, size_t whylen)
{
    FILE *f;
    if (!is_file(RUNTIME)) { snprintf(why, whylen, "Autorun isn't installed yet. Install it from the Autorun screen."); return 0; }
    if (strncmp(exe, DRIVE_C, strlen(DRIVE_C)) || strchr(exe, '\n') || strlen(exe) > 480 || !is_file(exe)) {
        snprintf(why, whylen, "The game's program file is missing or in an unsupported place.");
        return 0;
    }
    if (!full_memory()) { snprintf(why, whylen, "Start SteamNX by holding R on a game to open the forwarder from here."); return 0; }
    if (!(f = fopen(ROOT "/run-next.txt", "w")) || fprintf(f, "%s\n", exe) < 0 || fclose(f)) {
        if (f) remove(ROOT "/run-next.txt");
        snprintf(why, whylen, "Couldn't write Autorun's run-next.txt.");
        return 0;
    }
    note_played(exe);
    steplog("launch: handing over to Autorun's 32-bit forwarder");
    return 1;
}

/* Quake III through Q3ArenaNX, a Switch build of the ioquake3 engine, on the
 * Steam copy's own baseq3 files; its settings and saves go to their own
 * folder. Undertale and Deltarune through Butterscotch, an open GameMaker
 * runner, on the game's own data.win; its saves go where the Windows game
 * keeps them. Neither a SteamNX update nor a verify touches either. */
#define ENGINE_DIR "sdmc:/switch/SteamNX/engines"
#define Q3ENGINE_HOME "sdmc:/switch/SteamNX/q3arenanx"
#define BS_SAVES ROOT "/drive_c/users/steamuser/AppData/Local"
#define BS_LOGS "sdmc:/switch/SteamNX/butterscotch"
#define UNDERTALE_APP 391540u
#define DELTARUNE_APP 1671210u

/* The engines SteamNX carries in its RomFS (see NOTICE.md), each started on
 * the Steam copy's own files in place of Autorun. */
enum { ENG_NONE, ENG_Q3, ENG_BS };
static const struct engine {
    const char *name, *file, *chip, *about;
    uint32_t apps[2];
    const char *saves[2]; /* GameMaker's save folder name, per app */
} engines[] = {
    [ENG_Q3] = {"Q3ArenaNX", "Q3ArenaNX.nro", "Starts with Q3ArenaNX",
                "Starts with Q3ArenaNX, a Switch build of the Quake III engine, on this game's own files.", {QUAKE3_APP, 0}, {NULL, NULL}},
    [ENG_BS] = {"Butterscotch", "Butterscotch.nro", "Starts with Butterscotch",
                "Starts with Butterscotch, an open GameMaker runner for the Switch, on this game's own files. Fan-made.",
                {UNDERTALE_APP, DELTARUNE_APP}, {"UNDERTALE", "DELTARUNE"}},
};

static int engine_of(uint32_t app)
{
    int e, i;
    for (e = ENG_Q3; e <= ENG_BS; ++e)
        for (i = 0; i < 2; ++i) if (app && engines[e].apps[i] == app) return e;
    return ENG_NONE;
}

/* The engine is on the card as SteamNX carries it: copied there when it is
 * missing or differs. 1 when it is ready, 0 with a reason. */
static int engine_ready(int e, char *why, size_t whylen)
{
#ifdef __SWITCH__
    FILE *a = NULL, *b = NULL;
    static unsigned char x[65536], y[65536];
    char from[96], to[128], tmp[136];
    int same = 1, ok = 0, mounted = R_SUCCEEDED(romfsInit());
    size_t n, m;
    snprintf(from, sizeof(from), "romfs:/engines/%s", engines[e].file);
    snprintf(to, sizeof(to), ENGINE_DIR "/%s", engines[e].file);
    snprintf(tmp, sizeof(tmp), "%s.new", to);
    if (!mounted || !(a = fopen(from, "rb"))) {
        snprintf(why, whylen, "This SteamNX doesn't carry %s.", engines[e].name);
        if (mounted) romfsExit();
        return 0;
    }
    if ((b = fopen(to, "rb"))) {
        do {
            n = fread(x, 1, sizeof(x), a);
            m = fread(y, 1, sizeof(y), b);
            same = n == m && !memcmp(x, y, n);
        } while (same && n);
        fclose(b);
    } else same = 0;
    if (same) ok = 1;
    else {
        mkdir("sdmc:/switch/SteamNX", 0777);
        mkdir(ENGINE_DIR, 0777);
        rewind(a);
        if ((b = fopen(tmp, "wb"))) {
            ok = 1;
            while (ok && (n = fread(x, 1, sizeof(x), a)) > 0) ok = fwrite(x, 1, n, b) == n;
            ok = !ferror(a) && !fclose(b) && ok;
            if (ok) { remove(to); ok = !rename(tmp, to); }
            if (!ok) remove(tmp);
        }
        if (!ok) snprintf(why, whylen, "Couldn't copy %s to the SD card.", engines[e].name);
        else steplog("launch: %s copied to the SD card", engines[e].name);
    }
    fclose(a);
    romfsExit();
    return ok;
#else
    snprintf(why, whylen, "The desktop preview has no %s.", engines[e].name);
    return 0;
#endif
}
/* The engine that starts this game, if SteamNX carries it; ENG_NONE if not. */
static int engine_carried(uint32_t app)
{
    int e = engine_of(app);
#ifdef __SWITCH__
    char p[96];
    int there = 0;
    if (!e) return ENG_NONE;
    snprintf(p, sizeof(p), "romfs:/engines/%s", engines[e].file);
    if (R_SUCCEEDED(romfsInit())) { there = is_file(p); romfsExit(); }
    return there ? e : ENG_NONE;
#else
    (void)e;
    return ENG_NONE;
#endif
}

static int argv_safe(const char *s) { return !strchr(s, '"'); }

/* Hands the game's files to its engine. 1 when this app should now exit. */
static int engine_launch(int e, uint32_t app, const char *exe, char *why, size_t whylen)
{
    char dir[512], p[600], argv[1600], nro[128], extra[160] = "";
    const char *slash = strrchr(exe, '/');
    FILE *f;
    int i;
    if (!slash || (size_t)(slash - exe) >= sizeof(dir) || !argv_safe(exe)) { snprintf(why, whylen, "The game's folder is in an unsupported place."); return 0; }
    memcpy(dir, exe, (size_t)(slash - exe));
    dir[slash - exe] = 0;
    if (e == ENG_BS) {
        /* GameMaker's data.win is in the game's own folder, next to its
         * program: the chapter selector's, for Deltarune */
        char top[512];
        if (steam_storage_directory(ROOT, app, top) && argv_safe(top)) {
            snprintf(p, sizeof(p), "%s/data.win", top);
            if (is_file(p)) snprintf(dir, sizeof(dir), "%s", top);
        }
        snprintf(p, sizeof(p), "%s/data.win", dir);
        if (!is_file(p)) { snprintf(why, whylen, "The game's data.win isn't in its folder. Verify the game in Properties."); return 0; }
    } else {
        snprintf(p, sizeof(p), "%s/baseq3/pak0.pk3", dir);
        if (!is_file(p)) { snprintf(why, whylen, "Quake III's baseq3/pak0.pk3 isn't in the game's folder. Verify the game in Properties."); return 0; }
    }
    if (!full_memory()) { snprintf(why, whylen, "%s needs full memory: start SteamNX by holding R on a game.", engines[e].name); return 0; }
    if (!envHasNextLoad()) { snprintf(why, whylen, "This loader can't start another program. Open the app from the Homebrew Menu."); return 0; }
    if (!engine_ready(e, why, whylen)) return 0;
    snprintf(nro, sizeof(nro), ENGINE_DIR "/%s", engines[e].file);
    if (e == ENG_BS) {
        /* saves where the Windows game keeps them (%LOCALAPPDATA%\<name>), so
         * Steam Cloud and a later start through Autorun find the same ones */
        char saves[600];
        const char *name = engines[e].saves[engines[e].apps[1] == app];
        snprintf(saves, sizeof(saves), BS_SAVES "/%s", name);
        mkdir(ROOT "/drive_c", 0777); mkdir(ROOT "/drive_c/users", 0777); mkdir(ROOT "/drive_c/users/steamuser", 0777);
        mkdir(ROOT "/drive_c/users/steamuser/AppData", 0777); mkdir(BS_SAVES, 0777); mkdir(saves, 0777);
        mkdir("sdmc:/switch/SteamNX", 0777); mkdir(BS_LOGS, 0777);
        snprintf(extra, sizeof(extra), BS_LOGS "/%u-log.txt", (unsigned)app);
        i = snprintf(argv, sizeof(argv), "\"%s\" \"%s\" \"%s\" \"%s\"", nro, p, saves, extra);
    } else {
        mkdir(Q3ENGINE_HOME, 0777);
        snprintf(extra, sizeof(extra), Q3ENGINE_HOME "/baseq3/qconsole.log");
        /* ioquake3 joins its arguments, quoting the ones with spaces */
        i = snprintf(argv, sizeof(argv), "\"%s\" +set fs_basepath \"%s\" +set fs_homepath \"%s\" +set logfile 2", nro, dir, Q3ENGINE_HOME);
    }
    if (i < 0 || (size_t)i >= sizeof(argv) || R_FAILED(envSetNextLoad(nro, argv))) {
        snprintf(why, whylen, "Couldn't hand the game to %s.", engines[e].name);
        return 0;
    }
    if ((f = fopen("sdmc:/switch/SteamNX/last-played.txt", "w"))) {
        fprintf(f, "exe=%s\nengine=%s\nengine-log=%s\n", exe, engines[e].name, extra);
        fclose(f);
    }
    steplog("launch: handing over to %s", engines[e].name);
    return 1;
}

/* Starts a fan-made port (ports.c) on the game's own files. 1 when this app
 * should now exit. */
static int port_launch(const struct port *pt, uint32_t app, const char *exe, const char *nro, char *why, size_t whylen)
{
    char gdir[512] = "", args[1600];
    FILE *f;
    if (!steam_storage_directory(ROOT, app, gdir)) { snprintf(why, whylen, "The game isn't installed."); return 0; }
    if (!port_file_ok(pt, nro)) { snprintf(why, whylen, "%s isn't on the SD card.", pt->name); return 0; }
    if (!full_memory()) { snprintf(why, whylen, "%s needs full memory: start SteamNX by holding R on a game.", pt->name); return 0; }
    if (!envHasNextLoad()) { snprintf(why, whylen, "This loader can't start another program. Open the app from the Homebrew Menu."); return 0; }
    if (!port_prepare(pt, gdir, nro, ROOT, args, sizeof(args), why, whylen)) {
        if (!why[0]) snprintf(why, whylen, "Couldn't get %s ready.", pt->name);
        return 0;
    }
#ifdef __SWITCH__
    if (R_FAILED(envSetNextLoad(nro, args))) { snprintf(why, whylen, "Couldn't hand the game to %s.", pt->name); return 0; }
#else
    snprintf(why, whylen, "The desktop preview doesn't start %s.", pt->name);
    return 0;
#endif
    if ((f = fopen("sdmc:/switch/SteamNX/last-played.txt", "w"))) {
        fprintf(f, "exe=%s\nport=%s\nport-file=%s\n", exe, pt->name, nro);
        fclose(f);
    }
    steplog("launch: handing over to the fan-made port %s", pt->name);
    return 1;
}

/* Verify and update. Steam's engine resumes a download from files already in
 * its staging folder, checking each one (size and SHA-1) against the current
 * manifests and fetching only what is missing, damaged or changed. So the
 * installed folder goes back into staging and is installed again. The game
 * can't be played until that finishes; it resumes like any paused download. */
static int verify_game(struct steam_provider *p, uint32_t app, char *why, size_t whylen)
{
    char final[512], stage[512], record[512];
    struct stat st;
    if (!steam_storage_directory(ROOT, app, final)) { snprintf(why, whylen, "The game isn't installed."); return 0; }
    snprintf(stage, sizeof(stage), ROOT "/steam/staging/%u", app);
    snprintf(record, sizeof(record), ROOT "/steam/installed/%u.path", app);
    if (!lstat(stage, &st)) { snprintf(why, whylen, "A partial download of this game is already on the SD card."); return 0; }
    mkdir(ROOT "/steam", 0777);
    if (mkdir(ROOT "/steam/staging", 0777) && errno != EEXIST) { snprintf(why, whylen, "SD card error."); return 0; }
    if (rename(final, stage)) { snprintf(why, whylen, "Couldn't move the game for checking (SD error %d).", errno); return 0; }
    if (unlink(record) && errno != ENOENT) {
        rename(stage, final);
        snprintf(why, whylen, "SD card error.");
        return 0;
    }
    steam_provider_forget_install(p, app);
    if (!steam_provider_install(p, app)) {
        snprintf(why, whylen, "The check is ready. Press A on the game to start it.");
        return 0;
    }
    return 1;
}

/* ---------- the library, split into installed and not installed ---------- */
static struct steam_game *lib;
static size_t lib_n, lib_cap, *tab_list[2], tab_n[2];
static unsigned int lib_gen;
static int lib_ok;
static char lib_search[64];

static int contains(const char *hay, const char *needle)
{
    size_t i, j, n = strlen(needle);
    if (!n) return 1;
    for (i = 0; hay[i]; ++i) {
        for (j = 0; j < n && hay[i + j]; ++j)
            if (tolower((unsigned char)hay[i + j]) != tolower((unsigned char)needle[j])) break;
        if (j == n) return 1;
    }
    return 0;
}

/* Every game's cover, installed games first, prepared in the background. */
static unsigned prefetch_gen;
static int prefetch_any;
static void prefetch_library(unsigned generation)
{
    uint32_t *apps = lib_n ? malloc(lib_n * sizeof(*apps)) : NULL;
    char (*icons)[41] = lib_n ? malloc(lib_n * sizeof(*icons)) : NULL;
    size_t i, n = 0;
    int pass;
    prefetch_gen = generation;
    prefetch_any = 1;
    if (lib_n && (!apps || !icons)) { free(apps); free(icons); return; }
    for (pass = 0; pass < 2; ++pass)
        for (i = 0; i < lib_n; ++i)
            if ((lib[i].installed == 1) == !pass) {
                apps[n] = lib[i].app_id;
                snprintf(icons[n++], sizeof(icons[0]), "%s", lib[i].icon_hash);
            }
    covers_prefetch(apps, (const char (*)[41])icons, n);
    free(apps);
    free(icons);
}

/* Copies the library when Steam's copy changes. Returns 1 if it did. */
static int library_sync(struct steam_provider *p, const struct steam_library_view *lv, const char *search)
{
    size_t off = 0, total = 0, n, i;
    if (lib_ok && lv->generation == lib_gen && !strcmp(search, lib_search)) return 0;
    lib_n = 0;
    for (;;) {
        if (lib_cap - lib_n < 128) {
            size_t cap = lib_cap ? lib_cap * 2 : 512;
            struct steam_game *g;
            size_t *a, *b;
            if (cap > 65536 || !(g = realloc(lib, cap * sizeof(*g)))) break;
            lib = g;
            if (!(a = realloc(tab_list[0], cap * sizeof(*a)))) break;
            tab_list[0] = a;
            if (!(b = realloc(tab_list[1], cap * sizeof(*b)))) break;
            tab_list[1] = b;
            lib_cap = cap;
        }
        n = steam_provider_library_page(p, "", off, lib + lib_n, 128, &total);
        lib_n += n;
        off += n;
        if (!n || off >= total) break;
    }
    tab_n[0] = tab_n[1] = 0;
    for (i = 0; i < lib_n; ++i) {
        int t = lib[i].installed == 1 ? 0 : 1;
        if (search[0] && !contains(lib[i].name, search)) continue;
        tab_list[t][tab_n[t]++] = i;
    }
    lib_gen = lv->generation;
    lib_ok = 1;
    snprintf(lib_search, sizeof(lib_search), "%s", search);
    return 1;
}

static const struct steam_game *find_game(uint32_t app)
{
    size_t i;
    for (i = 0; i < lib_n; ++i)
        if (lib[i].app_id == app) return lib + i;
    return NULL;
}

/* ---------- Switch status: clock, Wi-Fi, battery ---------- */
static struct { Uint32 at; u32 battery; int wifi, online, psm, nifm; } sys;

static void sys_poll(Uint32 now)
{
    NifmInternetConnectionType type;
    NifmInternetConnectionStatus status;
    u32 strength = 0, battery = 0;
    if (sys.at && now - sys.at < 2000) return;
    sys.at = now | 1;
    sys.battery = sys.psm && R_SUCCEEDED(psmGetBatteryChargePercentage(&battery)) ? battery : 0;
    if (sys.nifm && R_SUCCEEDED(nifmGetInternetConnectionStatus(&type, &strength, &status))) {
        sys.online = status == NifmInternetConnectionStatus_Connected;
        sys.wifi = (int)strength;
    } else {
        sys.online = 0;
        sys.wifi = 0;
    }
}

/* ---------- pieces of the screens ---------- */
static SDL_Rect clip_push(int x, int y, int w, int h)
{
    SDL_Rect old = {0, 0, 0, 0}, want = {x, y, w, h}, both;
    if (SDL_RenderIsClipEnabled(ren)) SDL_RenderGetClipRect(ren, &old);
    if (old.w && old.h) {
        if (!SDL_IntersectRect(&old, &want, &both)) both = (SDL_Rect){x, y, 0, 0};
    } else both = want;
    if (!both.w || !both.h) both = (SDL_Rect){-10, -10, 1, 1};
    SDL_RenderSetClipRect(ren, &both);
    return old;
}
static void clip_pop(SDL_Rect old) { SDL_RenderSetClipRect(ren, old.w && old.h ? &old : NULL); }

static int pct(const struct steam_download_view *dl) { return dl->total ? (int)(dl->downloaded * 100 / dl->total) : 0; }

static void pill_text(int x, int y, const char *s, SDL_Color dot)
{
    int w = text_width(f_tiny, s) + 34;
    rrect(x, y, w, 24, 12, (SDL_Color){0, 0, 0, 175});
    rrect(x + 9, y + 8, 8, 8, 4, dot);
    text(f_tiny, x + 23, y + 12 - TTF_FontHeight(f_tiny) / 2, C_TEXT, AL_LEFT, 0, "%s", s);
}

/* One game's cover, or a coloured card with its name when Steam has no art. */
static void tile(const struct steam_game *g, int x, int y, int w, int h, int badges, const struct steam_download_view *dl)
{
    const struct cover *c = covers_get(g->app_id);
    int r = w / 11;
    SDL_Rect old = clip_push(x, y, w, h);
    if (c && c->kind != COVER_NONE && c->tile) {
        SDL_Rect d = {x, y, w, h};
        SDL_RenderCopy(ren, c->tile, NULL, &d);
        if (c->kind == COVER_ICON) /* a header picture already shows the name */
            text_wrap(f_tile, x + w / 2, y + h * 64 / 100, C_TEXT, w - 20, "%s", g->name);
    } else {
        rrect(x, y, w, h, r, app_color(g->app_id, 1));
        text_wrap(f_tile, x + w / 2, y + h * 36 / 100, C_TEXT, w - 20, "%s", g->name);
    }
    if (badges) {
        int active = dl->app_id == g->app_id && steam_download_active(dl->state);
        int paused = g->installed == 2 || (dl->app_id == g->app_id && (dl->state == STEAM_DOWNLOAD_CANCELLED || dl->state == STEAM_DOWNLOAD_ERROR));
        if (active) {
            rrect(x + 8, y + h - 36, w - 16, 28, 14, (SDL_Color){0, 0, 0, 190});
            progress(x + 18, y + h - 25, w - 72, 6, dl->total ? (double)dl->downloaded / dl->total : 0, C_ACCENT);
            text(f_tiny, x + w - 16, y + h - 22 - TTF_FontHeight(f_tiny) / 2 + 2, C_TEXT, AL_RIGHT, 0, "%d%%", pct(dl));
        } else if (g->installed == 1) pill_text(x + 8, y + h - 32, "Installed", C_GOOD);
        else if (paused) pill_text(x + 8, y + h - 32, "Paused", C_WARN);
        if (g->shared) pill_text(x + 8, y + 8, "Family", C_DIM);
    }
    clip_pop(old);
}

/* The chosen game's cover, softly enlarged behind everything. */
static void backdrop(uint32_t app, int strength)
{
    static uint32_t last;
    static Uint32 since;
    const struct cover *c = app ? covers_get(app) : NULL;
    Uint32 now = SDL_GetTicks();
    double k;
    if (app != last) { last = app; since = now; }
    k = (now - since) / 260.0;
    if (k > 1) k = 1;
    fill(0, 0, SW, SH, C_BG);
    if (c && c->backdrop) copy_cover(c->backdrop, -60, -60, SW + 120, SH + 120, (int)(strength * k));
    else if (app) fill(0, 0, SW, SH, with_alpha(app_color(app, 0), (int)(strength * k * 0.8)));
    fill(0, 0, SW, SH, (SDL_Color){14, 20, 27, 150});
    ramp(0, SH - 320, SW, 320, (SDL_Color){14, 20, 27, 235}, 1, 0);
}

/* The loading screen after Play. frac follows real steps (cloud saves,
 * file checks, closing SteamNX), never a timer. */
static void launch_screen(const struct steam_game *g, uint32_t app, const char *step, double frac, const char *note)
{
    int pct;
    if (frac < 0) frac = 0;
    if (frac > 1) frac = 1;
    pct = (int)(frac * 100 + 0.5);
    backdrop(app, 230);
    fill(0, 0, SW, SH, (SDL_Color){0, 0, 0, 90});
    if (g) {
        shadow(110, 120, 300, 450, 18, 160);
        tile(g, 110, 120, 300, 450, 0, NULL);
        text_wrap(f_title, 470, 170, C_TEXT, 700, "%s", g->name);
    }
    text(f_mid, 470, 400, C_TEXT, AL_LEFT, 600, "%s", step);
    text(f_mid, 1170, 400, C_TEXT, AL_RIGHT, 0, "%d%%", pct);
    rrect(470, 440, 700, 14, 7, (SDL_Color){255, 255, 255, 40});
    if (pct) rrect(470, 440, 700 * pct / 100 < 14 ? 14 : 700 * pct / 100, 14, 7, C_ACCENT);
    if (note && note[0]) text_wrap(f_small, 470, 478, C_DIM, 700, "%s", note);
}

/* The bar along the top: the menu button and the page's name on the left,
 * the time, Wi-Fi and battery on the right, like a handheld's own menus. */
static void top_bar(const char *title, int menu, const char *dl_name, const struct steam_download_view *dl)
{
    time_t t = time(NULL);
    struct tm *tm = localtime(&t);
    int x = 40, i;
    ramp(0, 0, SW, 110, (SDL_Color){0, 0, 0, 150}, 1, 1);
    if (menu) {
        /* three lines: the menu, opened with - */
        rrect(40, 22, 40, 34, 10, (SDL_Color){255, 255, 255, 26});
        for (i = 0; i < 3; ++i) rrect(50, 29 + i * 8, 20, 4, 2, C_TEXT);
        hit(H_MENU, 34, 16, 52, 46);
        x = 96;
    }
    x += text(f_mid, x, 39 - TTF_FontHeight(f_mid) / 2, C_TEXT, AL_LEFT, 360, "%s", title);
    if (!strcmp(title, "SteamNX")) text(f_tiny, x + 10, 33, C_FAINT, AL_LEFT, 0, "unofficial");
    /* battery */
    x = SW - 40 - 34;
    if (sys.psm) {
        int lvl = (int)sys.battery;
        SDL_Color c = lvl <= 15 ? C_BAD : C_TEXT;
        rrect(x, 30, 30, 17, 4, with_alpha(C_TEXT, 220));
        rrect(x + 2, 32, 26, 13, 3, C_DARK);
        rrect(x + 3, 33, 24 * (lvl > 100 ? 100 : lvl) / 100, 11, 2, c);
        rrect(x + 31, 35, 3, 7, 1, with_alpha(C_TEXT, 220));
        x -= 8 + text(f_small, x - 8, 38 - TTF_FontHeight(f_small) / 2, C_TEXT, AL_RIGHT, 0, "%d%%", lvl);
        x -= 24;
    }
    /* Wi-Fi: three bars */
    if (sys.nifm) {
        for (i = 0; i < 3; ++i) {
            int bh = 7 + i * 5;
            rrect(x - 26 + i * 9, 46 - bh, 6, bh, 2, sys.online && sys.wifi > i ? C_TEXT : with_alpha(C_TEXT, 60));
        }
        x -= 44;
    }
    if (tm) text(f_mid, x, 38 - TTF_FontHeight(f_mid) / 2, C_TEXT, AL_RIGHT, 0, "%d:%02d %s",
                 tm->tm_hour % 12 ? tm->tm_hour % 12 : 12, tm->tm_min, tm->tm_hour < 12 ? "AM" : "PM");
    /* the running download, wherever you are */
    if (dl->app_id && steam_download_active(dl->state)) {
        int w = 340, bx = 470;
        rrect(bx, 20, w, 40, 20, (SDL_Color){0, 0, 0, 150});
        text(f_tiny, bx + 20, 26, C_TEXT, AL_LEFT, 250, "%s", dl_name[0] ? dl_name : "Downloading");
        text(f_tiny, bx + w - 20, 26, C_ACCENT, AL_RIGHT, 0, "%d%%", pct(dl));
        progress(bx + 20, 47, w - 40, 5, dl->total ? (double)dl->downloaded / dl->total : 0, C_ACCENT);
    }
}

static int focus_pill(int id, int x, int y, const char *label, int focused, int primary)
{
    int w = text_width(f_bold, label) + 64, h = 56;
    if (focused) {
        double pulse = 0.5 + 0.5 * sin(SDL_GetTicks() / 230.0);
        rrect(x - 8, y - 8, w + 16, h + 16, 36, with_alpha(C_ACCENT, 40 + (int)(50 * pulse)));
        rrect(x - 4, y - 4, w + 8, h + 8, 32, primary == 2 ? C_WHITE : C_ACCENT);
        rrect(x, y, w, h, 28, primary == 2 ? C_PLAY : C_WHITE);
        text(f_bold, x + w / 2, y + h / 2 - TTF_FontHeight(f_bold) / 2, primary == 2 ? C_WHITE : C_DARK, AL_CENTER, 0, "%s", label);
    } else {
        rrect(x, y, w, h, 28, primary == 2 ? C_PLAY : primary ? with_alpha(C_ACCENT, 80) : (SDL_Color){255, 255, 255, 30});
        text(f_bold, x + w / 2, y + h / 2 - TTF_FontHeight(f_bold) / 2, C_TEXT, AL_CENTER, 0, "%s", label);
    }
    hit(id, x, y, w, h);
    return w;
}

static void list_row(int id, int x, int y, int w, const char *label, int focused, const char *tag, SDL_Color tag_color)
{
    int h = 54;
    if (focused) {
        rrect(x - 4, y - 4, w + 8, h + 8, 18, C_ACCENT);
        rrect(x, y, w, h, 14, C_WHITE);
    } else rrect(x, y, w, h, 14, (SDL_Color){255, 255, 255, 22});
    text(f_mid, x + 22, y + h / 2 - TTF_FontHeight(f_mid) / 2, focused ? C_DARK : C_TEXT, AL_LEFT, w - 180, "%s", label);
    if (tag && tag[0]) text(f_small, x + w - 22, y + h / 2 - TTF_FontHeight(f_small) / 2, focused ? C_DARK : tag_color, AL_RIGHT, 0, "%s", tag);
    hit(id, x, y, w, h);
}

static int chip(int x, int y, const char *s, SDL_Color dot)
{
    int w = text_width(f_tiny, s) + 36;
    rrect(x, y, w, 30, 15, (SDL_Color){255, 255, 255, 26});
    rrect(x + 12, y + 11, 8, 8, 4, dot);
    text(f_tiny, x + 26, y + 15 - TTF_FontHeight(f_tiny) / 2, C_TEXT, AL_LEFT, 0, "%s", s);
    return w;
}

static void stat_col(int x, int y, const char *label, const char *value)
{
    text(f_tiny, x, y, C_DIM, AL_LEFT, 0, "%s", label);
    text(f_big, x, y + 22, C_TEXT, AL_LEFT, 240, "%s", value);
}

static void note(int x, int *y, SDL_Color dot, int wrap, const char *s)
{
    rrect(x, *y + 8, 10, 10, 5, dot);
    *y += text_wrap(f_small, x + 22, *y, C_TEXT, wrap - 22, "%s", s) + 8;
}


/* What Steam's store page lists that stops a game here, before a big download. */
static void reqs_notes(uint32_t app, int x, int *y, int wrap)
{
    struct reqs_view r;
    char line[200];
    reqs_get(app, &r);
    if (r.state != REQS_READY) return;
    if (r.ram_mb > 4096) {
        snprintf(line, sizeof(line), "Steam lists %u GB of memory as this game's minimum. The Switch has 4 GB, so it probably won't run.", (r.ram_mb + 512) / 1024);
        note(x, y, C_WARN, wrap, line);
    }
    if (r.anticheat) note(x, y, C_WARN, wrap, "Uses Valve Anti-Cheat, which needs the Steam client. Online play won't work here.");
    if (r.other_account) note(x, y, C_DIM, wrap, "Needs an account with the game's maker, which may need its own launcher.");
    if (r.online && !r.single)
        note(x, y, C_WARN, wrap, "Steam lists online play and no single-player. Online games usually sign in through the Steam client, which can't run here, so it probably won't be playable.");
}

static void toast_draw(const char *s)
{
    int w = text_width(f_small, s) + 56;
    if (w > SW - 160) w = SW - 160;
    shadow(SW / 2 - w / 2, SH - 140, w, 52, 26, 120);
    rrect(SW / 2 - w / 2, SH - 140, w, 52, 26, (SDL_Color){44, 48, 58, 250});
    text(f_small, SW / 2, SH - 114 - TTF_FontHeight(f_small) / 2, C_TEXT, AL_CENTER, w - 40, "%s", s);
}


/* ---------- recently played ----------
 * The games started from this app, newest first, kept in a small text file
 * of app numbers so the home screen can show them after a restart. */
#define MAX_RECENT 12
static uint32_t recent[MAX_RECENT];
static size_t recent_n;

static void recent_load(void)
{
    char line[32];
    FILE *f = fopen(ROOT "/steam/recent.txt", "r");
    recent_n = 0;
    if (!f) return;
    while (recent_n < MAX_RECENT && fgets(line, sizeof(line), f)) {
        char *end;
        unsigned long v = strtoul(line, &end, 10);
        size_t k;
        if (end == line || !v || v > 0xFFFFFFFFul) continue;
        for (k = 0; k < recent_n && recent[k] != v; ++k) {}
        if (k == recent_n) recent[recent_n++] = (uint32_t)v;
    }
    fclose(f);
}

static void recent_add(uint32_t app)
{
    FILE *f;
    size_t k, j;
    for (k = 0; k < recent_n && recent[k] != app; ++k) {}
    if (k == recent_n && recent_n < MAX_RECENT) ++recent_n;
    if (k >= recent_n) k = recent_n - 1;
    for (j = k; j > 0; --j) recent[j] = recent[j - 1];
    recent[0] = app;
    mkdir(ROOT "/steam", 0777);
    if (!(f = fopen(ROOT "/steam/recent.txt.tmp", "w"))) return;
    for (k = 0; k < recent_n; ++k) fprintf(f, "%u\n", (unsigned)recent[k]);
    if (fclose(f) == 0) { unlink(ROOT "/steam/recent.txt"); rename(ROOT "/steam/recent.txt.tmp", ROOT "/steam/recent.txt"); }
    else unlink(ROOT "/steam/recent.txt.tmp");
}

/* "Dec 16" this year, "Dec 16, 2025" before. */
static void news_date(long long when, char out[32])
{
    static const char *const mon[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    time_t t = (time_t)when, now = time(NULL);
    struct tm a, b;
    out[0] = 0;
    if (when <= 0 || !localtime_r(&t, &a) || !localtime_r(&now, &b)) return;
    if (a.tm_year == b.tm_year) snprintf(out, 32, "%s %d", mon[a.tm_mon % 12], a.tm_mday);
    else snprintf(out, 32, "%s %d, %d", mon[a.tm_mon % 12], a.tm_mday, a.tm_year + 1900);
}

/* A news card: the game's cover, where it was posted, the headline and the date. */
static void news_card(int id, const struct news_item *n, const char *game_name, int x, int y, int w, int h, int focused)
{
    struct steam_game g = {0};
    char when[32];
    SDL_Rect old;
    g.app_id = n->app;
    snprintf(g.name, sizeof(g.name), "%s", game_name);
    if (focused) {
        shadow(x, y, w, h, 16, 150);
        rrect(x - 4, y - 4, w + 8, h + 8, 18, C_WHITE);
    }
    rrect(x, y, w, h, 14, focused ? (SDL_Color){44, 56, 70, 255} : C_PANEL);
    tile(&g, x + 14, y + 14, (h - 28) * 2 / 3, h - 28, 0, NULL);
    old = clip_push(x + 14 + (h - 28) * 2 / 3 + 16, y + 12, w - (h - 28) * 2 / 3 - 44, h - 52);
    text(f_tiny, x + 30 + (h - 28) * 2 / 3, y + 14, C_ACCENT, AL_LEFT, w - (h - 28) * 2 / 3 - 46, "%s", game_name[0] ? game_name : n->label);
    text_wrap(f_bold, x + 30 + (h - 28) * 2 / 3, y + 40, C_TEXT, w - (h - 28) * 2 / 3 - 46, "%s", n->title);
    clip_pop(old);
    news_date(n->date, when);
    text(f_tiny, x + 30 + (h - 28) * 2 / 3, y + h - 34, C_FAINT, AL_LEFT, w - (h - 28) * 2 / 3 - 46, "%s%s%s", when, when[0] && n->label[0] ? "  \xC2\xB7  " : "", n->label);
    hit(id, x, y, w, h);
}

/* The menu that slides in from the left, like a handheld's main menu. */
enum menu_item { M_HOME, M_LIBRARY, M_CHAT, M_NEWS, M_AUTORUN, M_UPDATE, M_LOGS, M_LOGOUT, M_EXIT, M_COUNT };
static void menu_icon(int k, int x, int y, SDL_Color c)
{
    switch (k) {
    case M_HOME: /* a house */
        rrect(x + 4, y + 11, 18, 13, 2, c);
        { int i; for (i = 0; i < 9; ++i) fill(x + 13 - i, y + 2 + i, 2 * i + 1, 1, c); }
        fill(x + 11, y + 17, 5, 7, (SDL_Color){30, 38, 48, 255});
        break;
    case M_LIBRARY: /* a grid of games */
        rrect(x + 2, y + 2, 10, 10, 2, c); rrect(x + 15, y + 2, 10, 10, 2, c);
        rrect(x + 2, y + 15, 10, 10, 2, c); rrect(x + 15, y + 15, 10, 10, 2, c);
        break;
    case M_CHAT: /* two people */
        rrect(x + 3, y + 4, 9, 9, 4, c); rrect(x + 1, y + 15, 13, 9, 4, c);
        rrect(x + 15, y + 2, 10, 10, 5, c); rrect(x + 12, y + 14, 16, 11, 5, c);
        break;
    case M_NEWS: /* a page of text */
        rrect(x + 3, y + 2, 21, 23, 3, c);
        fill(x + 7, y + 7, 13, 2, (SDL_Color){30, 38, 48, 255}); fill(x + 7, y + 12, 13, 2, (SDL_Color){30, 38, 48, 255});
        fill(x + 7, y + 17, 9, 2, (SDL_Color){30, 38, 48, 255});
        break;
    case M_AUTORUN: /* a play triangle in a box */
        rrect(x + 2, y + 2, 23, 23, 5, c);
        { int i; for (i = 0; i < 6; ++i) fill(x + 10 + i, y + 8 + i / 2, 1, 11 - i, (SDL_Color){30, 38, 48, 255}); }
        break;
    case M_UPDATE: /* an arrow down onto a line */
        fill(x + 12, y + 2, 4, 13, c);
        { int i; for (i = 0; i < 7; ++i) fill(x + 7 + i, y + 12 + i, 14 - 2 * i, 1, c); }
        rrect(x + 3, y + 21, 22, 4, 2, c);
        break;
    case M_LOGS: /* a page with a down arrow */
        rrect(x + 3, y + 2, 21, 23, 3, c);
        fill(x + 12, y + 6, 3, 9, (SDL_Color){30, 38, 48, 255});
        { int i; for (i = 0; i < 5; ++i) fill(x + 9 + i, y + 13 + i, 9 - 2 * i, 1, (SDL_Color){30, 38, 48, 255}); }
        break;
    case M_LOGOUT: /* a person */
        rrect(x + 9, y + 2, 10, 10, 5, c);
        rrect(x + 4, y + 14, 20, 11, 5, c);
        break;
    default: /* a power symbol */
        rrect(x + 3, y + 4, 21, 21, 10, c);
        rrect(x + 7, y + 8, 13, 13, 6, (SDL_Color){30, 38, 48, 255});
        fill(x + 12, y + 1, 3, 13, c);
        break;
    }
}

static void menu_draw(float open, int sel)
{
    static const char *const label[] = {"Home", "Library", "Friends and chat", "What's new", "Autorun", "Update SteamNX", "Crash logs", "Log out", "Exit"};
    int w = 380, x = (int)(-w + w * open), k;
    hit(H_MENU_CLOSE, 0, 0, SW, SH); /* a tap beside the menu closes it */
    fill(0, 0, SW, SH, (SDL_Color){0, 0, 0, (Uint8)(150 * open)});
    fill(x, 0, w, SH, (SDL_Color){24, 31, 40, 252});
    fill(x + w - 1, 0, 1, SH, (SDL_Color){255, 255, 255, 24});
    text(f_big, x + 36, 34, C_TEXT, AL_LEFT, 0, "SteamNX");
    text(f_tiny, x + 36, 76, C_FAINT, AL_LEFT, 0, "Version " STEAMNX_VERSION " by Modforge, unofficial");
    for (k = 0; k < M_COUNT; ++k) {
        int y = 112 + k * 56 + (k >= M_LOGOUT ? 20 : 0);
        SDL_Color c = k == sel ? C_DARK : C_TEXT;
        if (k == M_LOGOUT) fill(x + 30, y - 16, w - 60, 1, (SDL_Color){255, 255, 255, 24});
        if (k == sel) rrect(x + 18, y, w - 36, 52, 12, C_WHITE);
        menu_icon(k, x + 36, y + 12, k == sel ? C_DARK : C_DIM);
        text(f_mid, x + 84, y + 26 - TTF_FontHeight(f_mid) / 2, c, AL_LEFT, w - 120, "%s", label[k]);
        hit(H_MENU_ITEM + k, x + 18, y, w - 36, 52);
    }
}

/* One post in a game's updates and news: where and when, the headline, and
 * the start of the text. */
static void post_row(int id, const struct news_item *n, int x, int y, int w, int h, int focused)
{
    char when[32], snip[300];
    size_t i, k = 0;
    SDL_Rect old;
    for (i = 0; n->text[i] && k < sizeof(snip) - 4; ++i) snip[k++] = n->text[i] == '\n' ? ' ' : n->text[i];
    if (n->text[i]) {
        while (k && ((unsigned char)snip[k - 1] & 0xC0) == 0x80) --k; /* not in the middle of a letter */
        if (k && ((unsigned char)snip[k - 1] & 0xC0) == 0xC0) --k;
        memcpy(snip + k, "\xE2\x80\xA6", 3);
        k += 3;
    }
    snip[k] = 0;
    if (focused) {
        shadow(x, y, w, h, 16, 150);
        rrect(x - 4, y - 4, w + 8, h + 8, 18, C_WHITE);
    }
    rrect(x, y, w, h, 14, focused ? (SDL_Color){44, 56, 70, 255} : C_PANEL);
    news_date(n->date, when);
    text(f_tiny, x + 24, y + 16, C_ACCENT, AL_LEFT, w / 2, "%s", n->label[0] ? n->label : "News");
    text(f_tiny, x + w - 24, y + 16, C_FAINT, AL_RIGHT, 0, "%s", when);
    text(f_bold, x + 24, y + 40, C_TEXT, AL_LEFT, w - 48, "%s", n->title);
    old = clip_push(x + 24, y + 74, w - 48, h - 86);
    text_wrap(f_small, x + 24, y + 74, C_DIM, w - 48, "%s", snip[0] ? snip : "This post has only pictures or video, which aren't shown here.");
    clip_pop(old);
    hit(id, x, y, w, h);
}

/* The "Library" card at the end of the home shelf. */
static void library_card(int x, int y, int w, int h, size_t count)
{
    rrect(x, y, w, h, w / 11, (SDL_Color){30, 38, 48, 255});
    menu_icon(M_LIBRARY, x + w / 2 - 14, y + h / 2 - 50, C_TEXT);
    text(f_bold, x + w / 2, y + h / 2 - 4, C_TEXT, AL_CENTER, w - 20, "Library");
    text(f_tiny, x + w / 2, y + h / 2 + 28, C_DIM, AL_CENTER, w - 20, "%zu games", count);
}

/* The home shelf: the games last started from this app, or, before any,
 * the installed games and then the rest. Rebuilt every frame because it
 * points into the library, which moves when Steam's copy changes. */
static const struct steam_game *shelf[MAX_RECENT];
static size_t shelf_n;
static int shelf_recent;
static void shelf_build(void)
{
    size_t i;
    shelf_n = 0;
    for (i = 0; i < recent_n && shelf_n < MAX_RECENT; ++i) {
        const struct steam_game *g = find_game(recent[i]);
        if (g) shelf[shelf_n++] = g;
    }
    shelf_recent = shelf_n > 0;
    if (shelf_n) return;
    for (i = 0; i < lib_n && shelf_n < MAX_RECENT; ++i)
        if (lib[i].installed == 1) shelf[shelf_n++] = lib + i;
    for (i = 0; i < lib_n && shelf_n < MAX_RECENT; ++i)
        if (lib[i].installed != 1) shelf[shelf_n++] = lib + i;
}

/* News for a few games, merged and newest first. */
#define FEED_MAX 24
static struct news_item feed[FEED_MAX];
static size_t feed_n;
static enum news_state feed_state;
static void feed_build(const uint32_t *apps, size_t n)
{
    static struct news_item tmp[NEWS_MAX_ITEMS];
    size_t i, k, m, loading = 0, ready = 0;
    feed_n = 0;
    for (i = 0; i < n; ++i) {
        enum news_state st = news_get(apps[i], tmp, NEWS_MAX_ITEMS, &m);
        if (st == NEWS_READY) ++ready;
        else if (st != NEWS_FAILED) ++loading;
        for (k = 0; k < m && k < NEWS_MAX_ITEMS; ++k) {
            size_t pos = 0, last;
            while (pos < feed_n && feed[pos].date >= tmp[k].date) ++pos;
            if (pos >= FEED_MAX) continue;
            last = feed_n < FEED_MAX ? feed_n : FEED_MAX - 1;
            memmove(feed + pos + 1, feed + pos, (last - pos) * sizeof(*feed));
            feed[pos] = tmp[k];
            if (feed_n < FEED_MAX) ++feed_n;
        }
    }
    feed_state = !n ? NEWS_NONE : loading ? NEWS_LOADING : ready ? NEWS_READY : NEWS_FAILED;
}

#define SHELF_W 136
#define SHELF_H 204
#define SHELF_BIG_W 180
#define SHELF_BIG_H 270
#define SHELF_GAP 20
#define SHELF_BOTTOM 386
#define CARD_W 366
#define CARD_H 122
#define CARD_Y 520
#define POSTS_Y 646
#define POST_H 146
#define POST_PITCH 160

/* ---------- app ---------- */
enum screen { S_SIGNIN, S_LIBRARY, S_GAME, S_PROPS, S_EXES, S_CONFIRM, S_AUTORUN, S_HOME, S_NEWS, S_ARTICLE, S_PERF, S_UPDATE, S_OFFLINE, S_CLOUD, S_LOGS, S_LAUNCH, S_CHAT };
enum confirm { C_NONE, C_LOGOUT, C_UNINSTALL, C_DELETE_DL, C_VERIFY, C_INSTALL_LOW, C_LAUNCH_STEAMAPI, C_EXIT_DL, C_FORWARDER32, C_INFO, C_STEAM_DRM, C_INSTALL_64, C_PORT };
enum act { A_PLAY, A_INSTALL, A_RESUME_DL, A_PAUSE, A_RESUME, A_RESTART, A_DELETE_DL, A_PROPS, A_VERIFY, A_UNINSTALL, A_NEWS, A_PORT };
static const char *const act_label[] = {"Play", "Install", "Resume download", "Pause", "Resume", "Start over",
                                        "Delete download", "Properties", "Verify and update", "Uninstall", "News", "Fan-made port"};

int main(int argc, char **argv)
{
    static const SocketInitConfig net = {
        .tcp_tx_buf_size = 64 * 1024, .tcp_rx_buf_size = 64 * 1024,
        .tcp_tx_buf_max_size = 4 * 1024 * 1024, .tcp_rx_buf_max_size = 4 * 1024 * 1024,
        .udp_tx_buf_size = 0x2400, .udp_rx_buf_size = 0xA500,
        .sb_efficiency = 8, .num_bsd_sessions = 6, .bsd_service_type = BsdServiceType_Auto,
    };
    static const u64 hint_buttons[] = {HidNpadButton_A, HidNpadButton_B, HidNpadButton_X, HidNpadButton_Y, HidNpadButton_Plus,
                                       HidNpadButton_Minus, HidNpadButton_L, HidNpadButton_R, HidNpadButton_ZR};
    static const u64 dirs = HidNpadButton_AnyUp | HidNpadButton_AnyDown | HidNpadButton_AnyLeft | HidNpadButton_AnyRight;
    PlFontData font;
    SDL_Window *win;
    PadState pad;
    struct steam_provider *p;
    enum screen screen = S_SIGNIN, back = S_LIBRARY, ar_back = S_SIGNIN, up_back = S_HOME;
    int up_sel = 0, up_told = 0, si_sel = 0, si_started = 0, si_error = 0, off_sel = 0;
    Uint32 inst_at = 0;
    /* Starting a game: its cloud saves first when signed in (S_CLOUD). */
    int want_play = 0, start_game = 0, ask_exit = 0, cl_sel = 0, cl_note = 0, cl_told = 0, pp;
    char dlg_title[96] = "", dlg_msg[640] = "";
    u64 dlg_fwd = 0, l_forwarder = 0;
    int dlg_low = 0; /* the download asked about also needs more space than is free */
    int l_engine = 0; /* this Play goes to a carried engine (ENG_...) */
    const struct port *l_port = NULL, *dlg_port = NULL; /* this Play goes to a fan-made port */
    char l_port_nro[600] = "";
    /* Crash logs: shown first after a run that didn't close normally, and
     * before sign-in then, since the crash came after it. */
    int crashed = 0, root_set = 0, lg_started = 0;
    Uint32 lg_retry = 0;
    enum screen lg_back = S_SIGNIN;
    uint32_t play_app = 0;
    enum screen play_back = S_GAME;
    /* The loading screen: cloud saves, then the file checks, then SteamNX closes. */
    enum { L_SYNC, L_CHECK, L_CHECKING, L_PORTDL, L_CLOSE } l_phase = L_SYNC;
    int launching = 0;
    Uint32 l_t0 = 0;
    char l_note[200] = "";
    /* Friends and chat: a copy of what Steam sent, taken when it changes. */
    static struct steam_chat chat;
    unsigned chat_gen = ~0u, chat_seen = 0;
    int chat_focus = 0, chat_sel = 0, chat_top = 0, chat_up = 0, chat_hgen = -1;
    uint64_t chat_id = 0, chat_hist_asked = 0, chat_hid = 0;
    enum screen chat_back = S_HOME;
    size_t chat_order[STEAM_CHAT_FRIENDS], chat_n = 0;
    int chat_h[STEAM_CHAT_KEEP] = {0};
    float off_scroll = 0, off_scroll_to = 0;
    static struct steam_installed inst[256];
    size_t inst_n = 0;
    enum confirm confirm = C_NONE;
    int remember = 1, saved = 0, quit = 0, ar_shown = 0, ar_told = 0, ar_sel = 0, ar_done_seen = 0, tab = -1, dlg_sel = 1, act_sel = 0, act_sig = -1, finger = 0;
    size_t sel[2] = {0, 0}, prop_sel = 0, exe_sel = 0, perf_sel = 0, i;
    /* The performance screen's view of the game's files, read when it opens. */
    int perf_arch = 0, perf_loaded = 0;
    struct perf_state perf = {0};
    uint32_t sel_app[2] = {0, 0}, named_app = 0;
    float scroll[2] = {0, 0}, scroll_to[2] = {0, 0}, pop = 1, fx = 0, fy = 0;
    char search[64] = "", toast[512] = "", launch_exe[512] = "", dl_name[128] = "";
    Uint32 toast_until = 0, repeat_at = 0, finger_at = 0;
    struct { uint32_t app; Uint32 at, args_at; int dl_state, installed, partial, steamapi, runtime; uint64_t size, freeb; char dir[512], exe[512], args[256]; } info = {0};
    struct steam_game game = {0};
    enum screen game_back = S_LIBRARY, news_back = S_HOME, article_back = S_HOME;
    int menu_open = 0, menu_sel = 0, home_row = 0, card_sel = 0, news_sel = 0, art_h = 0, feed_valid = 0;
    size_t home_sel = 0;
    float menu_anim = 0, home_scroll = 0, home_scroll_to = 0, card_scroll = 0, card_scroll_to = 0;
    float news_scroll = 0, news_scroll_to = 0, art_scroll = 0, art_scroll_to = 0, game_scroll = 0, game_scroll_to = 0;
    int game_row = 0, game_post = 0;
    uint32_t news_app = 0, feed_key = 0;
    unsigned feed_gen = 0;
    static struct news_item article;
    int log_st = -1, log_lv = -1, log_scan = -1, log_save = -1, log_screen = -1, log_ar = -1, log_su = -1;
    unsigned log_err = 0, log_lverr = 0;
    size_t log_count = (size_t)-1;
    Uint32 log_alive = 0;
    (void)argc;

    mkdir("sdmc:/switch", 0777);
    mkdir("sdmc:/switch/SteamNX", 0777);
    steplog_start("sdmc:/switch/SteamNX"); /* log.txt: steps only, no sign-in details */
    /* There while SteamNX runs; still there at the next start means it didn't
     * close normally (a crash, or the Switch turned off). */
    crashed = is_file(RUN_MARKER);
    { FILE *mf = fopen(RUN_MARKER, "w"); if (mf) fclose(mf); }
    if (crashed) steplog("main: the last run didn't close normally");
    steplog("SteamNX %s starting, applet type %d", STEAMNX_VERSION, (int)appletGetAppletType());
    if (R_FAILED(socketInitialize(&net))) { steplog("network: big buffers refused, using defaults"); socketInitializeDefault(); }
    plInitialize(PlServiceType_User);
    sys.psm = R_SUCCEEDED(psmInitialize());
    sys.nifm = R_SUCCEEDED(nifmInitialize(NifmServiceType_User));
    curl_global_init(CURL_GLOBAL_DEFAULT);
    /* Any controller works: handheld, attached or detached Joy-Cons, a Pro
     * Controller, whichever player number the Switch gave it. */
    padConfigureInput(8, HidNpadStyleSet_NpadStandard);
    padInitializeAny(&pad);
    steplog("services: psm %d nifm %d", sys.psm, sys.nifm);
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_TIMER) || TTF_Init()) { steplog("SDL start failed"); return 1; }
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "1");
    win = SDL_CreateWindow("SteamNX", 0, 0, SW, SH, 0);
    ren = win ? SDL_CreateRenderer(win, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC) : NULL;
    if (!ren || R_FAILED(plGetSharedFontByType(&font, PlSharedFontType_Standard))) { steplog("window or font failed"); return 1; }
    if (!ui_init(ren, font.address, (int)font.size)) { steplog("ui start failed"); return 1; }
    steplog("screen ready");

    mkdir("sdmc:/switch", 0777);
    mkdir(ROOT, 0777);
    covers_start(ROOT, full_memory()); /* without it, games show as named cards */
    news_start(); /* without it, news just shows as unavailable */
    reqs_start(); /* the game page's memory and anti-cheat notes */
    recent_load();
    autorun_setup_start(ROOT); /* finishes or undoes a cut-off install, then looks for updates */
    self_update_start(argc > 0 ? argv[0] : NULL); /* looks on GitHub for a newer SteamNX */
    logshare_self(argc > 0 && argv[0] && argv[0][0] ? argv[0] : "sdmc:/switch/SteamNX/SteamNX.nro");
    logshare_self_bits(address_bits());
    autorun_kind_get(); /* which Autorun build: decides 32-bit or 64-bit downloads */
    p = steam_provider_create();
    if (!p) { steplog("steam start failed"); return 1; }
    if (crashed) screen = S_LOGS; /* sign-in waits until this screen is left */
    else { steam_provider_set_root(p, ROOT); root_set = 1; } /* resumes a saved sign-in by itself */
    steplog("main loop starting");

    while (!quit && appletMainLoop()) {
        struct steam_status_view st;
        struct steam_download_view dl;
        struct steam_session_view vault;
        struct steam_library_view lv;
        struct autorun_view ar;
        struct self_update_view su;
        SDL_Event ev;
        uint32_t want[96];
        char want_icon[96][41];
        size_t nwant = 0;
        int tap = -1;
        u64 down, held;
        Uint32 now = SDL_GetTicks();
        ++frame_no;
        hits_begin();
        covers_frame();
#define WANT(g)                                                                       \
    do {                                                                              \
        if (nwant < 96) {                                                             \
            want[nwant] = (g)->app_id;                                                \
            snprintf(want_icon[nwant++], sizeof(want_icon[0]), "%s", (g)->icon_hash); \
        }                                                                             \
    } while (0)

        /* touch: a short tap on something drawn last frame */
        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_QUIT) quit = 1;
            else if (ev.type == SDL_FINGERDOWN) { finger = 1; fx = ev.tfinger.x * SW; fy = ev.tfinger.y * SH; finger_at = now; }
            else if (ev.type == SDL_FINGERUP && finger) {
                finger = 0;
                if (now - finger_at < 600 && fabsf(ev.tfinger.x * SW - fx) < 40 && fabsf(ev.tfinger.y * SH - fy) < 40)
                    tap = hit_test((int)fx, (int)fy);
            }
        }
        padUpdate(&pad);
        down = padGetButtonsDown(&pad);
        held = padGetButtons(&pad);
        if (tap >= 601 && tap <= 609) { down |= hint_buttons[tap - 601]; tap = -1; }
        /* holding a direction repeats it */
        if (held & dirs) {
            if (down & dirs) repeat_at = now + 380;
            else if ((Sint32)(now - repeat_at) >= 0) { down |= held & dirs; repeat_at = now + 80; }
        }
        steam_provider_status(p, &st);
        steam_provider_download_status(p, &dl);
        covers_background(!(dl.app_id && steam_download_active(dl.state))); /* a game download gets the network */
        steam_provider_session_status(p, &vault);
        steam_provider_library_status(p, &lv);
        sys_poll(now);
        autorun_setup_status(&ar);
        self_update_status(&su);
        /* Only changes go in the log, as plain numbers. */
        if ((int)st.state != log_st || st.error != log_err) { log_st = (int)st.state; log_err = st.error; steplog("main: steam state %d error %u stage %u", log_st, st.error, st.failed_stage); }
        if ((int)lv.state != log_lv || lv.count != log_count || lv.error != log_lverr) { log_lv = (int)lv.state; log_count = lv.count; log_lverr = lv.error; steplog("main: library state %d count %u error %u", log_lv, (unsigned)lv.count, lv.error); }
        if (lv.license_scanning != log_scan) { log_scan = lv.license_scanning; steplog("main: license scan %s", log_scan ? "running" : "stopped"); }
        if (vault.saving != log_save) { log_save = vault.saving; steplog("main: sign-in save %s, error %u", log_save ? "running" : "idle", vault.error); }
        if ((int)ar.job != log_ar) { log_ar = (int)ar.job; steplog("main: autorun job %d", log_ar); }
        if ((int)su.job != log_su) { log_su = (int)su.job; steplog("main: update job %d", log_su); }
        if (steam_provider_restart_poll(p) < 0) { snprintf(toast, sizeof(toast), "Couldn't start the download again."); toast_until = now + 5000; }

        if (st.state == STEAM_ONLINE) {
            /* "Stay signed in": saved once per sign-in, encrypted to this console. */
            if (!saved && remember && !vault.automatic && !vault.saving && steam_provider_save_automatic_session(p)) saved = 1;
            if (screen == S_SIGNIN) screen = S_HOME;
            si_started = 0; /* after a log-out, the sign-in screen gets a fresh code */
            if (library_sync(p, &lv, search)) {
                steplog_once("main: library copied, %u games", (unsigned)lib_n);
                if (lib_n && (!prefetch_any || lv.generation != prefetch_gen)) prefetch_library(lv.generation);
                int t;
                for (t = 0; t < 2; ++t) {
                    size_t k;
                    for (k = 0; k < tab_n[t]; ++k)
                        if (lib[tab_list[t][k]].app_id == sel_app[t]) { sel[t] = k; break; }
                    if (k == tab_n[t] && sel[t] >= tab_n[t]) sel[t] = tab_n[t] ? tab_n[t] - 1 : 0;
                }
                named_app = 0;
            }
            if (tab < 0 && lv.state == STEAM_LIBRARY_READY) tab = tab_n[0] ? 0 : 1;
        } else if (screen != S_CONFIRM && screen != S_AUTORUN && screen != S_UPDATE && screen != S_OFFLINE && screen != S_LOGS) {
            screen = S_SIGNIN;
            saved = 0;
            lib_ok = 0;
            tab = -1;
        }
        /* Autorun: offered once at start when it isn't on the card; an update
         * is mentioned once. Nothing is downloaded until the user chooses. */
        if (!ar_shown && !ar.present && screen != S_CONFIRM && screen != S_LOGS) { ar_back = screen; screen = S_AUTORUN; ar_sel = 0; }
        ar_shown = 1;
        if (!ar_told && ar.checked && ar.update && (screen == S_LIBRARY || screen == S_HOME)) {
            snprintf(toast, sizeof(toast), "Autorun %s is out. Press X to update.", ar.latest);
            toast_until = now + 6000;
            ar_told = 1;
        }
        if (ar.installed_now && !ar_done_seen && screen != S_AUTORUN) {
            snprintf(toast, sizeof(toast), "Autorun %s is installed.", ar.installed);
            toast_until = now + 5000;
        }
        if (ar.installed_now) ar_done_seen = 1;
        /* A newer SteamNX is mentioned once; nothing is downloaded until chosen. */
        if (!up_told && su.checked && su.newer && (screen == S_LIBRARY || screen == S_HOME || screen == S_SIGNIN) && (Sint32)(toast_until - now) <= 0) {
            snprintf(toast, sizeof(toast), screen == S_SIGNIN ? "SteamNX %s is out. Choose Update SteamNX to get it." : "SteamNX %s is out. Open the menu (-) and choose Update SteamNX.", su.latest);
            toast_until = now + 6000;
            up_told = 1;
        }
        /* The name of the game being downloaded, for the bar at the top. */
        if (dl.app_id && dl.app_id != named_app && lib_ok) {
            const struct steam_game *g = find_game(dl.app_id);
            dl_name[0] = 0;
            if (g) snprintf(dl_name, sizeof(dl_name), "%s", g->name);
            named_app = dl.app_id;
        }

        /* The home shelf, and the news wanted: the games on the shelf, plus
         * the one whose news is open. */
        shelf_n = 0;
        if (st.state == STEAM_ONLINE && lib_ok) { shelf_build(); if (lib_n) steplog_once("main: home shelf built, %u games", (unsigned)shelf_n); }
        {
            uint32_t wl[9], fa[8], key = 2166136261u;
            size_t wn = 0, fn = 0, k;
            uint32_t only = screen == S_GAME ? game.app_id : (screen == S_NEWS || screen == S_ARTICLE) ? news_app : 0;
            int one = only != 0;
            if (one) wl[wn++] = fa[fn++] = only;
            for (k = 0; k < shelf_n && wn < 9; ++k)
                if (!(one && shelf[k]->app_id == only)) wl[wn++] = shelf[k]->app_id;
            if (!one)
                for (k = 0; k < shelf_n && fn < 8; ++k) fa[fn++] = shelf[k]->app_id;
            news_want(st.state == STEAM_ONLINE ? wl : NULL, st.state == STEAM_ONLINE ? wn : 0);
            reqs_want(screen == S_GAME || screen == S_LAUNCH || screen == S_CLOUD ? (screen == S_GAME ? game.app_id : play_app) : 0);
            for (k = 0; k < fn; ++k) key = (key ^ fa[k]) * 16777619u;
            key = (key ^ (uint32_t)fn) * 16777619u;
            if (!feed_valid || key != feed_key || news_generation() != feed_gen) {
                feed_valid = 1;
                feed_key = key;
                feed_gen = news_generation();
                feed_build(fa, fn);
            }
        }
        /* The side menu, opened with - or the button at the top left. While
         * it's open, the screen under it gets no input. */
        if (screen != S_HOME && screen != S_LIBRARY && screen != S_NEWS && screen != S_ARTICLE && screen != S_GAME && screen != S_CHAT) menu_open = 0;
        else if (!menu_open && ((down & HidNpadButton_Minus) || tap == H_MENU)) {
            menu_open = 1;
            menu_sel = screen == S_LIBRARY ? M_LIBRARY : screen == S_CHAT ? M_CHAT : (screen == S_NEWS || screen == S_ARTICLE) ? M_NEWS : M_HOME;
            down = 0;
            tap = -1;
        } else if (menu_open) {
            u64 md = down;
            int mt = tap;
            down = 0;
            tap = -1;
            if (mt >= H_MENU_ITEM && mt < H_MENU_ITEM + M_COUNT) { menu_sel = mt - H_MENU_ITEM; md |= HidNpadButton_A; }
            if (mt == H_MENU_CLOSE || (md & (HidNpadButton_B | HidNpadButton_Minus))) menu_open = 0;
            else {
                if ((md & HidNpadButton_AnyUp) && menu_sel > 0) --menu_sel;
                if ((md & HidNpadButton_AnyDown) && menu_sel + 1 < M_COUNT) ++menu_sel;
                if (md & HidNpadButton_A) {
                    menu_open = 0;
                    switch (menu_sel) {
                    case M_HOME: screen = S_HOME; break;
                    case M_LIBRARY: screen = S_LIBRARY; break;
                    case M_CHAT:
                        if (st.state == STEAM_ONLINE) { steam_provider_chat_open(p); chat_back = screen == S_CHAT ? S_HOME : screen; screen = S_CHAT; chat_focus = 0; }
                        else { snprintf(toast, sizeof(toast), "Sign in to Steam to chat with friends."); toast_until = now + 4000; }
                        break;
                    case M_NEWS:
                        news_back = screen == S_NEWS || screen == S_ARTICLE ? S_HOME : screen;
                        news_app = 0; news_sel = 0; news_scroll = news_scroll_to = 0;
                        screen = S_NEWS;
                        break;
                    case M_AUTORUN: ar_back = screen; screen = S_AUTORUN; ar_sel = 0; break;
                    case M_UPDATE: up_back = screen; screen = S_UPDATE; up_sel = 0; break;
                    case M_LOGS: lg_back = screen; screen = S_LOGS; break;
                    case M_LOGOUT: confirm = C_LOGOUT; back = screen; screen = S_CONFIRM; dlg_sel = 0; break;
                    default:
                        if (dl.app_id && steam_download_active(dl.state)) { confirm = C_EXIT_DL; back = screen; screen = S_CONFIRM; dlg_sel = 0; }
                        else quit = 1;
                        break;
                    }
                }
            }
        }

        if (screen == S_SIGNIN) {
            /* Sign-in: the QR code shows by itself on the right, like a PC
             * sign-in page; everything on the left works with the D-pad and A,
             * or by touch. */
            enum { SI_STAY, SI_CODE, SI_GUARD, SI_SAVED, SI_GAMES, SI_UPDATE, SI_AUTORUN, SI_LOGS, SI_EXIT, SI_COUNT };
            static const char *const steps[] = {"Open the Steam app on your phone.", "Tap the shield (Steam Guard), then \"Scan a QR code\".",
                                                "Point it at this code and approve."};
            int rows[SI_COUNT], nrows = 0, k, y, waiting = st.state == STEAM_CONFIRM_DEVICE || st.state == STEAM_NEED_GUARD;
            char challenge[512], tag[96];
            /* A saved sign-in that this app didn't make (a passphrase one) is
             * never replaced without the player choosing New QR code. */
            if (st.state == STEAM_OFFLINE && !si_started && !vault.present) { steam_provider_login_qr(p); si_started = 1; }
            /* Installed games, read from the SD card now and then. */
            if (!inst_at || (Sint32)(now - inst_at) >= 10000) { inst_n = steam_storage_installed(ROOT, inst, sizeof(inst) / sizeof(inst[0])); inst_at = now | 1; }
            rows[nrows++] = SI_STAY;
            rows[nrows++] = SI_CODE;
            if (st.state == STEAM_NEED_GUARD) rows[nrows++] = SI_GUARD;
            if (st.state == STEAM_ERROR && vault.automatic) rows[nrows++] = SI_SAVED;
            if (inst_n) rows[nrows++] = SI_GAMES;
            rows[nrows++] = SI_UPDATE;
            rows[nrows++] = SI_AUTORUN;
            if (nrows < 7) rows[nrows++] = SI_LOGS; /* room for it on the screen */
            rows[nrows++] = SI_EXIT;
            if (si_error != (st.state == STEAM_ERROR)) { si_error = st.state == STEAM_ERROR; if (si_error) si_sel = 1; }
            if (si_sel >= nrows) si_sel = nrows - 1;
            fill(0, 0, SW, SH, C_BG);
            ramp(0, 0, SW, 420, with_alpha(C_ACCENT, 26), 1, 1);
            ramp(0, SH - 300, SW, 300, (SDL_Color){120, 90, 240, 22}, 1, 0);
            top_bar("SteamNX", 0, "", &dl);
            shadow(90, 88, 1100, 556, 28, 140);
            rrect(90, 88, 1100, 556, 28, (SDL_Color){24, 27, 34, 240});
            fill(680, 124, 1, 484, (SDL_Color){255, 255, 255, 24});
            steam_provider_challenge(p, challenge);

            /* left: title and the things to choose */
            text(f_title, 140, 120, C_TEXT, AL_LEFT, 0, "Sign in");
            text_wrap(f_small, 140, 178, C_DIM, 500, "Approve with the Steam app on your phone. No password is typed or stored on this Switch.");
            for (k = 0, y = 236; k < nrows; ++k, y += 58) {
                const char *label = "", *t = NULL;
                SDL_Color tc = C_DIM;
                tag[0] = 0;
                switch (rows[k]) {
                case SI_STAY: label = "Stay signed in"; t = remember ? "On" : "Off"; tc = remember ? C_GOOD : C_DIM; break;
                case SI_CODE: label = st.state == STEAM_ERROR ? "Try again with a new QR code" : "New QR code"; break;
                case SI_GUARD: label = "Type a Steam Guard code"; t = "Steam asks"; tc = C_WARN; break;
                case SI_SAVED: label = "Retry saved sign-in"; break;
                case SI_GAMES: label = "Play an installed game"; snprintf(tag, sizeof(tag), "%u", (unsigned)inst_n); t = tag; break;
                case SI_UPDATE:
                    label = "Update SteamNX";
                    if (su.job == SELF_CHECKING) t = "Checking...";
                    else if (su.job != SELF_IDLE) t = "Updating...";
                    else if (su.installed_now) { t = "Restart to finish"; tc = C_GOOD; }
                    else if (su.checked && su.newer) { snprintf(tag, sizeof(tag), "%s is out", su.latest); t = tag; tc = C_WARN; }
                    else if (su.checked) { snprintf(tag, sizeof(tag), "%s, up to date", STEAMNX_VERSION); t = tag; }
                    else { snprintf(tag, sizeof(tag), "Version %s", STEAMNX_VERSION); t = tag; }
                    break;
                case SI_AUTORUN: label = "Autorun"; t = ar.job != AUTORUN_IDLE ? "Working..." : ar.present ? (ar.update ? "Update ready" : "Installed") : "Not installed";
                    tc = ar.present && !ar.update ? C_DIM : C_WARN; break;
                case SI_LOGS: label = "Crash logs"; break;
                default: label = "Exit"; break;
                }
                list_row(H_ROW + k, 140, y, 500, label, k == si_sel, t, tc);
            }

            /* right: the code */
            text(f_bold, 935, 120, C_TEXT, AL_CENTER, 0, "Sign in with a QR code");
            if (waiting && challenge[0]) draw_qr(challenge, 795, 160, 280);
            else {
                rrect(795, 160, 280, 280, 18, (SDL_Color){255, 255, 255, 18});
                if (st.state == STEAM_ERROR) {
                    rrect(907, 196, 56, 56, 28, C_BAD);
                    text(f_title, 935, 224 - TTF_FontHeight(f_title) / 2, C_WHITE, AL_CENTER, 0, "!");
                    text_wrap(f_small, 815, 272, C_TEXT, 240, "%s", sign_in_error(st.error));
                    text(f_tiny, 935, 410, C_FAINT, AL_CENTER, 0, "Error %u", st.error);
                } else if (st.state == STEAM_OFFLINE) {
                    text(f_small, 935, 290 - TTF_FontHeight(f_small) / 2, C_DIM, AL_CENTER, 250, "%s", vault.present ? "Choose New QR code to sign in." : "Getting a code...");
                } else {
                    spinner(935, 280, 28);
                    text(f_small, 935, 330, C_DIM, AL_CENTER, 240, "%s", st.state == STEAM_LOGGING_ON || st.state == STEAM_ONLINE ? "Signing in..." :
                                                                   st.state == STEAM_CONNECTING ? "Connecting to Steam..." : "Getting a code...");
                }
            }
            if (si_sel < nrows && rows[si_sel] == SI_STAY)
                text_wrap(f_tiny, 730, 460, C_FAINT, 410,
                          "If on, the sign-in is saved in sdmc:/switch/wine/steam-session.vault, encrypted with this Switch's own key. "
                          "The SD card alone can't unlock it elsewhere, but other homebrew on this Switch could read it. Log out deletes it.");
            else {
                for (k = 0, y = 460; k < 3; ++k) {
                    rrect(730, y, 26, 26, 13, C_ACCENT);
                    text(f_tiny, 743, y + 13 - TTF_FontHeight(f_tiny) / 2, C_DARK, AL_CENTER, 0, "%d", k + 1);
                    y += text_wrap(f_small, 768, y + 2, C_TEXT, 380, "%s", steps[k]) + 10;
                }
                if (st.state == STEAM_NEED_GUARD) text_wrap(f_tiny, 730, y + 2, C_WARN, 410, "Steam also wants a Steam Guard code: choose Type a Steam Guard code.");
                else if (st.error == 1065 || st.error == 1088) text_wrap(f_tiny, 730, y + 2, C_BAD, 410, "%s", sign_in_error(st.error));
            }
            {
                static const char *const h[] = {"X", "Stay signed in", "+", "Exit", "A", "Select"};
                hint_bar(h, 3);
            }

            /* controller and touch */
            if (tap >= H_ROW && tap < H_ROW + nrows) { si_sel = tap - H_ROW; down |= HidNpadButton_A; }
            if (down & HidNpadButton_AnyUp) si_sel = si_sel ? si_sel - 1 : nrows - 1;
            if (down & HidNpadButton_AnyDown) si_sel = si_sel + 1 < nrows ? si_sel + 1 : 0;
            if (down & HidNpadButton_X) remember = !remember;
            if ((down & HidNpadButton_Y) && st.state == STEAM_NEED_GUARD) down |= HidNpadButton_A, si_sel = 2;
            if (down & HidNpadButton_A) {
                switch (rows[si_sel]) {
                case SI_STAY: remember = !remember; break;
                case SI_CODE: steam_provider_login_qr(p); si_started = 1; break;
                case SI_GUARD: {
                    char code[16] = "";
                    if (keyboard("Steam Guard code", NULL, code, sizeof(code)) && code[0]) steam_provider_guard(p, code);
                    memset(code, 0, sizeof(code));
                    break;
                }
                case SI_SAVED: steam_provider_resume_session(p); break;
                case SI_GAMES: screen = S_OFFLINE; off_sel = 0; off_scroll = off_scroll_to = 0; break;
                case SI_UPDATE: up_back = S_SIGNIN; screen = S_UPDATE; up_sel = 0; break;
                case SI_AUTORUN: ar_back = S_SIGNIN; screen = S_AUTORUN; ar_sel = 0; break;
                case SI_LOGS: lg_back = S_SIGNIN; screen = S_LOGS; break;
                default: quit = 1; break;
                }
            }
            if (down & HidNpadButton_Minus) { ar_back = S_SIGNIN; screen = S_AUTORUN; ar_sel = 0; }
            if (down & HidNpadButton_Plus) ask_exit = 1;
        } else if (screen == S_OFFLINE) {
            /* Installed games without signing in: playing needs only the
             * files on the SD card and Autorun. */
            int k, first, rows_shown = 7;
            if (!inst_at || (Sint32)(now - inst_at) >= 10000) { inst_n = steam_storage_installed(ROOT, inst, sizeof(inst) / sizeof(inst[0])); inst_at = now | 1; }
            if (off_sel >= (int)inst_n) off_sel = inst_n ? (int)inst_n - 1 : 0;
            fill(0, 0, SW, SH, C_BG);
            ramp(0, 0, SW, 420, with_alpha(C_ACCENT, 26), 1, 1);
            top_bar("Installed games", 0, "", &dl);
            text_wrap(f_small, 140, 90, C_DIM, 1000, "Start a game without signing in. Downloads, updates and your full library need sign-in.");
            if (off_sel < (int)off_scroll_to) off_scroll_to = (float)off_sel;
            if (off_sel >= (int)off_scroll_to + rows_shown) off_scroll_to = (float)(off_sel - rows_shown + 1);
            off_scroll += (off_scroll_to - off_scroll) * 0.35f;
            if (fabsf(off_scroll_to - off_scroll) < 0.01f) off_scroll = off_scroll_to;
            first = (int)off_scroll;
            for (k = first; k < (int)inst_n && k < first + rows_shown + 1; ++k) {
                int y = 140 + (int)((k - off_scroll) * 64.0f);
                if (y < 130 || y > SH - 120) continue;
                list_row(H_ROW + (k - first), 140, y, 1000, inst[k].name, k == off_sel, k == off_sel ? "Play" : "", C_DIM);
            }
            if (!inst_n) text(f_mid, SW / 2, 300, C_DIM, AL_CENTER, 0, "No installed games were found on the SD card.");
            {
                static const char *const h[] = {"B", "Back", "A", "Play"};
                hint_bar(h, 2);
            }
            if (tap >= H_ROW && tap < H_ROW + rows_shown + 1 && first + (tap - H_ROW) < (int)inst_n) {
                off_sel = first + (tap - H_ROW);
                down |= HidNpadButton_A;
            }
            if ((down & HidNpadButton_AnyUp) && off_sel > 0) --off_sel;
            if ((down & HidNpadButton_AnyDown) && off_sel + 1 < (int)inst_n) ++off_sel;
            if (down & HidNpadButton_B) { screen = S_SIGNIN; inst_at = 0; }
            else if ((down & HidNpadButton_A) && inst_n) {
                char exe[512] = "", why[256] = "";
                uint32_t app = inst[off_sel].app_id;
                steam_install_executable(ROOT, app, exe);
                if (ar.job != AUTORUN_IDLE) snprintf(why, sizeof(why), "Wait for the Autorun setup to finish.");
                else if (!is_file(RUNTIME) || ar.recovery) { ar_back = S_OFFLINE; screen = S_AUTORUN; ar_sel = 0; }
                else if (!exe[0]) snprintf(why, sizeof(why), "SteamNX doesn't know which program starts this game. Sign in and choose it in the game's Properties.");
                else {
                    memset(&game, 0, sizeof(game));
                    game.app_id = app;
                    snprintf(game.name, sizeof(game.name), "%s", inst[off_sel].name);
                    if (app == QUAKE3_APP) {
                        const char *base = strrchr(exe, '/');
                        char cur[256];
                        read_args(exe, cur);
                        if (base && !strcasecmp(base + 1, "quake3.exe") && !cur[0]) write_args(exe, QUAKE3_ARGS);
                    }
                    snprintf(launch_exe, sizeof(launch_exe), "%s", exe);
                    play_app = app;
                    play_back = S_OFFLINE;
                    l_forwarder = 0;
                    l_port = NULL;
                    l_engine = engine_carried(app);
                    if (l_engine) want_play = 1;
                    else if ((pp = play_problem(exe, inst[off_sel].name, dlg_title, sizeof(dlg_title), dlg_msg, sizeof(dlg_msg), &dlg_fwd)))
                        { confirm = pp == 1 ? C_FORWARDER32 : pp == 2 ? C_INFO : C_STEAM_DRM; back = S_OFFLINE; screen = S_CONFIRM; dlg_sel = pp == 2; }
                    else if (steam_api_use(exe) == STEAM_API_REQUIRED) { confirm = C_LAUNCH_STEAMAPI; back = S_OFFLINE; screen = S_CONFIRM; dlg_sel = 0; }
                    else want_play = 1;
                }
                if (why[0]) { snprintf(toast, sizeof(toast), "%s", why); toast_until = now + 6000; }
            }
            if (down & HidNpadButton_Plus) ask_exit = 1;
        } else if (screen == S_LIBRARY) {
            int t = tab < 0 ? 0 : tab, x, k;
            size_t n = tab_n[t], *list = tab_list[t], r0, end;
            const struct steam_game *cur = n ? lib + list[sel[t] < n ? sel[t] : n - 1] : NULL;
            if (sel[t] >= n) sel[t] = n ? n - 1 : 0;
            backdrop(cur ? cur->app_id : 0, 200);
            top_bar("Library", 1, dl_name, &dl);
            /* tabs */
            x = 40;
            x += button_glyph(x, 91, "L") + 12;
            hit(607, 40, 86, 30, 40);
            for (k = 0; k < 2; ++k) {
                const char *label = k ? "Not installed" : "Installed";
                char count[16];
                int w;
                snprintf(count, sizeof(count), "%zu", tab_n[k]);
                w = text_width(f_bold, label) + text_width(f_small, count) + 52;
                text(f_bold, x + 20, 106 - TTF_FontHeight(f_bold) / 2, k == t ? C_TEXT : C_DIM, AL_LEFT, 0, "%s", label);
                text(f_small, x + w - 20, 106 - TTF_FontHeight(f_small) / 2, C_DIM, AL_RIGHT, 0, "%s", count);
                if (k == t) rrect(x + 16, 124, w - 32, 4, 2, C_ACCENT);
                hit(H_TAB + k, x, 86, w, 40);
                x += w + 10;
            }
            button_glyph(x + 2, 91, "R");
            hit(608, x, 86, 34, 40);
            if (search[0]) {
                int w = text_width(f_small, search) + 150;
                rrect(SW - 40 - w, 86, w, 40, 20, (SDL_Color){255, 255, 255, 26});
                text(f_small, SW - 40 - w + 20, 106 - TTF_FontHeight(f_small) / 2, C_DIM, AL_LEFT, 0, "Search:");
                text(f_small, SW - 60, 106 - TTF_FontHeight(f_small) / 2, C_TEXT, AL_RIGHT, w - 110, "%s", search);
            } else if (lv.state == STEAM_LIBRARY_LOADING && lib_n) {
                text(f_small, SW - 40, 106 - TTF_FontHeight(f_small) / 2, C_DIM, AL_RIGHT, 0, "Updating...");
            } else if (lv.license_scanning && lib_n) {
                text(f_small, SW - 40, 106 - TTF_FontHeight(f_small) / 2, C_DIM, AL_RIGHT, 0, "Finding every game you own...");
            } else if (lv.state == STEAM_LIBRARY_READY && lv.license_error == 3406 && lib_n) {
                text(f_small, SW - 40, 106 - TTF_FontHeight(f_small) / 2, C_DIM, AL_RIGHT, 0, "Skipped finding more games after last stop. ZR to try");
            } else if (lv.state == STEAM_LIBRARY_READY && lv.license_error && lib_n) {
                text(f_small, SW - 40, 106 - TTF_FontHeight(f_small) / 2, C_DIM, AL_RIGHT, 0, "Some games may be missing (%u). ZR to retry", lv.license_error);
            } else if (lv.state == STEAM_LIBRARY_READY && lv.license_unchecked && lib_n) {
                text(f_small, SW - 40, 106 - TTF_FontHeight(f_small) / 2, C_DIM, AL_RIGHT, 0, "%u apps not checked yet. ZR to retry", lv.license_unchecked);
            }
            /* the grid */
            if (!lib_n && lv.state != STEAM_LIBRARY_FAILED && lv.state != STEAM_LIBRARY_READY) {
                spinner(SW / 2, 340, 30);
                text(f_mid, SW / 2, 400, C_TEXT, AL_CENTER, 0, "Loading your games");
            } else if (lv.state == STEAM_LIBRARY_FAILED && !lib_n) {
                text(f_big, SW / 2, 320, C_BAD, AL_CENTER, 0, "Couldn't load your library");
                text(f_mid, SW / 2, 370, C_DIM, AL_CENTER, 0, "Error %u. Press ZR to try again.", lv.error);
            } else if (!n) {
                text(f_big, SW / 2, 320, C_TEXT, AL_CENTER, 0, "%s", search[0] ? "No games match your search" : t == 0 ? "No installed games yet" : "Every game you own is installed");
                text(f_mid, SW / 2, 370, C_DIM, AL_CENTER, 0, "%s", search[0] ? "Press B to clear the search." : t == 0 ? "Press R to see the games you can install." : "Press L to see them.");
            } else {
                size_t s = sel[t];
                int row = (int)(s / COLS);
                float ry = (float)(row * PITCH), target = scroll_to[t];
                SDL_Rect old;
                int sx = 0, sy = 0, sw = 0, shh = 0;
                if (ry < target) target = ry;
                if (FIRST_ROW + ry + TILE_H - target > VIEW_BOTTOM - 4) target = FIRST_ROW + ry + TILE_H - (VIEW_BOTTOM - 4);
                scroll_to[t] = target;
                scroll[t] += (target - scroll[t]) * 0.28f;
                if (fabsf(target - scroll[t]) < 0.5f) scroll[t] = target;
                pop += (1 - pop) * 0.25f;
                WANT(lib + list[s]);
                old = clip_push(0, VIEW_TOP, SW, VIEW_BOTTOM - VIEW_TOP);
                r0 = scroll[t] > PITCH ? (size_t)(scroll[t] / PITCH) - 1 : 0;
                end = (r0 + 4) * COLS;
                if (end > n) end = n;
                for (i = r0 * COLS; i < end; ++i) {
                    const struct steam_game *g = lib + list[i];
                    int tx = GRID_X + (int)(i % COLS) * (TILE_W + GAP_X);
                    int ty = FIRST_ROW + (int)(i / COLS) * PITCH - (int)scroll[t];
                    if (ty + TILE_H < VIEW_TOP || ty > VIEW_BOTTOM) continue;
                    WANT(g);
                    hit(H_TILE + (int)i, tx, ty < VIEW_TOP ? VIEW_TOP : ty, TILE_W, TILE_H);
                    if (i == s) {
                        float k2 = 1 + 0.07f * pop;
                        sw = (int)(TILE_W * k2); shh = (int)(TILE_H * k2);
                        sx = tx - (sw - TILE_W) / 2; sy = ty - (shh - TILE_H) / 2;
                        continue;
                    }
                    tile(g, tx, ty, TILE_W, TILE_H, 1, &dl);
                }
                /* two rows ahead and one behind, so scrolling doesn't wait */
                for (i = end; i < n && i < end + 2 * COLS; ++i) WANT(lib + list[i]);
                if (r0) for (i = (r0 - 1) * COLS; i < r0 * COLS; ++i) WANT(lib + list[i]);
                if (sw) {
                    double pulse = 0.5 + 0.5 * sin(now / 230.0);
                    const struct steam_game *g = lib + list[s];
                    int nw = text_width(f_bold, g->name), cx = sx + sw / 2;
                    if (nw > 420) nw = 420;
                    if (cx < 40 + nw / 2) cx = 40 + nw / 2;
                    if (cx > SW - 40 - nw / 2) cx = SW - 40 - nw / 2;
                    shadow(sx, sy, sw, shh, 18, 160);
                    rrect(sx - 10, sy - 10, sw + 20, shh + 20, 26, with_alpha(C_ACCENT, 50 + (int)(60 * pulse)));
                    rrect(sx - 5, sy - 5, sw + 10, shh + 10, 21, C_ACCENT);
                    tile(g, sx, sy, sw, shh, 1, &dl);
                    text(f_bold, cx, sy - 38, C_ACCENT, AL_CENTER, 420, "%s", g->name);
                }
                clip_pop(old);
                /* scroll position */
                if (n > COLS * 2) {
                    int rows = (int)((n + COLS - 1) / COLS), th = VIEW_BOTTOM - VIEW_TOP - 40;
                    int kh = th * 2 / rows < 30 ? 30 : th * 2 / rows;
                    rrect(SW - 14, VIEW_TOP + 20, 4, th, 2, (SDL_Color){255, 255, 255, 25});
                    rrect(SW - 14, VIEW_TOP + 20 + (th - kh) * row / (rows > 1 ? rows - 1 : 1), 4, kh, 2, with_alpha(C_TEXT, 150));
                }
            }
            if (search[0]) {
                static const char *const h[] = {"L", "", "R", "Tabs", "Y", "Search", "B", "Clear search", "X", "Autorun", "ZR", "Refresh", "-", "Menu", "+", "Exit", "A", "Open"};
                hint_bar(h, 9);
            } else {
                static const char *const h[] = {"L", "", "R", "Tabs", "Y", "Search", "X", "Autorun", "ZR", "Refresh", "-", "Menu", "+", "Exit", "A", "Open"};
                hint_bar(h, 8);
            }
            /* input */
            if (tap >= H_TAB && tap < H_TAB + 2) tab = tap - H_TAB, pop = 0;
            if (tap >= H_TILE && (size_t)(tap - H_TILE) < n) {
                if ((size_t)(tap - H_TILE) == sel[t]) down |= HidNpadButton_A;
                else sel[t] = (size_t)(tap - H_TILE), pop = 0;
            }
            if (n) {
                size_t s0 = sel[t];
                if ((down & HidNpadButton_AnyLeft) && sel[t] > 0) --sel[t];
                if ((down & HidNpadButton_AnyRight) && sel[t] + 1 < n) ++sel[t];
                if ((down & HidNpadButton_AnyUp) && sel[t] >= COLS) sel[t] -= COLS;
                if (down & HidNpadButton_AnyDown) {
                    if (sel[t] + COLS < n) sel[t] += COLS;
                    else if (sel[t] / COLS < (n - 1) / COLS) sel[t] = n - 1;
                }
                if (sel[t] != s0) pop = 0;
                sel_app[t] = lib[list[sel[t]]].app_id;
            }
            if ((down & HidNpadButton_R) && t == 0) tab = 1, pop = 0;
            if ((down & HidNpadButton_L) && t == 1) tab = 0, pop = 0;
            if (down & HidNpadButton_Y) {
                keyboard("Search your games", search, search, sizeof(search));
                sel[0] = sel[1] = 0;
                scroll[0] = scroll[1] = scroll_to[0] = scroll_to[1] = 0;
            }
            if ((down & HidNpadButton_B) && search[0]) { search[0] = 0; sel[0] = sel[1] = 0; scroll[0] = scroll[1] = scroll_to[0] = scroll_to[1] = 0; }
            else if (down & HidNpadButton_B) screen = S_HOME;
            if (down & HidNpadButton_ZR) steam_provider_refresh_library(p);
            if (down & HidNpadButton_X) { ar_back = S_LIBRARY; screen = S_AUTORUN; ar_sel = 0; down = 0; }
            if ((down & HidNpadButton_A) && n) {
                game = lib[list[sel[t]]];
                steam_provider_inspect(p, game.app_id);
                act_sig = -1;
                game_row = game_post = 0;
                game_scroll = game_scroll_to = 0;
                game_back = S_LIBRARY;
                screen = S_GAME;
            }
            if (down & HidNpadButton_Plus) {
                if (dl.app_id && steam_download_active(dl.state)) { confirm = C_EXIT_DL; back = S_LIBRARY; screen = S_CONFIRM; dlg_sel = 0; }
                else quit = 1;
            }
        } else if (screen == S_HOME) {
            size_t total = shelf_n + 1, k;
            const struct steam_game *cur;
            int cards = feed_n < 10 ? (int)feed_n : 10, sx = 0, sy = 0, sw = 0, shh = 0;
            float left, target;
            if (home_sel >= total) home_sel = total - 1;
            if (card_sel >= cards) card_sel = cards ? cards - 1 : 0;
            if (!cards) home_row = 0;
            cur = home_sel < shelf_n ? shelf[home_sel] : NULL;
            backdrop(home_row == 1 ? feed[card_sel].app : cur ? cur->app_id : 0, 190);
            top_bar("Home", 1, dl_name, &dl);
            if (!lib_n) {
                if (lv.state == STEAM_LIBRARY_FAILED) {
                    text(f_big, 60, 150, C_BAD, AL_LEFT, 0, "Couldn't load your library");
                    text(f_mid, 60, 200, C_DIM, AL_LEFT, 0, "Error %u. Open Library and press ZR to try again.", lv.error);
                } else {
                    spinner(90, 200, 22);
                    text(f_mid, 130, 200 - TTF_FontHeight(f_mid) / 2, C_TEXT, AL_LEFT, 0, "Loading your games");
                }
            } else {
                text(f_bold, 60, 84, home_row == 0 ? C_TEXT : C_DIM, AL_LEFT, 0, "%s", shelf_recent ? "Recent games" : "Your games");
                /* the shelf scrolls so the chosen game stays in view */
                if (cur) WANT(cur);
                left = 60.0f + (float)home_sel * (SHELF_W + SHELF_GAP);
                target = home_scroll_to;
                if (left - target < 60) target = left - 60;
                if (left + SHELF_BIG_W - target > SW - 60) target = left + SHELF_BIG_W - (SW - 60);
                home_scroll_to = target;
                home_scroll += (target - home_scroll) * 0.28f;
                if (fabsf(target - home_scroll) < 0.5f) home_scroll = target;
                for (k = 0; k < total; ++k) {
                    int big = k == home_sel, w = big ? SHELF_BIG_W : SHELF_W, h = big ? SHELF_BIG_H : SHELF_H;
                    int x = 60 + (int)k * (SHELF_W + SHELF_GAP) + (k > home_sel ? SHELF_BIG_W - SHELF_W : 0) - (int)home_scroll;
                    int y = SHELF_BOTTOM - h;
                    if (k < shelf_n) WANT(shelf[k]);
                    if (x + w < 0 || x > SW) continue;
                    hit(H_SHELF + (int)k, x, y, w, h);
                    if (big) { sx = x; sy = y; sw = w; shh = h; continue; }
                    if (k < shelf_n) tile(shelf[k], x, y, w, h, 1, &dl);
                    else library_card(x, y, w, h, lib_n);
                }
                if (sw) {
                    shadow(sx, sy, sw, shh, 18, 170);
                    if (home_row == 0) {
                        double pulse = 0.5 + 0.5 * sin(now / 230.0);
                        rrect(sx - 10, sy - 10, sw + 20, shh + 20, 26, with_alpha(C_ACCENT, 50 + (int)(60 * pulse)));
                        rrect(sx - 5, sy - 5, sw + 10, shh + 10, 21, C_WHITE);
                    }
                    if (cur) tile(cur, sx, sy, sw, shh, 1, &dl);
                    else library_card(sx, sy, sw, shh, lib_n);
                }
                /* the chosen game's name and state under the shelf */
                if (cur) {
                    int active = dl.app_id == cur->app_id && steam_download_active(dl.state);
                    char c[32];
                    text(f_big, 60, 398, C_TEXT, AL_LEFT, SW - 120, "%s", cur->name);
                    if (active) snprintf(c, sizeof(c), "Downloading %d%%", pct(&dl));
                    chip(60, 446, active ? c : cur->installed == 1 ? "Installed" : cur->installed == 2 ? "Paused" : "Not installed",
                         active ? C_ACCENT : cur->installed == 1 ? C_GOOD : cur->installed == 2 ? C_WARN : C_DIM);
                } else {
                    text(f_big, 60, 398, C_TEXT, AL_LEFT, 0, "Library");
                    text(f_small, 60, 448, C_DIM, AL_LEFT, 0, "All %zu games you own", lib_n);
                }
                /* news for the games on the shelf */
                text(f_bold, 60, 488, home_row == 1 ? C_TEXT : C_DIM, AL_LEFT, 0, "What's new");
                if (cards) {
                    float l2 = 60.0f + (float)card_sel * (CARD_W + 20), t2 = card_scroll_to;
                    if (l2 - t2 < 60) t2 = l2 - 60;
                    if (l2 + CARD_W - t2 > SW - 60) t2 = l2 + CARD_W - (SW - 60);
                    card_scroll_to = t2;
                    card_scroll += (t2 - card_scroll) * 0.28f;
                    if (fabsf(t2 - card_scroll) < 0.5f) card_scroll = t2;
                    for (k = 0; k < (size_t)cards; ++k) {
                        int x = 60 + (int)k * (CARD_W + 20) - (int)card_scroll;
                        const struct steam_game *g;
                        if (x + CARD_W < 0 || x > SW) continue;
                        g = find_game(feed[k].app);
                        news_card(H_CARD + (int)k, feed + k, g ? g->name : "", x, CARD_Y, CARD_W, CARD_H, home_row == 1 && (int)k == card_sel);
                    }
                } else if (feed_state == NEWS_FAILED) {
                    text(f_small, 60, 530, C_DIM, AL_LEFT, 0, "Couldn't get news from Steam. Check the internet connection.");
                } else if (feed_state == NEWS_READY || !shelf_n) {
                    text(f_small, 60, 530, C_DIM, AL_LEFT, 0, "No news for these games yet.");
                } else {
                    spinner(80, 545, 14);
                    text(f_small, 108, 545 - TTF_FontHeight(f_small) / 2, C_DIM, AL_LEFT, 0, "Getting news for these games");
                }
            }
            {
                static const char *const h[] = {"X", "Autorun", "Y", "All news", "-", "Menu", "+", "Exit", "A", "Open"};
                hint_bar(h, 5);
            }
            /* input */
            if (tap >= H_SHELF && tap < H_SHELF + (int)total && lib_n) {
                if (home_row == 0 && (size_t)(tap - H_SHELF) == home_sel) down |= HidNpadButton_A;
                else { home_row = 0; home_sel = (size_t)(tap - H_SHELF); }
            }
            if (tap >= H_CARD && tap < H_CARD + cards) {
                if (home_row == 1 && tap - H_CARD == card_sel) down |= HidNpadButton_A;
                else { home_row = 1; card_sel = tap - H_CARD; }
            }
            if (home_row == 0) {
                if ((down & HidNpadButton_AnyLeft) && home_sel > 0) --home_sel;
                if ((down & HidNpadButton_AnyRight) && home_sel + 1 < total) ++home_sel;
            } else {
                if ((down & HidNpadButton_AnyLeft) && card_sel > 0) --card_sel;
                if ((down & HidNpadButton_AnyRight) && card_sel + 1 < cards) ++card_sel;
            }
            if ((down & HidNpadButton_AnyDown) && cards && lib_n) home_row = 1;
            if (down & HidNpadButton_AnyUp) home_row = 0;
            if ((down & HidNpadButton_A) && lib_n) {
                if (home_row == 1 && card_sel < cards) {
                    article = feed[card_sel];
                    news_app = 0;
                    art_scroll = art_scroll_to = 0;
                    art_h = 0;
                    article_back = S_HOME;
                    screen = S_ARTICLE;
                } else if (cur) {
                    game = *cur;
                    steam_provider_inspect(p, game.app_id);
                    act_sig = -1;
                    game_row = game_post = 0;
                    game_scroll = game_scroll_to = 0;
                    game_back = S_HOME;
                    screen = S_GAME;
                } else screen = S_LIBRARY;
            }
            if (down & HidNpadButton_Y) { news_app = 0; news_sel = 0; news_scroll = news_scroll_to = 0; news_back = S_HOME; screen = S_NEWS; }
            if (down & HidNpadButton_X) { ar_back = S_HOME; screen = S_AUTORUN; ar_sel = 0; }
            if (down & HidNpadButton_Plus) {
                if (dl.app_id && steam_download_active(dl.state)) { confirm = C_EXIT_DL; back = S_HOME; screen = S_CONFIRM; dlg_sel = 0; }
                else quit = 1;
            }
        } else if (screen == S_NEWS) {
            /* a list of posts on the left, the chosen one on the right */
            const struct steam_game *ng = news_app ? find_game(news_app) : NULL;
            int n = (int)feed_n, k, y;
            if (news_sel >= n) news_sel = n ? n - 1 : 0;
            backdrop(n ? feed[news_sel].app : news_app, 110);
            top_bar(news_app ? (ng ? ng->name : "News") : "What's new", 1, dl_name, &dl);
            if (!n) {
                if (feed_state == NEWS_FAILED) {
                    text(f_big, SW / 2, 300, C_TEXT, AL_CENTER, 0, "Couldn't get news");
                    text(f_mid, SW / 2, 350, C_DIM, AL_CENTER, 0, "Steam's news server didn't answer. Check the internet connection.");
                } else if (feed_state == NEWS_READY || (!news_app && !shelf_n)) {
                    text(f_big, SW / 2, 300, C_TEXT, AL_CENTER, 0, "No news yet");
                    text(f_mid, SW / 2, 350, C_DIM, AL_CENTER, 0, "%s", news_app ? "Steam has no posts for this game." : "News shows up here for the games on your home screen.");
                } else {
                    spinner(SW / 2, 320, 30);
                    text(f_mid, SW / 2, 380, C_TEXT, AL_CENTER, 0, "Getting news");
                }
            } else {
                const struct news_item *it = feed + news_sel;
                const struct steam_game *g;
                char when[32];
                float target = news_scroll_to, ry = (float)(news_sel * 80);
                SDL_Rect old;
                if (ry < target) target = ry;
                if (ry + 80 - target > 550) target = ry + 80 - 550;
                news_scroll_to = target;
                news_scroll += (target - news_scroll) * 0.28f;
                if (fabsf(target - news_scroll) < 0.5f) news_scroll = target;
                old = clip_push(0, 92, 520, 556);
                for (k = 0; k < n; ++k) {
                    int ty = 96 + k * 80 - (int)news_scroll, f = k == news_sel;
                    if (ty + 80 < 92 || ty > 648) continue;
                    g = find_game(feed[k].app);
                    news_date(feed[k].date, when);
                    if (f) {
                        rrect(56, ty - 4, 448, 78, 16, C_ACCENT);
                        rrect(60, ty, 440, 70, 14, C_WHITE);
                    } else rrect(60, ty, 440, 70, 14, (SDL_Color){255, 255, 255, 18});
                    text(f_tiny, 80, ty + 10, f ? C_DARK : C_ACCENT, AL_LEFT, 280, "%s", news_app ? feed[k].label : g ? g->name : "");
                    text(f_tiny, 480, ty + 10, f ? C_DARK : C_FAINT, AL_RIGHT, 0, "%s", when);
                    text(f_bold, 80, ty + 34, f ? C_DARK : C_TEXT, AL_LEFT, 400, "%s", feed[k].title);
                    hit(H_NEWS + k, 60, ty < 92 ? 92 : ty, 440, 70);
                }
                clip_pop(old);
                g = find_game(it->app);
                news_date(it->date, when);
                rrect(530, 92, 690, 556, 20, C_PANEL);
                old = clip_push(530, 100, 690, 498);
                y = 116;
                y += text_wrap(f_big, 560, y, C_TEXT, 630, "%s", it->title) + 8;
                text(f_small, 560, y, C_DIM, AL_LEFT, 630, "%s%s%s%s%s", g ? g->name : "", g && when[0] ? "  \xC2\xB7  " : "", when,
                     it->label[0] ? "  \xC2\xB7  " : "", it->label);
                y += 40;
                text_wrap(f_small, 560, y, C_TEXT, 630, "%s", it->text[0] ? it->text : "This post has only pictures or video, which aren't shown here.");
                clip_pop(old);
                text(f_small, 560, 608, C_ACCENT, AL_LEFT, 0, "Press A to read all of it");
            }
            {
                static const char *const h[] = {"B", "Back", "-", "Menu", "A", "Read"};
                hint_bar(h, n ? 3 : 2);
            }
            if (tap >= H_NEWS && tap < H_NEWS + n) {
                if (tap - H_NEWS == news_sel) down |= HidNpadButton_A;
                else news_sel = tap - H_NEWS;
            }
            if ((down & HidNpadButton_AnyUp) && news_sel > 0) --news_sel;
            if ((down & HidNpadButton_AnyDown) && news_sel + 1 < n) ++news_sel;
            if (down & HidNpadButton_Plus) ask_exit = 1;
            if (down & HidNpadButton_B) screen = news_back;
            else if ((down & HidNpadButton_A) && n) {
                article = feed[news_sel];
                art_scroll = art_scroll_to = 0;
                art_h = 0;
                article_back = S_NEWS;
                screen = S_ARTICLE;
            }
        } else if (screen == S_ARTICLE) {
            /* one post, as plain text; pictures, video and links are left out */
            const struct steam_game *ag = find_game(article.app);
            char when[32];
            int y, view = 518;
            float maxs = art_h > view ? (float)(art_h - view) : 0;
            SDL_Rect old;
            if (down & HidNpadButton_AnyDown) art_scroll_to += 90;
            if (down & HidNpadButton_AnyUp) art_scroll_to -= 90;
            if (down & HidNpadButton_R) art_scroll_to += view - 60;
            if (down & HidNpadButton_L) art_scroll_to -= view - 60;
            if (art_scroll_to > maxs) art_scroll_to = maxs;
            if (art_scroll_to < 0) art_scroll_to = 0;
            art_scroll += (art_scroll_to - art_scroll) * 0.3f;
            if (fabsf(art_scroll_to - art_scroll) < 0.5f) art_scroll = art_scroll_to;
            backdrop(article.app, 90);
            top_bar(ag ? ag->name : "News", 1, dl_name, &dl);
            rrect(140, 84, 1000, 562, 20, C_PANEL);
            old = clip_push(140, 100, 1000, 530);
            y = 112 - (int)art_scroll;
            y += text_wrap(f_title, 180, y, C_TEXT, 920, "%s", article.title) + 10;
            news_date(article.date, when);
            text(f_small, 180, y, C_DIM, AL_LEFT, 920, "%s%s%s", when, when[0] && article.label[0] ? "  \xC2\xB7  " : "", article.label);
            y += 44;
            y += text_wrap(f_mid, 180, y, C_TEXT, 920, "%s", article.text[0] ? article.text : "This post has only pictures or video, which aren't shown here.") + 28;
            y += text_wrap(f_tiny, 180, y, C_FAINT, 920, "Pictures, video and links are left out, and long posts are cut short. The full post is in the Steam app.");
            art_h = y + (int)art_scroll - 112 + 16;
            clip_pop(old);
            if (maxs > 0) {
                int th = 500, kh = th * view / art_h < 40 ? 40 : th * view / art_h;
                rrect(1122, 110, 4, th, 2, (SDL_Color){255, 255, 255, 25});
                rrect(1122, 110 + (int)((th - kh) * (art_scroll / maxs)), 4, kh, 2, with_alpha(C_TEXT, 150));
            }
            {
                static const char *const h[] = {"L", "", "R", "Page", "B", "Back", "-", "Menu"};
                static const char *const h2[] = {"B", "Back", "-", "Menu"};
                if (maxs > 0) hint_bar(h, 4);
                else hint_bar(h2, 2);
            }
            if (down & HidNpadButton_Plus) ask_exit = 1;
            if (down & HidNpadButton_B) screen = article_back;
        } else if (screen == S_LOGS) {
            /* Crash logs: the logs go to a phone or computer on the same Wi-Fi,
             * only while this screen is open. */
            struct logshare_view lgv;
            if ((!lg_started || (Sint32)(now - lg_retry) >= 0)) {
                logshare_status(&lgv);
                if (!lg_started || (!lgv.running && lgv.error == 1)) {
                    u32 ip = 0;
                    if (!sys.nifm || R_FAILED(nifmGetCurrentIpAddress(&ip))) ip = 0;
                    logshare_start("sdmc:/switch/SteamNX", "sdmc:/atmosphere/crash_reports", ROOT "/logs", ip);
                    lg_started = 1;
                }
                lg_retry = now + 2000; /* look for Wi-Fi again in a moment */
            }
            logshare_status(&lgv);
            fill(0, 0, SW, SH, C_BG);
            ramp(0, 0, SW, 420, with_alpha(C_ACCENT, 26), 1, 1);
            top_bar("", 0, "", &dl);
            rrect(90, 88, 1100, 556, 28, (SDL_Color){24, 27, 34, 240});
            if (crashed && !root_set) text(f_big, 140, 128, C_TEXT, AL_LEFT, 600, "SteamNX closed unexpectedly");
            else text(f_title, 140, 120, C_TEXT, AL_LEFT, 600, "Crash logs");
            {
                int y = 182;
                y += text_wrap(f_small, 140, y, C_DIM, 560, "%s",
                               crashed && !root_set ? "The last time, SteamNX stopped without closing normally. You can send its logs to your phone or computer before signing in."
                                       : "Send SteamNX's and Autorun's logs, and a crash report if there is one, to your phone or computer.") + 16;
                if (lgv.running) {
                    y += text_wrap(f_small, 140, y, C_TEXT, 560, "On a phone or computer on the same Wi-Fi, scan the code or open this address:") + 8;
                    text(f_bold, 140, y, C_ACCENT, AL_LEFT, 560, "%s", lgv.url);
                    y += 44;
                    y += text_wrap(f_tiny, 140, y, C_FAINT, 560, "steamnx-logs.txt has what is on the card for the last game, SteamNX's last two logs, the game's own log from Autorun, Autorun's other logs%s in one file. Memory dumps and anything that looks like a sign-in token are left out. Only this address works, and only while this screen is open.",
                                   " and the crash reports since the last Play") + 10;
                    if (lgv.served) text(f_small, 140, y, C_GOOD, AL_LEFT, 560, "Sent %u file%s", lgv.served, lgv.served == 1 ? "" : "s");
                } else {
                    const char *why = lgv.error == 1 ? "Connect the Switch to Wi-Fi to send the logs. SteamNX looks again every few seconds."
                                    : lgv.error == 2 ? "Couldn't open a network port for the logs. Leave this screen and open it again."
                                    : lgv.error == 3 ? "Not enough memory to copy the logs." : lg_started ? "Sending stopped after too many wrong addresses. Open this screen again for a new address." : "Getting the logs ready...";
                    text_wrap(f_small, 140, y, C_WARN, 560, "%s", why);
                }
            }
            if (lgv.running) draw_qr(lgv.url, 795, 160, 300);
            else rrect(795, 160, 300, 300, 18, (SDL_Color){255, 255, 255, 18});
            list_row(H_ROW, 140, 560, 500, crashed && !root_set ? "Continue to sign-in" : "Back", 1, "", C_DIM);
            {
                static const char *const h[] = {"B", "Back", "A", "OK"};
                static const char *const h2[] = {"B", "Continue", "A", "OK"};
                hint_bar(crashed && !root_set ? h2 : h, 2);
            }
            if (tap == H_ROW) down |= HidNpadButton_A;
            if (down & HidNpadButton_Plus) ask_exit = 1;
            else if (down & (HidNpadButton_A | HidNpadButton_B)) {
                logshare_stop(); /* nothing is shared once this screen is left */
                lg_started = 0;
                if (!root_set) { steam_provider_set_root(p, ROOT); root_set = 1; screen = S_SIGNIN; }
                else screen = lg_back;
            }
        } else if (screen == S_CHAT) {
            /* Friends on the left, the chosen friend's messages on the right.
             * D-pad and A, B to go back; names and messages are other people's
             * text and are only shown, never opened or followed. */
            struct steam_chat_view cv;
            struct steam_chat_friend *cf = NULL;
            struct steam_chat_conversation *conv;
            int k, rows = 7, lx = 40, lw = 420, rx = 490, rw = 750, top = 100, row_h = 66;
            char line[160];
            steam_provider_chat_status(p, &cv);
            if (cv.generation != chat_gen) {
                size_t a, b;
                if (!steam_provider_chat_copy(p, &chat)) memset(&chat, 0, sizeof(chat));
                chat_gen = cv.generation;
                chat_hgen = -1;
                /* playing first, then online, then offline; by name inside each */
                chat_n = chat.n;
                for (a = 0; a < chat_n; ++a) chat_order[a] = a;
                for (a = 1; a < chat_n; ++a)
                    for (b = a; b > 0; --b) {
                        const struct steam_chat_friend *x = chat.f + chat_order[b - 1], *y = chat.f + chat_order[b];
                        int rx2 = x->app || x->game[0] ? 0 : x->state ? 1 : 2, ry2 = y->app || y->game[0] ? 0 : y->state ? 1 : 2;
                        if (rx2 < ry2 || (rx2 == ry2 && strcasecmp(x->name, y->name) <= 0)) break;
                        { size_t t = chat_order[b - 1]; chat_order[b - 1] = chat_order[b]; chat_order[b] = t; }
                    }
                /* keep the same friend chosen */
                for (a = 0; a < chat_n; ++a) if (chat.f[chat_order[a]].id == chat_id) { chat_sel = (int)a; break; }
            }
            if (chat_sel >= (int)chat_n) chat_sel = chat_n ? (int)chat_n - 1 : 0;
            if (chat_n) { cf = chat.f + chat_order[chat_sel]; chat_id = cf->id; } else chat_id = 0;
            fill(0, 0, SW, SH, C_BG);
            top_bar("Friends and chat", 1, dl_name, &dl);
            /* the friends list */
            rrect(lx, top, lw, rows * row_h + 16, 18, C_PANEL);
            if (!chat_n) {
                spinner(lx + 40, top + 44, 14);
                text_wrap(f_small, lx + 70, top + 30, C_DIM, lw - 90, "%s", cv.online ? "Getting your friends list from Steam..." : "Going online...");
            }
            if (chat_sel < chat_top) chat_top = chat_sel;
            if (chat_sel >= chat_top + rows) chat_top = chat_sel - rows + 1;
            for (k = 0; k < rows && chat_top + k < (int)chat_n; ++k) {
                const struct steam_chat_friend *f = chat.f + chat_order[chat_top + k];
                int y = top + 8 + k * row_h, on = chat_top + k == chat_sel, playing = f->app || f->game[0];
                SDL_Color dot = playing ? C_PLAY : f->state == 1 || f->state >= 5 ? C_ACCENT : f->state ? C_WARN : C_FAINT;
                static const char *const states[] = {"Offline", "Online", "Busy", "Away", "Snooze", "Looking to trade", "Looking to play", "Invisible"};
                if (on) rrect(lx + 8, y, lw - 16, row_h - 6, 12, chat_focus == 0 ? C_WHITE : with_alpha(C_WHITE, 40));
                rrect(lx + 22, y + 24, 12, 12, 6, dot);
                text(f_mid, lx + 46, y + 6, on && chat_focus == 0 ? C_DARK : C_TEXT, AL_LEFT, lw - 120, "%s", f->name[0] ? f->name : "Friend");
                if (playing) snprintf(line, sizeof(line), "Playing %s", f->game[0] ? f->game : "a game");
                else snprintf(line, sizeof(line), "%s", states[f->state < 8 ? f->state : 0]);
                text(f_tiny, lx + 46, y + 38, on && chat_focus == 0 ? C_DARK : C_DIM, AL_LEFT, lw - 120, "%s", line);
                if (f->unread) {
                    snprintf(line, sizeof(line), "%u", f->unread > 99 ? 99 : f->unread);
                    rrect(lx + lw - 58, y + 16, 34, 28, 14, C_ACCENT);
                    text(f_small, lx + lw - 41, y + 30 - TTF_FontHeight(f_small) / 2, C_WHITE, AL_CENTER, 0, "%s", line);
                }
                hit(H_FRIEND + k, lx + 8, y, lw - 16, row_h - 6);
            }
            /* the conversation */
            rrect(rx, top, rw, 544, 18, C_PANEL);
            conv = cf ? steam_chat_conversation(&chat, cf->id, 0) : NULL;
            if (!cf) {
                text_wrap(f_small, rx + 30, top + 30, C_DIM, rw - 60, "Opening chat shows you as Online to your friends. Chat closes when a game starts, because SteamNX closes then.");
            } else {
                int bottom = top + 470, y, i, n = conv ? (int)conv->n : 0, wrap = rw - 120;
                text(f_big, rx + 30, top + 18, C_TEXT, AL_LEFT, rw - 60, "%s", cf->name[0] ? cf->name : "Friend");
                if (chat_focus == 1 && cf->unread) steam_provider_chat_read(p, cf->id);
                if (chat_focus == 1 && chat_hist_asked != cf->id && !(conv && conv->history) && !cv.history_loading) {
                    if (steam_provider_chat_history(p, cf->id)) chat_hist_asked = cf->id;
                }
                /* heights, measured again only when the messages change */
                if (chat_hgen != (int)chat_gen || chat_hid != cf->id) {
                    for (i = 0; i < n; ++i) chat_h[i] = text_wrap(f_small, rx, -4000, C_TEXT, wrap, "%s", steam_chat_at(conv, (unsigned)i)->text) + 34;
                    chat_hgen = (int)chat_gen;
                    chat_hid = cf->id;
                }
                if (chat_up > n - 1) chat_up = n > 0 ? n - 1 : 0;
                {
                    SDL_Rect old = clip_push(rx, top + 64, rw, bottom - top - 64);
                    y = bottom;
                    for (i = n - 1 - chat_up; i >= 0 && y > top + 64; --i) {
                        const struct steam_chat_message *m = steam_chat_at(conv, (unsigned)i);
                        char when[32];
                        y -= chat_h[i];
                        news_date((long long)m->time, when);
                        text(f_tiny, m->mine ? rx + rw - 30 : rx + 30, y, m->mine ? C_ACCENT : C_DIM, m->mine ? AL_RIGHT : AL_LEFT, 0, "%s  %s",
                             m->mine ? "You" : (cf->name[0] ? cf->name : "Friend"), when);
                        text_wrap(f_small, m->mine ? rx + 90 : rx + 30, y + 22, C_TEXT, wrap, "%s", m->text);
                    }
                    clip_pop(old);
                }
                if (!n) text(f_small, rx + 30, top + 90, C_DIM, AL_LEFT, 0, "%s", cv.history_loading ? "Getting recent messages..." : "No messages yet.");
                if (cv.history_error && chat_hist_asked == cf->id && !n) text(f_tiny, rx + 30, top + 124, C_FAINT, AL_LEFT, 0, "Couldn't get recent messages (error %u).", cv.history_error);
                /* the write row */
                rrect(rx + 20, top + 482, rw - 40, 48, 14, chat_focus == 1 ? C_WHITE : with_alpha(C_WHITE, 30));
                text(f_mid, rx + 44, top + 506 - TTF_FontHeight(f_mid) / 2, chat_focus == 1 ? C_DARK : C_DIM, AL_LEFT, rw - 220, "%s",
                     cv.sending ? "Sending..." : "Write a message");
                if (cv.send_error && !cv.sending) text(f_tiny, rx + rw - 40, top + 506 - TTF_FontHeight(f_tiny) / 2, C_BAD, AL_RIGHT, 0, "Didn't send (error %u)", cv.send_error);
                hit(H_CHAT_WRITE, rx + 20, top + 482, rw - 40, 48);
            }
            {
                static const char *const h0[] = {"B", "Back", "A", "Open"};
                static const char *const h1[] = {"B", "Friends", "A", "Write"};
                hint_bar(chat_focus ? h1 : h0, 2);
            }
            /* input */
            if (tap >= H_FRIEND && tap < H_FRIEND + rows) { chat_sel = chat_top + tap - H_FRIEND; chat_focus = 1; chat_up = 0; }
            else if (tap == H_CHAT_WRITE && cf) { chat_focus = 1; down |= HidNpadButton_A; }
            if (down & HidNpadButton_Plus) ask_exit = 1;
            if (chat_focus == 0) {
                if ((down & HidNpadButton_AnyUp) && chat_sel > 0) { --chat_sel; chat_up = 0; }
                if ((down & HidNpadButton_AnyDown) && chat_sel + 1 < (int)chat_n) { ++chat_sel; chat_up = 0; }
                if ((down & (HidNpadButton_A | HidNpadButton_AnyRight)) && cf) { chat_focus = 1; chat_up = 0; }
                else if (down & HidNpadButton_B) screen = chat_back;
            } else {
                if (down & (HidNpadButton_B | HidNpadButton_AnyLeft)) chat_focus = 0;
                if (down & HidNpadButton_AnyUp) ++chat_up;
                if ((down & HidNpadButton_AnyDown) && chat_up > 0) --chat_up;
                if ((down & HidNpadButton_A) && cf && !cv.sending) {
                    char msg[STEAM_CHAT_TEXT] = "", title[96];
                    snprintf(title, sizeof(title), "Message to %s", cf->name[0] ? cf->name : "your friend");
                    /* sent only when the player types it and confirms the keyboard */
                    if (keyboard(title, NULL, msg, sizeof(msg)) && msg[0]) {
                        char clean[STEAM_CHAT_TEXT];
                        if (steam_chat_clean(clean, sizeof(clean), (const unsigned char *)msg, strlen(msg)) && !steam_provider_chat_send(p, cf->id, clean)) {
                            snprintf(toast, sizeof(toast), "The last message is still sending. Try again in a moment.");
                            toast_until = now + 3000;
                        }
                        chat_up = 0;
                        steam_secret_clear(clean, sizeof(clean));
                    }
                    steam_secret_clear(msg, sizeof(msg));
                }
            }
        } else if (screen == S_LAUNCH) {
            struct steam_cloud_view cv;
            const struct steam_game *lg = find_game(play_app);
            const char *step = "", *note = "";
            double frac = 0;
            char line[160];
            if (!lg && game.app_id == play_app) lg = &game;
            if (lg) WANT(lg);
            steam_provider_cloud_status(p, &cv);
            if (l_phase == L_SYNC) {
                if (cv.app_id == play_app && cv.state == STEAM_SYNC_WORKING) {
                    step = "Syncing cloud saves";
                    if (cv.total) {
                        unsigned d = cv.done < cv.total ? cv.done : cv.total;
                        frac = 0.55 * d / cv.total;
                        snprintf(line, sizeof(line), "%u of %u save files. B to cancel.", d, cv.total);
                    } else snprintf(line, sizeof(line), "Checking which saves changed. B to cancel.");
                    note = line;
                    if (down & HidNpadButton_B) screen = play_back; /* the sync goes on by itself */
                } else if (cv.app_id == play_app && cv.state == STEAM_SYNC_DONE) {
                    steplog("launch: cloud saves done after %u ms", (unsigned)(now - l_t0));
                    steam_provider_cloud_forget(p);
                    l_phase = L_CHECK;
                    frac = 0.55;
                    step = "Cloud saves synced";
                } else screen = S_CLOUD; /* a choice to make, or it couldn't sync */
            }
            if (l_phase == L_CHECK) {
                /* drawn once before the checks, which take a moment on the SD card */
                step = "Checking the game files";
                frac = 0.6;
                l_phase = L_CHECKING;
            } else if (l_phase == L_CHECKING) {
                char why[256] = "";
                step = "Checking the game files";
                frac = 0.62;
                /* a game's first start from SteamNX: the Fast preset, or Low for a big
                 * game (8 GB or more on the card, or Steam lists more memory than the
                 * Switch has), unless it has settings already */
                if (ar.job == AUTORUN_IDLE) {
                    char gdir[512] = "";
                    struct reqs_view rq;
                    int big, got, kind = autorun_kind_get(), machine = pe_machine(launch_exe);
                    steplog("launch: Autorun build %s (%s)", autorun_name[0] ? autorun_name : "unknown",
                                 kind == AUTORUN_BOX64 ? "Box64" : kind == AUTORUN_FEX ? "FEX" : kind == AUTORUN_NONE ? "not installed" : "unknown kind");
                    reqs_get(play_app, &rq);
                    steam_storage_directory(ROOT, play_app, gdir);
                    big = installed_size(gdir) >= 8ull << 30 || rq.ram_mb > 4096;
                    if ((got = perf_auto(launch_exe, big)))
                        steplog("perf: %s preset set for app %u", got == 2 ? "Low (big game)" : "Fast", (unsigned)play_app);
                    if (got == 2) snprintf(l_note, sizeof(l_note), "Big game: SteamNX set low settings to help it run. You can change them in Properties, Performance.");
                    if (perf_sync_box64(launch_exe)) steplog("perf: Box64 options file updated for app %u", (unsigned)play_app);
                    /* what would send the game straight to Autorun's menu */
                    if (l_engine || l_port) ; /* the carried engines and ports don't use Autorun */
                    else if (kind != AUTORUN_NONE && !autorun_ready(ROOT, machine == 64 ? 64 : 32, kind, perf_uses_box64(launch_exe), why, sizeof(why)))
                        steplog("launch: Autorun not ready");
                    else if (autorun_components_pending(ROOT) && !l_note[0])
                        snprintf(l_note, sizeof(l_note), "Autorun sets up its Windows components once first, then starts the game by itself.");
                }
                if (l_port && !why[0] && !port_file_ok(l_port, l_port_nro)) {
                    /* its file from its author's release first */
                    if (port_fetch_start(l_port, l_port_nro)) { l_phase = L_PORTDL; steplog("port: downloading %s for app %u", l_port->asset, (unsigned)play_app); }
                    else snprintf(why, sizeof(why), "Couldn't start downloading %s.", l_port->name);
                }
                else if (l_port) {
                    if (!why[0] && port_launch(l_port, play_app, launch_exe, l_port_nro, why, sizeof(why))) {
                        steam_cloud_mark_played(ROOT, play_app); /* its saves go up next time */
                        recent_add(play_app);
                        steplog("launch: checks done after %u ms, closing SteamNX", (unsigned)(now - l_t0));
                        l_phase = L_CLOSE;
                        launching = 1;
                    }
                }
                else if (ar.job != AUTORUN_IDLE) snprintf(why, sizeof(why), "Wait for the Autorun setup to finish.");
                else if (!why[0] && (l_engine ? engine_launch(l_engine, play_app, launch_exe, why, sizeof(why)) :
                                     l_forwarder ? forwarder_handover(launch_exe, why, sizeof(why)) : launch(launch_exe, why, sizeof(why)))) {
                    steam_cloud_mark_played(ROOT, play_app); /* its saves go up next time */
                    recent_add(play_app);
                    steplog("launch: checks done after %u ms, closing SteamNX", (unsigned)(now - l_t0));
                    l_phase = L_CLOSE;
                    launching = 1;
                }
                if (why[0]) {
                    steplog("launch: stopped: %s", why);
                    snprintf(toast, sizeof(toast), "%s", why);
                    toast_until = now + 6000;
                    screen = play_back;
                }
            }
            if (l_phase == L_PORTDL) {
                unsigned long long got = 0, all = 0;
                char why[256] = "", a[32], b[32];
                int r = port_fetch_poll(&got, &all, why, sizeof(why));
                if (!all) all = l_port ? l_port->size : 1;
                step = "Downloading the fan-made port";
                frac = 0.62 + 0.04 * (double)(got > all ? all : got) / (double)all;
                human(got, a); human(all, b);
                snprintf(line, sizeof(line), "%s from github.com/%s: %s of %s. B to cancel.", l_port ? l_port->name : "", l_port ? l_port->repo : "", a, b);
                note = line;
                if (down & HidNpadButton_B) port_fetch_cancel();
                if (r == 1) l_phase = L_CHECKING;
                else if (r < 0) {
                    steplog("launch: stopped: %s", why);
                    snprintf(toast, sizeof(toast), "%s", why);
                    toast_until = now + 8000;
                    screen = play_back;
                }
            }
            if (l_phase == L_CLOSE) {
                step = "Closing SteamNX";
                frac = 0.66;
                note = su.committing ? "Waiting for the SteamNX update to finish putting its files in place."
                     : ar.committing ? "Waiting for Autorun to finish installing." : l_note;
                quit = 1; /* waits by itself while an update is being put in place */
            }
            if (screen == S_LAUNCH) launch_screen(lg, play_app, step, frac, note);
            if (down & HidNpadButton_Plus) ask_exit = 1;
        } else if (screen == S_CLOUD) {
            /* Cloud saves before a game starts. Everything here works with the
             * D-pad and A, B to go back, or by touch. */
            enum { CL_SWITCH, CL_CLOUD, CL_LATER, CL_PLAY, CL_RETRY, CL_CANCEL };
            struct steam_cloud_view cv;
            const struct steam_game *cg = find_game(play_app);
            const char *gname = cg ? cg->name : game.app_id == play_app ? game.name : "this game";
            int rows[4], nrows = 0, k, y = 0, busy = 0;
            char line[256], sw[32], cl[32];
            steam_provider_cloud_status(p, &cv);
            backdrop(play_app, 200);
            if (cg) WANT(cg);
            top_bar("", 0, dl_name, &dl);
            fill(0, 0, SW, SH, (SDL_Color){0, 0, 0, 120});
            k = !(cl_note || st.state != STEAM_ONLINE || cv.app_id != play_app) &&
                (cv.state == STEAM_SYNC_WORKING || cv.state == STEAM_SYNC_DONE) ? 340 : 480; /* no choices: a shorter box */
            shadow(190, 120, 900, k, 28, 180);
            rrect(190, 120, 900, k, 28, (SDL_Color){30, 34, 42, 252});
            if (cl_note || st.state != STEAM_ONLINE || cv.app_id != play_app) {
                text(f_big, 240, 160, C_TEXT, AL_LEFT, 800, "Cloud saves can't sync right now");
                text_wrap(f_mid, 240, 214, C_DIM, 800, "%s",
                          dl.app_id && steam_download_active(dl.state)
                              ? "A download is running, and cloud saves sync only when it's done. If you play now, what the game saves goes up the next time SteamNX starts."
                          : st.state == STEAM_ONLINE
                              ? "Another game's saves are still syncing. Try again in a moment, or play now and what the game saves goes up the next time SteamNX starts."
                              : "SteamNX isn't connected to Steam. If you play now, what the game saves goes up the next time SteamNX starts.");
                rows[nrows++] = CL_PLAY;
                rows[nrows++] = CL_CANCEL;
            } else if (cv.state == STEAM_SYNC_WORKING) {
                busy = 1;
                spinner(256, 178, 18);
                text(f_big, 290, 160, C_TEXT, AL_LEFT, 760, "Syncing cloud saves");
                text_wrap(f_mid, 240, 214, C_DIM, 800, "Getting the saves for %s from Steam Cloud before it starts.", gname);
                if (cv.total) snprintf(line, sizeof(line), "%u of %u files", cv.done < cv.total ? cv.done : cv.total, cv.total);
                else snprintf(line, sizeof(line), "Checking which saves changed...");
                text(f_small, 240, 330, C_TEXT, AL_LEFT, 800, "%s", line);
                if (cv.total) {
                    rrect(240, 372, 800, 10, 5, (SDL_Color){255, 255, 255, 30});
                    rrect(240, 372, (int)(800.0 * (cv.done < cv.total ? cv.done : cv.total) / cv.total), 10, 5, C_ACCENT);
                }
                text_wrap(f_tiny, 240, 410, C_FAINT, 800, "Before anything is replaced, on this Switch or in the cloud, a copy is kept on the SD card.");
            } else if (cv.state == STEAM_SYNC_DONE) {
                if (!start_game) {
                    start_game = 1;
                    steam_provider_cloud_forget(p);
                    screen = play_back;
                }
                text(f_big, 240, 160, C_TEXT, AL_LEFT, 800, "Starting %s...", gname);
            } else if (cv.state == STEAM_SYNC_CHOOSE) {
                news_date(cv.switch_time, sw);
                news_date(cv.cloud_time, cl);
                text(f_big, 240, 150, C_TEXT, AL_LEFT, 800, "Which saves do you want to keep?");
                y = 198 + text_wrap(f_small, 240, 198, C_DIM, 800,
                    "The saves for %s changed on this Switch and in Steam Cloud since they last matched. Whichever you replace is copied to the SD card first.", gname);
                snprintf(line, sizeof(line), "This Switch: %s%s     Steam Cloud: %s%s", sw[0] ? sw : "unknown",
                         cv.switch_time > cv.cloud_time ? " (newer)" : "", cl[0] ? cl : "unknown", cv.cloud_time > cv.switch_time ? " (newer)" : "");
                text(f_small, 240, y + 8, C_TEXT, AL_LEFT, 800, "%s", line);
                rows[nrows++] = CL_SWITCH;
                rows[nrows++] = CL_CLOUD;
                rows[nrows++] = CL_LATER;
                rows[nrows++] = CL_CANCEL;
            } else {
                const char *why;
                switch (cv.error) {
                case STEAM_CLOUD_E_LIST: why = "Steam didn't send the list of cloud saves."; break;
                case STEAM_CLOUD_E_TOO_BIG: why = "This game's cloud saves are bigger than SteamNX handles (32 MB a file, 256 MB in all)."; break;
                case STEAM_CLOUD_E_BACKUP: why = "SteamNX couldn't keep a copy of the saves first, so nothing was changed. Check that the SD card has free space."; break;
                case STEAM_CLOUD_E_STOPPED: why = "The connection to Steam ended during the sync. Files already synced are kept."; break;
                case STEAM_CLOUD_E_DOWNLOAD: why = "Some cloud saves didn't download. The rest are done, and a copy of anything replaced is on the SD card."; break;
                case STEAM_CLOUD_E_UPLOAD: why = "Some saves didn't upload. SteamNX tries again the next time it starts."; break;
                case STEAM_CLOUD_E_STATE: why = "SteamNX couldn't write its sync record on the SD card."; break;
                default: why = "Something went wrong during the sync."; break;
                }
                text(f_big, 240, 160, C_TEXT, AL_LEFT, 800, "Cloud saves didn't sync");
                k = text_wrap(f_mid, 240, 214, C_DIM, 800, "%s", why);
                text(f_tiny, 240, 230 + k, C_FAINT, AL_LEFT, 0, "Error %u", cv.error);
                rows[nrows++] = CL_RETRY;
                rows[nrows++] = CL_PLAY;
                rows[nrows++] = CL_CANCEL;
            }
            if (cl_sel >= nrows) cl_sel = nrows ? nrows - 1 : 0;
            for (k = 0; k < nrows; ++k) {
                static const char *const label[] = {"Keep this Switch's saves", "Keep the cloud saves", "Decide later", "Play anyway", "Try again", "Cancel"};
                static const char *const tag[] = {"Uploads them", "Downloads them", "Play without syncing", "", "", ""};
                list_row(H_ROW + k, 240, 600 - 40 - (nrows - k) * 62, 800, label[rows[k]], k == cl_sel, tag[rows[k]], C_DIM);
            }
            {
                static const char *const h[] = {"B", "Back", "A", "OK"};
                static const char *const h2[] = {"B", "Back"};
                if (nrows) hint_bar(h, 2);
                else hint_bar(h2, 1);
            }
            if (tap >= H_ROW && tap < H_ROW + nrows) { cl_sel = tap - H_ROW; down |= HidNpadButton_A; }
            if (nrows && (down & HidNpadButton_AnyUp)) cl_sel = cl_sel ? cl_sel - 1 : nrows - 1;
            if (nrows && (down & HidNpadButton_AnyDown)) cl_sel = cl_sel + 1 < nrows ? cl_sel + 1 : 0;
            if (down & HidNpadButton_Plus) ask_exit = 1;
            if (down & HidNpadButton_B) {
                /* a sync under way goes on by itself; Play again picks it up */
                if (!busy) steam_provider_cloud_forget(p);
                screen = play_back;
            } else if ((down & HidNpadButton_A) && nrows && screen == S_CLOUD) {
                switch (rows[cl_sel]) {
                case CL_SWITCH:
                case CL_CLOUD:
                    cl_note = !steam_provider_cloud_sync(p, play_app, rows[cl_sel] == CL_SWITCH ? 1 : 2);
                    cl_sel = 0;
                    break;
                case CL_RETRY:
                    cl_note = !steam_provider_cloud_sync(p, play_app, 0);
                    cl_sel = 0;
                    break;
                case CL_LATER:
                case CL_PLAY:
                    steam_provider_cloud_forget(p);
                    start_game = 1;
                    screen = play_back;
                    break;
                default:
                    steam_provider_cloud_forget(p);
                    screen = play_back;
                    break;
                }
            }
        } else if (screen == S_CONFIRM) {
            static const char *const title[] = {"", "Log out?", "Uninstall this game?", "Delete the download?", "Verify and update?",
                                                "Not much free space", "This game needs Steam", "A download is running", "", "", ""};
            static const char *const msg[] = {
                "",
                "This deletes the saved sign-in from this Switch. Installed games stay on the SD card.",
                "Its folder on the SD card is deleted, including any saves the game keeps inside it.",
                "Everything downloaded so far for this game is removed.",
                "Every file is checked against Steam, and anything missing, damaged or out of date is downloaded. The game can't be played until it finishes. Files you added, like configs and launch options, are kept.",
                "There may not be enough free space on the SD card for this game. Install anyway?",
                "This game's program needs steam_api.dll to start, which talks to the Steam client. The Steam client can't run here, so the game will probably close or show a Steam error. Try anyway?",
                "What's downloaded is kept, and the download resumes when you open the game and choose Resume.",
                "", "", "",
            };
            static const char *const yes[] = {"", "Log out", "Uninstall", "Delete", "Verify", "Install anyway", "Play anyway", "Exit",
                                              "Start it there", "OK", "Play anyway", "Download anyway", "Play"};
            const int dyn = confirm >= C_FORWARDER32, one = confirm == C_INFO;
            const struct steam_game *bg = NULL;
            int cw, yw, cx;
            if (back == S_LIBRARY && tab >= 0 && tab_n[tab]) bg = lib + tab_list[tab][sel[tab] < tab_n[tab] ? sel[tab] : 0];
            else if (back == S_GAME || back == S_PROPS || back == S_EXES || back == S_PERF) bg = &game;
            backdrop(bg ? bg->app_id : 0, 200);
            if (bg) WANT(bg);
            top_bar("", 0, dl_name, &dl);
            fill(0, 0, SW, SH, (SDL_Color){0, 0, 0, 120});
            shadow(250, 180, 780, 340, 28, 180);
            rrect(250, 180, 780, 340, 28, (SDL_Color){30, 34, 42, 252});
            text(f_big, 290, 214, C_TEXT, AL_LEFT, 700, "%s", dyn ? dlg_title : title[confirm]);
            text_wrap(dyn ? f_small : f_mid, 290, 266, C_DIM, 700, "%s", dyn ? dlg_msg : msg[confirm]);
            yw = text_width(f_bold, yes[confirm]) + 64;
            cw = text_width(f_bold, "Cancel") + 64;
            cx = 990 - yw - 16 - cw;
            if (one) dlg_sel = 1;
            else focus_pill(H_DLG + 0, cx, 436, "Cancel", dlg_sel == 0, 0);
            focus_pill(H_DLG + 1, 990 - yw, 436, yes[confirm], dlg_sel == 1, 0);
            {
                static const char *const h[] = {"B", "Cancel", "A", "OK"};
                static const char *const h1[] = {"B", "Close", "A", "OK"};
                hint_bar(one ? h1 : h, 2);
            }
            if (tap == H_DLG || tap == H_DLG + 1) { dlg_sel = tap - H_DLG; down |= HidNpadButton_A; }
            if (down & HidNpadButton_AnyLeft) dlg_sel = 0;
            if (down & HidNpadButton_AnyRight) dlg_sel = 1;
            if ((down & HidNpadButton_B) || ((down & HidNpadButton_A) && dlg_sel == 0)) { screen = back; confirm = C_NONE; }
            else if (down & HidNpadButton_A) {
                char why[256] = "";
                enum confirm c = confirm;
                screen = back;
                confirm = C_NONE;
                switch (c) {
                case C_LOGOUT: steam_provider_logout(p); saved = 0; screen = S_SIGNIN; break;
                case C_UNINSTALL:
                    if (!steam_provider_uninstall(p, game.app_id)) snprintf(why, sizeof(why), "Couldn't uninstall right now.");
                    break;
                case C_DELETE_DL: steam_provider_cancel_download(p); break;
                case C_VERIFY:
                    if (dl.app_id && steam_download_active(dl.state)) { snprintf(why, sizeof(why), "Wait for the current download to finish first."); break; }
                    verify_game(p, game.app_id, why, sizeof(why));
                    break;
                case C_INSTALL_LOW:
                    if (steam_provider_install(p, game.app_id)) snprintf(dl_name, sizeof(dl_name), "%s", game.name);
                    else snprintf(why, sizeof(why), "Couldn't start the download right now.");
                    break;
                case C_LAUNCH_STEAMAPI:
                    if (ar.job != AUTORUN_IDLE) snprintf(why, sizeof(why), "Wait for the Autorun setup to finish.");
                    else { if (!play_app) play_app = game.app_id; want_play = 1; }
                    break;
                case C_EXIT_DL: quit = 1; break;
                case C_FORWARDER32:
                case C_STEAM_DRM:
                    if (ar.job != AUTORUN_IDLE) snprintf(why, sizeof(why), "Wait for the Autorun setup to finish.");
                    else { if (!play_app) play_app = game.app_id; l_forwarder = c == C_FORWARDER32 ? dlg_fwd : 0; l_engine = 0; want_play = 1; }
                    break;
                case C_INFO: break;
                case C_PORT:
                    if (dlg_port && port_for(game.app_id) == dlg_port) {
                        play_app = game.app_id; play_back = S_GAME;
                        l_port = dlg_port; l_engine = 0; l_forwarder = 0; want_play = 1;
                    }
                    break;
                case C_INSTALL_64:
                    if (dlg_low) { confirm = C_INSTALL_LOW; screen = S_CONFIRM; dlg_sel = 0; }
                    else if (steam_provider_install(p, game.app_id)) snprintf(dl_name, sizeof(dl_name), "%s", game.name);
                    else snprintf(why, sizeof(why), "Couldn't start the download right now.");
                    break;
                default: break;
                }
                if (why[0]) { snprintf(toast, sizeof(toast), "%s", why); toast_until = now + 6000; }
            }
        } else if (screen == S_UPDATE) {
            /* Update SteamNX itself from its GitHub releases. */
            enum { UP_INSTALL = 1, UP_CHECK = 2, UP_CANCEL = 3, UP_RESTART = 4 };
            int acts[2], nact = 0, x = 180, y, k, busy = su.job != SELF_IDLE;
            char a[32], b[32], label[96];
            const char *head;
            SDL_Color hc;
            fill(0, 0, SW, SH, C_BG);
            ramp(0, 0, SW, 420, with_alpha(C_ACCENT, 26), 1, 1);
            ramp(0, SH - 300, SW, 300, (SDL_Color){120, 90, 240, 22}, 1, 0);
            top_bar("Update SteamNX", 0, dl_name, &dl);
            shadow(120, 96, 1040, 528, 28, 140);
            rrect(120, 96, 1040, 528, 28, (SDL_Color){24, 27, 34, 240});
            text(f_title, 180, 130, C_TEXT, AL_LEFT, 0, "Update SteamNX");
            text_wrap(f_small, 180, 186, C_DIM, 920,
                      "New versions come from SteamNX's official GitHub releases. Nothing is downloaded until you choose Update, and the old copy is kept as SteamNX.nro.bak.");
            y = 250;
            if (su.installed_now) head = "Updated. Restart to use it", hc = C_GOOD;
            else if (su.job == SELF_CHECKING) head = "Looking for the newest release", hc = C_TEXT;
            else if (busy) head = su.job == SELF_DOWNLOADING ? "Downloading SteamNX" : "Putting the new version in place", hc = C_TEXT;
            else if (su.checked && su.newer) head = "Update available", hc = C_WARN;
            else if (su.checked) head = "Up to date", hc = C_GOOD;
            else head = "Not checked yet", hc = C_DIM;
            if (su.job == SELF_CHECKING) { spinner(x + 16, y + 18, 14); text(f_big, x + 46, y, hc, AL_LEFT, 860, "%s", head); }
            else text(f_big, x, y, hc, AL_LEFT, 900, "%s", head);
            y += 52;
            if (busy && su.job != SELF_CHECKING) {
                double frac = su.total ? (double)su.current / su.total : 0;
                if (frac > 1) frac = 1;
                progress(x, y, 920, 12, frac, su.committing ? C_WARN : C_ACCENT);
                human(su.current, a);
                human(su.total, b);
                if (su.total) text(f_small, x, y + 22, C_DIM, AL_LEFT, 0, "%s of %s", a, b);
                text(f_small, x + 920, y + 22, C_DIM, AL_RIGHT, 0, "%d%%", (int)(frac * 100));
                y += 92;
            } else {
                human(su.size, a);
                stat_col(x, y, "On this Switch", STEAMNX_VERSION);
                stat_col(x + 320, y, "Newest official release", su.checked ? su.latest : "Not checked yet");
                stat_col(x + 640, y, "Download size", su.checked ? a : "-");
                y += 74;
            }
            if (su.error[0]) y += text_wrap(f_small, x, y, su.quiet_error ? C_DIM : C_BAD, 920, "%s", su.error) + 10;
            (void)y;
            if (busy) { if (su.job == SELF_DOWNLOADING) acts[nact++] = UP_CANCEL; }
            else if (su.installed_now) acts[nact++] = UP_RESTART;
            else {
                if (su.checked && su.newer) acts[nact++] = UP_INSTALL;
                acts[nact++] = UP_CHECK;
            }
            if (up_sel >= nact) up_sel = nact ? nact - 1 : 0;
            for (k = 0, x = 180; k < nact; ++k) {
                if (acts[k] == UP_INSTALL) snprintf(label, sizeof(label), "Update to %s", su.latest);
                else snprintf(label, sizeof(label), "%s", acts[k] == UP_CHECK ? "Check again" : acts[k] == UP_RESTART ? "Restart SteamNX" : "Cancel");
                x += focus_pill(H_AR + k, x, 498, label, k == up_sel, acts[k] == UP_INSTALL || acts[k] == UP_RESTART) + 20;
            }
            if (su.checked)
                text_wrap(f_tiny, 180, 574, C_FAINT, 920, "The download is checked against the SHA-256 GitHub publishes for this release (%.16s...) and must be a Switch homebrew app before it replaces this one. Release notes: github.com/modforgeyt/SteamNX/releases", su.digest);
            else
                text_wrap(f_tiny, 180, 574, C_FAINT, 920, "The download is checked against the SHA-256 GitHub publishes for the release and must be a Switch homebrew app before it replaces this one. Releases: github.com/modforgeyt/SteamNX/releases");
            if (nact) {
                static const char *const h[] = {"B", "Back", "A", "Select"};
                hint_bar(h, 2);
            } else {
                static const char *const h[] = {"B", "Back"};
                hint_bar(h, 1);
            }
            if (tap >= H_AR && tap < H_AR + nact) { up_sel = tap - H_AR; down |= HidNpadButton_A; }
            if ((down & HidNpadButton_AnyLeft) && up_sel > 0) --up_sel;
            if ((down & HidNpadButton_AnyRight) && up_sel + 1 < nact) ++up_sel;
            if (down & HidNpadButton_B) screen = st.state == STEAM_ONLINE ? up_back : S_SIGNIN;
            else if ((down & HidNpadButton_A) && nact) {
                switch (acts[up_sel]) {
                case UP_INSTALL: self_update_install(); up_sel = 0; break;
                case UP_CHECK: self_update_check(); break;
                case UP_CANCEL: self_update_cancel(); break;
                case UP_RESTART: {
                    char args[600];
                    if ((size_t)snprintf(args, sizeof(args), "\"%s\"", su.nro) < sizeof(args) && R_SUCCEEDED(envSetNextLoad(su.nro, args))) quit = 1;
                    else { snprintf(toast, sizeof(toast), "Couldn't restart by itself. Exit and open SteamNX again from the Homebrew Menu."); toast_until = now + 6000; }
                    break;
                }
                }
            }
            if (down & HidNpadButton_Plus) ask_exit = 1;
        } else if (screen == S_AUTORUN) {
            /* Install or update Autorun, the Windows game runner. */
            enum { AR_INSTALL = 1, AR_CHECK = 2, AR_CANCEL = 3 };
            /* Autorun's main Windows files, looked at every two seconds, not every frame */
            static char ar_files_why[300];
            static int ar_files_missing;
            static Uint32 ar_files_at;
            if (!ar_files_at || (Sint32)(now - ar_files_at) >= 2000) {
                ar_files_missing = ar.present && !ar.recovery && ar.job == AUTORUN_IDLE &&
                                   !autorun_ready(ROOT, 32, AUTORUN_BOX64, 1, ar_files_why, sizeof(ar_files_why));
                ar_files_at = now | 1;
            }
            int acts[2], nact = 0, x = 180, y, k, busy = ar.job != AUTORUN_IDLE;
            char a[32], b[32], label[96];
            const char *head;
            SDL_Color hc;
            fill(0, 0, SW, SH, C_BG);
            ramp(0, 0, SW, 420, with_alpha(C_ACCENT, 26), 1, 1);
            ramp(0, SH - 300, SW, 300, (SDL_Color){120, 90, 240, 22}, 1, 0);
            top_bar("Autorun", 0, dl_name, &dl);
            shadow(120, 96, 1040, 528, 28, 140);
            rrect(120, 96, 1040, 528, 28, (SDL_Color){24, 27, 34, 240});
            text(f_title, 180, 130, C_TEXT, AL_LEFT, 0, "Autorun");
            text_wrap(f_small, 180, 186, C_DIM, 920,
                      "Autorun runs the Windows games. This app installs and updates it for you from its official GitHub releases, so it's the only thing you need to put on the SD card.");
            y = 250;
            if (ar.recovery) head = "Setup needs attention", hc = C_BAD;
            else if (ar.job == AUTORUN_CHECKING) head = "Looking for the newest release", hc = C_TEXT;
            else if (busy) head = ar.job == AUTORUN_DOWNLOADING ? "Downloading Autorun" : ar.committing ? "Installing Autorun" : "Getting ready to install", hc = C_TEXT;
            else if (!ar.present) head = "Not installed", hc = C_WARN;
            else if (ar.update) head = "Update available", hc = C_WARN;
            else head = "Installed", hc = C_GOOD;
            if (ar.job == AUTORUN_CHECKING) { spinner(x + 16, y + 18, 14); text(f_big, x + 46, y, hc, AL_LEFT, 860, "%s", head); }
            else text(f_big, x, y, hc, AL_LEFT, 900, "%s", head);
            y += 52;
            if (busy && ar.job != AUTORUN_CHECKING) {
                double frac = ar.total ? (double)ar.current / ar.total : 0;
                if (frac > 1) frac = 1;
                progress(x, y, 920, 12, frac, ar.committing ? C_WARN : C_ACCENT);
                human(ar.current, a);
                human(ar.total, b);
                if (ar.total) text(f_small, x, y + 22, C_DIM, AL_LEFT, 0, "%s of %s", a, b);
                text(f_small, x + 920, y + 22, C_DIM, AL_RIGHT, 0, "%d%%", (int)(frac * 100));
                if (ar.committing) text(f_small, x, y + 56, C_WARN, AL_LEFT, 0, "Don't turn off the Switch until this finishes.");
                y += 92;
            } else {
                human(ar.size, a);
                stat_col(x, y, "On this Switch", !ar.present ? "Nothing yet" : ar.installed[0] ? ar.installed : "Unknown version");
                stat_col(x + 320, y, "Newest official release", ar.checked ? ar.latest : "Not checked yet");
                stat_col(x + 640, y, "Download size", ar.checked ? a : "-");
                y += 74;
            }
            if (ar.error[0]) y += text_wrap(f_small, x, y, C_BAD, 920, "%s", ar.error) + 10;
            if (!busy && ar.present && !ar.recovery && ar_files_missing) {
                y += 4;
                note(x, &y, C_WARN, 920, ar_files_why);
            }
            if (!busy && ar.present && !ar.recovery) {
                y += 4;
                /* Quick setup is in Autorun's newer builds (with FEX), not in its released test build */
                note(x, &y, ar.installed_now ? C_WARN : C_DIM, 920,
                     autorun_kind_get() == AUTORUN_FEX
                         ? "Once, after the first install: open Autorun from the Homebrew Menu and run its Quick setup. It adds Autorun to the HOME menu so games get full memory, downloads the Windows DLLs games need, and offers the boot changes a few games need. This app doesn't do those for you."
                         : "Once, after the first install: open Autorun from the Homebrew Menu, and in its settings use Make an Autorun forwarder, so Autorun is on the HOME menu and games get full memory. Its Windows files come with this install. This app doesn't make the forwarder for you.");
            }
            /* actions */
            if (busy) { if (ar.job != AUTORUN_CHECKING && !ar.committing) acts[nact++] = AR_CANCEL; }
            else if (!ar.recovery) {
                if (!ar.present || ar.update || !ar.checked || ar_files_missing) acts[nact++] = AR_INSTALL;
                acts[nact++] = AR_CHECK;
            }
            if (ar_sel >= nact) ar_sel = nact ? nact - 1 : 0;
            for (k = 0, x = 180; k < nact; ++k) {
                if (acts[k] == AR_INSTALL) {
                    if (!ar.present) snprintf(label, sizeof(label), "Install Autorun");
                    else if (ar.update) snprintf(label, sizeof(label), "Update to %s", ar.latest);
                    else if (ar_files_missing) snprintf(label, sizeof(label), "Install again");
                    else snprintf(label, sizeof(label), "Install the newest");
                } else snprintf(label, sizeof(label), "%s", acts[k] == AR_CHECK ? "Check again" : "Cancel");
                x += focus_pill(H_AR + k, x, 498, label, k == ar_sel, acts[k] == AR_INSTALL) + 20;
            }
            if (ar.checked)
                text_wrap(f_tiny, 180, 574, C_FAINT, 920, "The download is checked against the SHA-256 GitHub publishes for this release (%.16s...) before anything is installed. Autorun is free software, LGPL-2.1+: github.com/autorunhq/autorun", ar.digest);
            else
                text_wrap(f_tiny, 180, 574, C_FAINT, 920, "The download is checked against the SHA-256 GitHub publishes for the release before anything is installed. Autorun is free software, LGPL-2.1+: github.com/autorunhq/autorun");
            if (nact) {
                static const char *const h[] = {"B", "Back", "A", "Select"};
                hint_bar(h, 2);
            } else {
                static const char *const h[] = {"B", "Back"};
                hint_bar(h, 1);
            }
            if (tap >= H_AR && tap < H_AR + nact) { ar_sel = tap - H_AR; down |= HidNpadButton_A; }
            if ((down & HidNpadButton_AnyLeft) && ar_sel > 0) --ar_sel;
            if ((down & HidNpadButton_AnyRight) && ar_sel + 1 < nact) ++ar_sel;
            if (down & HidNpadButton_B) screen = st.state == STEAM_ONLINE ? ar_back : S_SIGNIN;
            else if ((down & HidNpadButton_A) && nact) {
                switch (acts[ar_sel]) {
                case AR_INSTALL:
                    autorun_setup_install();
                    ar_sel = 0;
                    break;
                case AR_CHECK: autorun_setup_check(); break;
                case AR_CANCEL: autorun_setup_cancel(); break;
                }
            }
            if (down & HidNpadButton_Plus) ask_exit = 1;
        } else {
            struct steam_app_view av;
            struct steam_remove_view rv;
            char a[32], b[32], c[32];
            int installed, partial, removing, steamapi, runtime, acts[6], nact = 0, sig, x0 = 410, px = 60, pw = 700, oy = 0, x, y, k;
            int mine = dl.app_id == game.app_id;
            int active = mine && steam_download_active(dl.state);
            int stopped = mine && (dl.state == STEAM_DOWNLOAD_CANCELLED || dl.state == STEAM_DOWNLOAD_ERROR);
            int ready;
            uint64_t freeb, size_on_sd;
            const char *exe = info.exe, *dir = info.dir;
            /* What's on the SD card is looked at about once a second, not every
             * frame, to stay out of the way of a running download. */
            if (info.app != game.app_id || (Uint32)(now - info.at) > 1000 || info.dl_state != (int)dl.state) {
                memset(&info, 0, sizeof(info));
                info.app = game.app_id;
                info.at = now;
                info.dl_state = (int)dl.state;
                info.installed = steam_install_present(ROOT, game.app_id);
                if (info.installed) {
                    steam_storage_directory(ROOT, game.app_id, info.dir);
                    steam_install_executable(ROOT, game.app_id, info.exe);
                    info.size = installed_size(info.dir);
                    info.steamapi = info.exe[0] ? steam_api_use(info.exe) : STEAM_API_NONE;
                }
                info.partial = !info.installed && partial_download(game.app_id);
                info.runtime = is_file(RUNTIME);
                info.freeb = free_space();
            }
            installed = info.installed;
            partial = info.partial && !active && !stopped;
            steamapi = info.steamapi;
            runtime = info.runtime;
            freeb = info.freeb;
            size_on_sd = info.size;
            steam_provider_app_status(p, &av);
            steam_provider_remove_status(p, &rv);
            removing = rv.busy && rv.app_id == game.app_id;
            ready = av.app_id == game.app_id && av.state == 2;
            if (!installed && (screen == S_PROPS || screen == S_EXES || screen == S_PERF)) screen = S_GAME;
            WANT(&game);

            if (screen == S_GAME) {
                /* the game's art across the top with its name over it, a bar
                 * with Play, the details, and the game's updates and news
                 * under them; the page scrolls down to the news */
                float target = 0;
                if (game_post >= (int)feed_n) game_post = feed_n ? (int)feed_n - 1 : 0;
                if (!feed_n) game_row = 0;
                if (game_row == 1) {
                    int top = POSTS_Y + game_post * POST_PITCH;
                    target = game_scroll_to;
                    if (top + POST_H - target > SH - 72) target = (float)(top + POST_H - (SH - 72));
                    if (top - target < 110) target = (float)(top - 110);
                    if (target < 0) target = 0;
                }
                game_scroll_to = target;
                game_scroll += (target - game_scroll) * 0.28f;
                if (fabsf(target - game_scroll) < 0.5f) game_scroll = target;
                oy = -(int)game_scroll;
                backdrop(game.app_id, 255);
                ramp(0, 120 + oy, SW, 160, C_BG, 1, 0);
                fill(0, 280 + oy, SW, SH - 280 - oy, C_BG);
                shadow(60, 80 + oy, 120, 180, 14, 170);
                tile(&game, 60, 80 + oy, 120, 180, 0, &dl);
                text(f_title, 204, 120 + oy, C_TEXT, AL_LEFT, SW - 264, "%s", game.name);
            } else {
                backdrop(game.app_id, 255);
                ramp(0, 0, 1000, SH, (SDL_Color){10, 12, 16, 235}, 0, 1);
                top_bar("Properties", 0, dl_name, &dl);
                shadow(70, 104, 300, 450, 24, 170);
                tile(&game, 70, 104, 300, 450, 0, &dl);
                text(f_title, x0, 98, C_TEXT, AL_LEFT, 820, "%s", game.name);
            }

            if (screen == S_GAME) {
                /* what can be done now */
                if (removing) {
                } else if (active) { acts[nact++] = A_PAUSE; acts[nact++] = A_DELETE_DL; }
                else if (stopped) { if (!dl.stuck) acts[nact++] = A_RESUME; acts[nact++] = A_RESTART; acts[nact++] = A_DELETE_DL; }
                else if (installed) { acts[nact++] = A_PLAY; if (port_for(game.app_id)) acts[nact++] = A_PORT; acts[nact++] = A_PROPS; acts[nact++] = A_VERIFY; acts[nact++] = A_UNINSTALL; }
                else if (ready && av.windows) { acts[nact++] = partial ? A_RESUME_DL : A_INSTALL; if (partial) acts[nact++] = A_DELETE_DL; }
                if (!removing) acts[nact++] = A_NEWS;
                for (sig = nact, k = 0; k < nact; ++k) sig = sig * 11 + acts[k];
                if (sig != act_sig) { act_sig = sig; act_sel = 0; }
                if (act_sel >= nact) act_sel = nact ? nact - 1 : 0;

                /* chips */
                x = 204;
                if (ready) x += chip(x, 178 + oy, av.windows ? "Windows version" : "No Windows version", av.windows ? C_GOOD : C_WARN) + 10;
                x += chip(x, 178 + oy, installed ? "Installed" : active ? "Downloading" : (stopped || partial) ? "Paused" : "Not installed",
                          installed ? C_GOOD : active ? C_ACCENT : (stopped || partial) ? C_WARN : C_DIM) + 10;
                if (game.shared) x += chip(x, 178 + oy, "Steam Family", C_DIM) + 10;
                x += chip(x, 178 + oy, engine_of(game.app_id) ? engines[engine_of(game.app_id)].chip : "Starts with Autorun", C_ACCENT) + 10;
                if (port_for(game.app_id)) chip(x, 178 + oy, "Fan-made port", C_DIM);

                /* numbers */
                human(freeb, b);
                if (installed) {
                    const char *base = exe[0] ? strrchr(exe, '/') : NULL;
                    human(size_on_sd, a);
                    stat_col(800, 370 + oy, "Size on SD card", size_on_sd ? a : "Unknown");
                    stat_col(800, 430 + oy, "Free space", b);
                    stat_col(800, 490 + oy, "Program", base ? base + 1 : "None found");
                } else {
                    human(av.size, a);
                    stat_col(800, 370 + oy, "Download size", ready && av.windows ? a : "...");
                    stat_col(800, 430 + oy, "Free space", b);
                    if (active || stopped) snprintf(c, sizeof(c), "%d%%", pct(&dl));
                    stat_col(800, 490 + oy, active || stopped ? "Downloaded" : "Status", active || stopped ? c : partial ? "Partly downloaded" : "Not installed");
                }

                /* buttons */
                fill(0, 272 + oy, SW, 84, (SDL_Color){255, 255, 255, 8});
                x = 60;
                for (k = 0; k < nact; ++k)
                    x += focus_pill(H_ACT + k, x, 286 + oy, act_label[acts[k]], game_row == 0 && k == act_sel, k ? 0 : acts[0] == A_PLAY ? 2 : 1) + 16;

                /* the panel under the buttons */
                y = 370 + oy;
                rrect(px, y, pw, 220, 20, C_PANEL);
                y += 22;
                if (removing) {
                    spinner(px + 44, y + 18, 14);
                    text(f_big, px + 76, y, C_WARN, AL_LEFT, 0, "Uninstalling");
                } else if (active || stopped || (mine && dl.state == STEAM_DOWNLOAD_CLEANING)) {
                    double frac = dl.total ? (double)dl.downloaded / dl.total : 0;
                    human(dl.downloaded, a); human(dl.total, b); human((uint64_t)dl.bytes_per_second, c);
                    text(f_big, px + 24, y, active ? C_ACCENT : C_WARN, AL_LEFT, 0, "%s", download_state_name(dl.state));
                    if (dl.state == STEAM_DOWNLOAD_FILES) text(f_mid, px + pw - 24, y + 4, C_TEXT, AL_RIGHT, 0, "%s/s", c);
                    progress(px + 24, y + 50, pw - 48, 12, frac, active ? C_ACCENT : C_WARN);
                    text(f_small, px + 24, y + 74, C_DIM, AL_LEFT, 0, "%s of %s", a, b);
                    text(f_small, px + pw - 24, y + 74, C_DIM, AL_RIGHT, 0, "%d%%", (int)(frac * 100));
                    if (dl.file[0] && active) text(f_tiny, px + 24, y + 110, C_FAINT, AL_LEFT, pw - 48, "%s", dl.file);
                    if (stopped && dl.error != 3107) text_wrap(f_small, px + 24, y + 110, C_BAD, pw - 48, "%s", download_error(dl.error, game.shared));
                    else if (stopped) text(f_small, px + 24, y + 110, C_DIM, AL_LEFT, 0, "Paused. What's downloaded is kept.");
                } else if (installed) {
                    int ny;
                    text(f_big, px + 24, y, C_GOOD, AL_LEFT, 0, "Ready to play");
                    text(f_tiny, px + 24, y + 40, C_FAINT, AL_LEFT, pw - 48, "%s", dir);
                    ny = y + 72;
                    if (!exe[0]) note(px + 24, &ny, C_WARN, pw - 48, "No program to start was found. Pick one in Properties.");
                    else if (steamapi == STEAM_API_REQUIRED) note(px + 24, &ny, C_WARN, pw - 48, "This game needs the Steam client to start, so it probably won't run here.");
                    else if (steamapi == STEAM_API_OPTIONAL) note(px + 24, &ny, C_DIM, pw - 48, "This game ships Steam's library but doesn't need it to start. It may still look for Steam.");
                    reqs_notes(game.app_id, px + 24, &ny, pw - 48);
                    if (!runtime) note(px + 24, &ny, C_BAD, pw - 48, "Autorun isn't installed yet. Press Play to set it up.");
                    if (!full_memory()) note(px + 24, &ny, C_WARN, pw - 48, "Applet mode gives games less memory. Open this app by holding R while starting a game.");
                    if (ny == y + 72) note(px + 24, &ny, C_GOOD, pw - 48, engine_of(game.app_id) ? engines[engine_of(game.app_id)].about : "Starts through Autorun.");
                    if (port_for(game.app_id)) {
                        const struct port *pt = port_for(game.app_id);
                        char pl[220];
                        snprintf(pl, sizeof(pl), "A fan-made Switch port, %s by %s, can also play it: choose Fan-made port.", pt->name, pt->author);
                        note(px + 24, &ny, C_DIM, pw - 48, pl);
                    }
                } else if (partial) {
                    text(f_big, px + 24, y, C_WARN, AL_LEFT, 0, "Partly downloaded");
                    text_wrap(f_small, px + 24, y + 46, C_DIM, pw - 48, "Choose Resume download to carry on. What's already downloaded is kept and checked.");
                } else if (mine && dl.state == STEAM_DOWNLOAD_COMPLETE) {
                    text(f_big, px + 24, y, C_GOOD, AL_LEFT, 0, "Installed");
                } else if (av.app_id != game.app_id || av.state == 1) {
                    spinner(px + 44, y + 18, 14);
                    text(f_big, px + 76, y, C_TEXT, AL_LEFT, 0, "Checking with Steam");
                } else if (av.state == 3) {
                    if (av.error == 3005 || (game.shared && av.error == 1015)) text_wrap(f_mid, px + 24, y, C_BAD, pw - 48, "%s", download_error(av.error, game.shared));
                    else text_wrap(f_mid, px + 24, y, C_BAD, pw - 48, "Couldn't get this game's details from Steam (error %u).", av.error);
                } else if (!av.windows) {
                    text_wrap(f_mid, px + 24, y, C_WARN, pw - 48, "Steam has no Windows version of this game for your account. Autorun only runs Windows games.");
                } else {
                    int ny;
                    text(f_big, px + 24, y, C_TEXT, AL_LEFT, 0, "Not installed");
                    ny = y + 46 + text_wrap(f_small, px + 24, y + 46, C_DIM, pw - 48, "Install downloads it from Steam to the SD card. Then press Play to start it with Autorun.") + 10;
                    if (av.has64 && !strncmp(autorun_name, "nx-wow64-", 9))
                        note(px + 24, &ny, av.has32 ? C_DIM : C_WARN, pw - 48, av.has32
                             ? "Downloads the game's 32-bit version, the one Autorun here can start."
                             : "Only a 64-bit version, and Autorun here starts 32-bit games only, so it won't start.");
                    reqs_notes(game.app_id, px + 24, &ny, pw - 48);
                }
                if (rv.app_id == game.app_id && rv.error && !rv.busy) text(f_small, px + 24, 560 + oy, C_BAD, AL_LEFT, 0, "Uninstall failed (error %u).", rv.error);
                text_wrap(f_tiny, 800, 552 + oy, C_FAINT, 420, "No Steam Workshop: Workshop mods need the Steam client.");

                /* the game's updates and news */
                text(f_bold, 60, POSTS_Y - 36 + oy, game_row == 1 ? C_TEXT : C_DIM, AL_LEFT, 0, "Updates and news");
                if (feed_n) {
                    for (k = 0; k < (int)feed_n; ++k) {
                        int py = POSTS_Y + k * POST_PITCH + oy;
                        if (py + POST_H < 70 || py > SH - 62) continue;
                        post_row(H_NEWS + k, feed + k, 60, py, SW - 120, POST_H, game_row == 1 && k == game_post);
                    }
                } else if (feed_state == NEWS_FAILED) {
                    text(f_small, 60, POSTS_Y + oy, C_DIM, AL_LEFT, 0, "Couldn't get news from Steam. Check the internet connection.");
                } else if (feed_state == NEWS_READY) {
                    text(f_small, 60, POSTS_Y + oy, C_DIM, AL_LEFT, 0, "Steam has no posts for this game.");
                } else {
                    spinner(80, POSTS_Y + 14 + oy, 14);
                    text(f_small, 108, POSTS_Y + 14 + oy - TTF_FontHeight(f_small) / 2, C_DIM, AL_LEFT, 0, "Getting news");
                }
                if (oy < 0) fill(0, 0, SW, 76, C_BG);
                top_bar("", 1, dl_name, &dl);
                {
                    static const char *const h[] = {"B", "Back", "-", "Menu", "+", "Exit", "A", "Select"};
                    static const char *const h2[] = {"B", "Top", "-", "Menu", "+", "Exit", "A", "Read"};
                    hint_bar(game_row ? h2 : h, game_row || nact ? 4 : 3);
                }

                /* input */
                if (tap >= H_ACT && tap < H_ACT + nact) { game_row = 0; act_sel = tap - H_ACT; down |= HidNpadButton_A; }
                if (tap >= H_NEWS && tap < H_NEWS + (int)feed_n) {
                    if (game_row == 1 && tap - H_NEWS == game_post) down |= HidNpadButton_A;
                    else { game_row = 1; game_post = tap - H_NEWS; }
                }
                if (game_row == 1) {
                    if (down & HidNpadButton_AnyUp) { if (game_post > 0) --game_post; else game_row = 0; }
                    if ((down & HidNpadButton_AnyDown) && game_post + 1 < (int)feed_n) ++game_post;
                    if (down & HidNpadButton_B) game_row = 0;
                    else if ((down & HidNpadButton_A) && game_post < (int)feed_n) {
                        article = feed[game_post];
                        news_app = game.app_id;
                        art_scroll = art_scroll_to = 0;
                        art_h = 0;
                        article_back = S_GAME;
                        screen = S_ARTICLE;
                    }
                    down &= ~(u64)(HidNpadButton_A | HidNpadButton_B);
                } else if ((down & HidNpadButton_AnyDown) && feed_n) { game_row = 1; game_post = 0; down &= ~(u64)HidNpadButton_A; }
                if ((down & HidNpadButton_AnyLeft) && act_sel > 0 && game_row == 0) --act_sel;
                if ((down & HidNpadButton_AnyRight) && act_sel + 1 < nact && game_row == 0) ++act_sel;
                if (down & HidNpadButton_B) screen = game_back;
                else if ((down & HidNpadButton_A) && nact) {
                    switch (acts[act_sel]) {
                    case A_PAUSE: steam_provider_pause_download(p); break;
                    case A_DELETE_DL: confirm = C_DELETE_DL; back = S_GAME; screen = S_CONFIRM; dlg_sel = 0; break;
                    case A_RESUME:
                        if (!dl.stuck && steam_provider_install(p, game.app_id)) snprintf(dl_name, sizeof(dl_name), "%s", game.name);
                        break;
                    case A_RESTART: steam_provider_restart_download(p); break;
                    case A_PROPS: prop_sel = 0; screen = S_PROPS; break;
                    case A_VERIFY: confirm = C_VERIFY; back = S_GAME; screen = S_CONFIRM; dlg_sel = 1; break;
                    case A_UNINSTALL: confirm = C_UNINSTALL; back = S_GAME; screen = S_CONFIRM; dlg_sel = 0; break;
                    case A_NEWS: news_app = game.app_id; news_sel = 0; news_scroll = news_scroll_to = 0; news_back = S_GAME; screen = S_NEWS; break;
                    case A_PLAY:
                        if (ar.job != AUTORUN_IDLE) {
                            snprintf(toast, sizeof(toast), "Wait for the Autorun setup to finish.");
                            toast_until = now + 5000;
                        } else if (!runtime || ar.recovery) {
                            ar_back = S_GAME;
                            screen = S_AUTORUN;
                            ar_sel = 0;
                        } else if (!exe[0]) {
                            prop_sel = 1;
                            screen = S_PROPS;
                            snprintf(toast, sizeof(toast), "No program to start was found. Choose one here.");
                            toast_until = now + 5000;
                        } else {
                            char why[256] = "";
                            /* Quake III: a 720p preset, written only when the game has none. */
                            if (game.app_id == QUAKE3_APP) {
                                const char *base = strrchr(exe, '/');
                                char cur[256];
                                read_args(exe, cur);
                                if (base && !strcasecmp(base + 1, "quake3.exe") && !cur[0]) write_args(exe, QUAKE3_ARGS);
                            }
                            snprintf(launch_exe, sizeof(launch_exe), "%s", exe);
                            play_app = game.app_id;
                            play_back = S_GAME;
                            l_forwarder = 0;
                            l_port = NULL;
                            l_engine = engine_carried(game.app_id);
                            if (l_engine) want_play = 1;
                            else if ((pp = play_problem(exe, game.name, dlg_title, sizeof(dlg_title), dlg_msg, sizeof(dlg_msg), &dlg_fwd)))
                                { confirm = pp == 1 ? C_FORWARDER32 : pp == 2 ? C_INFO : C_STEAM_DRM; back = S_GAME; screen = S_CONFIRM; dlg_sel = pp == 2; }
                            else if (steamapi == STEAM_API_REQUIRED) { confirm = C_LAUNCH_STEAMAPI; back = S_GAME; screen = S_CONFIRM; dlg_sel = 0; }
                            else want_play = 1;
                            if (why[0]) { snprintf(toast, sizeof(toast), "%s", why); toast_until = now + 6000; }
                        }
                        break;
                    case A_PORT: {
                        /* a fan-made port, its own Play choice: what it is and who made it first */
                        const struct port *pt = port_for(game.app_id);
                        char nro[600] = "", gdir[512] = "", sz[32];
                        if (!pt) break;
                        steam_storage_directory(ROOT, game.app_id, gdir);
                        port_nro_path(pt, gdir, nro, sizeof(nro));
                        dlg_port = pt;
                        snprintf(launch_exe, sizeof(launch_exe), "%s", exe);
                        snprintf(l_port_nro, sizeof(l_port_nro), "%s", nro);
                        if (pt->place == PORT_COMPUTER && !port_file_ok(pt, nro)) {
                            snprintf(dlg_title, sizeof(dlg_title), "%s needs a step on a computer", pt->name);
                            snprintf(dlg_msg, sizeof(dlg_msg), "%s by %s is a fan-made Switch port of %s. %s It's at github.com/%s. "
                                     "Once its own steps put it at %s, this button starts it.", pt->name, pt->author, pt->game, pt->how, pt->repo, pt->built_nro);
                            confirm = C_INFO; back = S_GAME; screen = S_CONFIRM; dlg_sel = 1;
                        } else {
                            human(pt->size, sz);
                            snprintf(dlg_title, sizeof(dlg_title), "Play with %s?", pt->name);
                            if (pt->place == PORT_COMPUTER || port_file_ok(pt, nro))
                                snprintf(dlg_msg, sizeof(dlg_msg), "%s by %s is a fan-made Switch port that plays this game's own files. It isn't part of SteamNX and hasn't been tested on this Switch. "
                                         "SteamNX closes and starts it.", pt->name, pt->author);
                            else
                                snprintf(dlg_msg, sizeof(dlg_msg), "%s by %s is a fan-made Switch port that plays this game's own files. It isn't part of SteamNX and hasn't been tested on this Switch. "
                                         "SteamNX downloads it (%s) from its author's release %s at github.com/%s, checks it, then starts it. License: %s.",
                                         pt->name, pt->author, sz, pt->tag, pt->repo, pt->license);
                            confirm = C_PORT; back = S_GAME; screen = S_CONFIRM; dlg_sel = 0;
                        }
                        break;
                    }
                    case A_INSTALL:
                    case A_RESUME_DL:
                        /* a game with only a 64-bit Windows version, on an Autorun that runs 32-bit programs only: said before the download */
                        if (!partial && ready && av.arch == 64 && !av.has32 && (autorun_kind_get(), !strncmp(autorun_name, "nx-wow64-", 9))) {
                            snprintf(dlg_title, sizeof(dlg_title), "Only a 64-bit version");
                            snprintf(dlg_msg, sizeof(dlg_msg), "%s comes only as a 64-bit Windows program, and the Autorun on this Switch (%s) starts 32-bit programs only, "
                                     "so it won't start here. Download it anyway?", game.name, autorun_name);
                            dlg_low = av.size && freeb && av.size > freeb;
                            confirm = C_INSTALL_64; back = S_GAME; screen = S_CONFIRM; dlg_sel = 0;
                        }
                        else if (!partial && av.size && freeb && av.size > freeb) { confirm = C_INSTALL_LOW; back = S_GAME; screen = S_CONFIRM; dlg_sel = 0; }
                        else if (steam_provider_install(p, game.app_id)) snprintf(dl_name, sizeof(dl_name), "%s", game.name);
                        else { snprintf(toast, sizeof(toast), "Another download or removal is running. Wait for it to finish."); toast_until = now + 5000; }
                        break;
                    }
                }
            } else if (screen == S_PROPS) {
                static const char *const rows[] = {"Edit launch options", "Choose the program to start", "Clear launch options", "Performance"};
                size_t dl_len = strlen(dir);
                if (info.args_at != info.at) { read_args(exe, info.args); info.args_at = info.at; }
                text(f_big, x0, 156, C_ACCENT, AL_LEFT, 0, "Properties");
                rrect(x0, 204, 820, 176, 20, (SDL_Color){0, 0, 0, 110});
                human(size_on_sd, a);
                {
                    const char *labels[] = {"Size on SD card", "Folder", "Program", "Launch options"};
                    const char *values[4];
                    values[0] = size_on_sd ? a : "Unknown";
                    values[1] = dir;
                    values[2] = exe[0] && strlen(exe) > dl_len ? exe + dl_len + 1 : "None found";
                    values[3] = info.args[0] ? info.args : "None";
                    for (k = 0; k < 4; ++k) {
                        text(f_small, x0 + 24, 222 + k * 38, C_DIM, AL_LEFT, 0, "%s", labels[k]);
                        text(f_small, x0 + 230, 222 + k * 38, C_TEXT, AL_LEFT, 566, "%s", values[k]);
                    }
                }
                for (k = 0; k < 4; ++k)
                    list_row(H_ROW + k, x0, 396 + k * 60, 820,
                             (k == 2 && game.app_id == QUAKE3_APP) ? "Reset launch options to the 720p Quake III preset" : rows[k],
                             (size_t)k == prop_sel, k == 1 || k == 3 ? ">" : "", C_DIM);
                text_wrap(f_tiny, x0, 636, C_FAINT, 820, "Launch options are saved beside the program as <name>.args.txt for Autorun.");
                {
                    static const char *const h[] = {"B", "Back", "A", "Select"};
                    hint_bar(h, 2);
                }
                if (tap >= H_ROW && tap < H_ROW + 4) { prop_sel = (size_t)(tap - H_ROW); down |= HidNpadButton_A; }
                if ((down & HidNpadButton_AnyDown) && prop_sel < 3) ++prop_sel;
                if ((down & HidNpadButton_AnyUp) && prop_sel > 0) --prop_sel;
                if (down & HidNpadButton_B) screen = S_GAME;
                else if (down & HidNpadButton_A) {
                    if (prop_sel == 0 && exe[0]) {
                        char nw[256];
                        snprintf(nw, sizeof(nw), "%s", info.args);
                        if (keyboard("Launch options", info.args, nw, sizeof(nw)) && !write_args(exe, nw)) {
                            snprintf(toast, sizeof(toast), "Couldn't save the launch options."); toast_until = now + 5000;
                        }
                    } else if (prop_sel == 1) {
                        exe_count = 0;
                        find_exes(dir, 0);
                        exe_sel = 0;
                        screen = S_EXES;
                    } else if (prop_sel == 2 && exe[0]) {
                        write_args(exe, game.app_id == QUAKE3_APP ? QUAKE3_ARGS : "");
                    } else if (prop_sel == 3) {
                        if (!exe[0]) {
                            snprintf(toast, sizeof(toast), "Choose the program to start first."); toast_until = now + 5000;
                        } else { perf_sel = 0; perf_loaded = 0; screen = S_PERF; }
                    }
                }
            } else if (screen == S_PERF) {
                /* Left: one speed preset; right: graphics. Up and down move in a
                 * column, left and right switch columns. */
                enum { PR_DXVK = PERF_COUNT, PR_WINE, PR_CAP30, PR_FSR, PR_END };
                char why[200] = "";
                int dxvk_ok, cx = x0 + 420, focus, row;
                if (!perf_loaded) {
                    autorun_kind_get();
                    perf_read(exe, &perf);
                    perf_arch = pe_machine(exe);
                    perf_loaded = 1;
                }
                dxvk_ok = perf_arch == 64 ? is_dir(ROOT "/drive_c/dxvk64") : perf_arch == 32 ? is_dir(ROOT "/drive_c/dxvk") : 0;
                text(f_big, x0, 156, C_ACCENT, AL_LEFT, 0, "Performance");
                text(f_bold, x0, 204, C_DIM, AL_LEFT, 0, "Speed preset");
                text(f_bold, cx, 204, C_DIM, AL_LEFT, 0, "Graphics");
                for (k = 0; k < PERF_COUNT; ++k)
                    list_row(H_ROW + k, x0, 240 + k * 58, 400, perf_name(k), (size_t)k == perf_sel,
                             k == perf.preset ? "In use" : "", C_GOOD);
                list_row(H_ROW + PR_DXVK, cx, 240, 400, "DXVK (Vulkan)", perf_sel == PR_DXVK,
                         perf.d3d == PERF_D3D_DXVK || perf.d3d == PERF_D3D_DXVK_VKD3D ? "In use" : !dxvk_ok ? "Not installed" : "",
                         perf.d3d == PERF_D3D_WINE ? C_WARN : C_GOOD);
                list_row(H_ROW + PR_WINE, cx, 298, 400, "Wine Direct3D", perf_sel == PR_WINE, perf.d3d == PERF_D3D_WINE ? "In use" : "", C_GOOD);
                list_row(H_ROW + PR_CAP30, cx, 356, 400, "Cap at 30 fps", perf_sel == PR_CAP30, perf.cap30 ? "On" : "Off", perf.cap30 ? C_GOOD : C_DIM);
                list_row(H_ROW + PR_FSR, cx, 414, 400, "FSR upscaling", perf_sel == PR_FSR, perf.fsr ? "On" : "Off", perf.fsr ? C_GOOD : C_DIM);
                {
                    const char *about;
                    int y = 482;
                    focus = (int)perf_sel;
                    if (focus < PERF_COUNT) about = perf_about(focus);
                    else if (focus == PR_DXVK) about = dxvk_ok ? "Autorun's default: Direct3D 9 to 11 through Vulkan. Usually the fastest for 3D games."
                                                              : "Autorun's DXVK files aren't on the SD card. Get DXVK in Autorun's own settings first.";
                    else if (focus == PR_WINE) about = "Wine's own Direct3D over OpenGL. Try it if a game draws wrong or won't start with DXVK.";
                    else if (focus == PR_CAP30) about = "Steadier frame times in heavy games: 30 steady fps feels smoother than 25 to 40. Vulkan and DXVK games only.";
                    else about = "Set the game to a lower resolution and FSR 1.0 sharpens it up to the screen. Vulkan and DXVK games only.";
                    rrect(cx, y, 400, 118, 18, (SDL_Color){0, 0, 0, 110});
                    text_wrap(f_tiny, cx + 18, y + 14, C_TEXT, 364, "%s", about);
                }
                if (perf.preset == -1)
                    text_wrap(f_tiny, x0, 594, C_WARN, 820, "This game's speed settings were changed in Autorun's own menu. Picking a preset here replaces them.");
                else if (perf.preset == -2)
                    text_wrap(f_tiny, x0, 594, C_WARN, 820, "This game's settings file couldn't be read.");
                text_wrap(f_tiny, x0, 618, C_FAINT, 820, "Untested on a real Switch. Used the next time the game starts. Saved in Autorun's own files beside the program (<name>.wine-nx.txt, and <name>.box64.txt on Box64 builds).");
                {
                    static const char *const h[] = {"B", "Back", "A", "Use"};
                    hint_bar(h, 2);
                }
                if (tap >= H_ROW && tap < H_ROW + PR_END) { perf_sel = (size_t)(tap - H_ROW); down |= HidNpadButton_A; }
                row = perf_sel < (size_t)PERF_COUNT ? (int)perf_sel : (int)perf_sel - PR_DXVK;
                if (down & HidNpadButton_AnyDown) {
                    if (perf_sel < (size_t)PERF_COUNT) { if (perf_sel + 1 < (size_t)PERF_COUNT) ++perf_sel; }
                    else if (perf_sel + 1 < (size_t)PR_END) ++perf_sel;
                }
                if (down & HidNpadButton_AnyUp) {
                    if (perf_sel < (size_t)PERF_COUNT) { if (perf_sel > 0) --perf_sel; }
                    else if (perf_sel > (size_t)PR_DXVK) --perf_sel;
                }
                if ((down & HidNpadButton_AnyRight) && perf_sel < (size_t)PERF_COUNT) perf_sel = (size_t)(PR_DXVK + (row < PR_END - PR_DXVK ? row : PR_END - PR_DXVK - 1));
                if ((down & HidNpadButton_AnyLeft) && perf_sel >= (size_t)PERF_COUNT) perf_sel = (size_t)row;
                if (down & HidNpadButton_B) screen = S_PROPS;
                else if (down & HidNpadButton_A) {
                    if (perf_sel < (size_t)PERF_COUNT) {
                        if (perf_set_preset(exe, (int)perf_sel, why, sizeof(why)) && !why[0])
                            snprintf(why, sizeof(why), "%s is set. It's used the next time the game starts.", perf_name((int)perf_sel));
                    } else if (perf_sel == PR_DXVK || perf_sel == PR_WINE) {
                        int on = perf_sel == PR_DXVK;
                        if (on && !dxvk_ok) snprintf(why, sizeof(why), "DXVK isn't installed. Get DXVK in Autorun's own settings first.");
                        /* a game set to DXVK + VKD3D (Direct3D 12) stays so */
                        else if (!perf_set_d3d(exe, on ? (perf.d3d == PERF_D3D_DXVK_VKD3D ? PERF_D3D_DXVK_VKD3D : PERF_D3D_DXVK) : PERF_D3D_WINE))
                            snprintf(why, sizeof(why), "Couldn't save the graphics choice.");
                        else snprintf(why, sizeof(why), "%s is set. It's used the next time the game starts.", on ? "DXVK" : "Wine Direct3D");
                    } else if (perf_sel == PR_CAP30) {
                        if (!perf_set_cap30(exe, !perf.cap30)) snprintf(why, sizeof(why), "Couldn't save the frame cap.");
                        else snprintf(why, sizeof(why), "30 fps cap %s. It's used the next time the game starts.", perf.cap30 ? "off" : "on");
                    } else {
                        if (!perf_set_fsr(exe, !perf.fsr)) snprintf(why, sizeof(why), "Couldn't save the upscaling choice.");
                        else snprintf(why, sizeof(why), "FSR upscaling %s. It's used the next time the game starts.", perf.fsr ? "off" : "on");
                    }
                    perf_loaded = 0;
                    if (why[0]) { snprintf(toast, sizeof(toast), "%s", why); toast_until = now + 5000; }
                }
            } else { /* S_EXES */
                size_t first, dl_len = strlen(dir);
                text(f_big, x0, 156, C_ACCENT, AL_LEFT, 0, "Choose the program to start");
                if (!exe_count) text(f_mid, x0, 220, C_WARN, AL_LEFT, 0, "No .exe files were found in the game folder.");
                first = exe_sel >= 6 ? exe_sel - 5 : 0;
                for (i = first; i < (size_t)exe_count && i < first + 6; ++i)
                    list_row(H_ROW + (int)(i - first), x0, 208 + (int)(i - first) * 66, 820,
                             strlen(exes[i]) > dl_len ? exes[i] + dl_len + 1 : exes[i], i == exe_sel,
                             strcmp(exes[i], exe) ? "" : "In use", C_GOOD);
                {
                    static const char *const h[] = {"B", "Back", "A", "Use this one"};
                    hint_bar(h, 2);
                }
                if (tap >= H_ROW && tap < H_ROW + 6 && first + (size_t)(tap - H_ROW) < (size_t)exe_count) {
                    exe_sel = first + (size_t)(tap - H_ROW);
                    down |= HidNpadButton_A;
                }
                if ((down & HidNpadButton_AnyDown) && exe_sel + 1 < (size_t)exe_count) ++exe_sel;
                if ((down & HidNpadButton_AnyUp) && exe_sel > 0) --exe_sel;
                if (down & HidNpadButton_B) screen = S_PROPS;
                else if ((down & HidNpadButton_A) && exe_count) {
                    if (!steam_install_select_executable(ROOT, game.app_id, exes[exe_sel])) { snprintf(toast, sizeof(toast), "Couldn't save that choice."); toast_until = now + 5000; }
                    screen = S_PROPS;
                }
            }
            if ((down & HidNpadButton_Plus) && screen != S_CONFIRM) {
                if (active) { confirm = C_EXIT_DL; back = screen; screen = S_CONFIRM; dlg_sel = 0; }
                else quit = 1;
            }
        }

        if (screen != S_LOGS && lg_started) { logshare_stop(); lg_started = 0; }
        /* Play: the game's cloud saves first when signed in, then Autorun. */
        if (want_play) {
            struct steam_cloud_view cv;
            want_play = 0;
            l_t0 = now;
            l_note[0] = 0;
            steplog("launch: Play for app %u", (unsigned)play_app);
            covers_background(0); /* the network and the SD card for the game */
            steam_provider_cloud_status(p, &cv);
            cl_sel = 0;
            cl_note = 0;
            if (st.state == STEAM_ONLINE) {
                if (!(cv.app_id == play_app && cv.state == STEAM_SYNC_WORKING)) cl_note = !steam_provider_cloud_sync(p, play_app, 0);
                l_phase = L_SYNC;
                screen = cl_note ? S_CLOUD : S_LAUNCH;
            } else {
                l_phase = L_CHECK;
                screen = S_LAUNCH;
            }
        }
        if (start_game) { /* cloud saves are done or skipped */
            start_game = 0;
            l_phase = L_CHECK;
            screen = S_LAUNCH;
        }
        /* + leaves from every screen, asking first while a download runs. */
        if (ask_exit) {
            ask_exit = 0;
            if (screen != S_CONFIRM && dl.app_id && steam_download_active(dl.state)) { confirm = C_EXIT_DL; back = screen; screen = S_CONFIRM; dlg_sel = 0; }
            else if (screen != S_CONFIRM) quit = 1;
        }
        /* A new message while chat isn't on screen. */
        {
            struct steam_chat_view ncv;
            steam_provider_chat_status(p, &ncv);
            if (ncv.new_count != chat_seen) {
                if (screen != S_CHAT && ncv.new_from && screen != S_LAUNCH) {
                    snprintf(toast, sizeof(toast), "New message from a friend. Open Friends and chat in the menu to read it.");
                    toast_until = now + 5000;
                }
                chat_seen = ncv.new_count;
            }
        }
        /* Saves that changed on both sides, found after sign-in. */
        {
            struct steam_cloud_view cv;
            steam_provider_cloud_status(p, &cv);
            if (!cl_told && cv.waiting && (screen == S_HOME || screen == S_LIBRARY) && (Sint32)(toast_until - now) <= 0) {
                const struct steam_game *wg = find_game(cv.waiting_app);
                cl_told = 1;
                if (cv.waiting == 1 && wg) snprintf(toast, sizeof(toast), "The saves for %s changed here and in Steam Cloud. Press Play on it to choose which to keep.", wg->name);
                else snprintf(toast, sizeof(toast), "Saves for %u games changed here and in Steam Cloud. Press Play on each to choose which to keep.", cv.waiting);
                toast_until = now + 8000;
            }
        }

        /* Files are being swapped in: leaving now would only mean a rollback
         * at the next start, so it waits. */
        if (quit && su.committing) {
            quit = 0;
            snprintf(toast, sizeof(toast), "SteamNX is putting the new version in place. It takes a moment.");
            toast_until = now + 4000;
        }
        if (quit && ar.committing) {
            quit = 0;
            snprintf(toast, sizeof(toast), "Autorun is being installed. Don't turn off the Switch; it takes a moment.");
            toast_until = now + 4000;
        }
        if (menu_open) {
            static const char *const h[] = {"B", "Close", "A", "Select"};
            menu_anim += (1 - menu_anim) * 0.35f;
            if (menu_anim > 0.99f) menu_anim = 1;
            menu_draw(menu_anim, menu_sel);
            hint_bar(h, 2);
        } else menu_anim = 0;
        if (down) info.at = now - 2000; /* look at the SD card again after any button */
        if (toast[0] && (Sint32)(toast_until - now) > 0) toast_draw(toast);
        covers_want(want, (const char (*)[41])want_icon, nwant);
#undef WANT
        if ((int)screen != log_screen) { log_screen = (int)screen; steplog("main: screen %d", log_screen); }
        if ((Sint32)(now - log_alive) >= 5000) { log_alive = now; steplog("main: alive, frame %u, games %u", (unsigned)frame_no, (unsigned)lib_n); }
        if (lib_n) steplog_once("main: first frame with games drawn");
        SDL_RenderPresent(ren);
        steplog_once("main: first frame shown");
    }

    steplog("main: closing");
    /* Starting a game: the loading screen goes on while each part stops, and
     * the log says how long each took. */
#define CLOSING(frac, what)                                                                  \
    do {                                                                                     \
        if (launching) {                                                                     \
            const struct steam_game *lg = find_game(play_app);                              \
            steplog("launch: %s, %u ms after Play", what, (unsigned)(SDL_GetTicks() - l_t0)); \
            launch_screen(lg ? lg : game.app_id == play_app ? &game : NULL, play_app,        \
                          frac < 1 ? "Closing SteamNX" : "Starting with Autorun", frac,      \
                          frac < 1 ? l_note : "Autorun loads the game now. The screen can stay dark until the game shows its first picture."); \
            SDL_RenderPresent(ren);                                                          \
        }                                                                                    \
    } while (0)
    CLOSING(0.7, "closing");
    logshare_stop();
    self_update_stop(); /* a download is cancelled; a swap of the files finishes first */
    autorun_setup_stop(); /* a download is cancelled; an install is never left half done */
    CLOSING(0.75, "updaters stopped");
    /* Stops the Steam thread; a running download keeps what it verified. */
    steam_provider_destroy(p);
    CLOSING(0.9, "Steam connection closed");
    news_stop();
    reqs_stop();
    CLOSING(1.0, "handing over to Autorun");
    covers_stop();
    steplog("main: covers stopped");
#undef CLOSING
    ui_quit();
    free(lib);
    free(tab_list[0]);
    free(tab_list[1]);
    TTF_Quit();
    SDL_DestroyRenderer(ren);
    SDL_DestroyWindow(win);
    SDL_Quit();
    curl_global_cleanup();
    if (sys.nifm) nifmExit();
    if (sys.psm) psmExit();
    plExit();
    socketExit();
    remove(RUN_MARKER); /* closed normally */
#ifdef __SWITCH__
    /* Autorun's 32-bit forwarder: the console opens it once this app has closed.
     * The game waits for it in Autorun's run-next.txt. */
    if (launching && l_forwarder && R_FAILED(appletRequestLaunchApplication(l_forwarder, NULL))) remove(ROOT "/run-next.txt");
#endif
    return 0;
}
