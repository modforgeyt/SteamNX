# SteamNX

An unofficial Steam app for a modded Nintendo Switch, as a homebrew NRO (no
Linux). Sign in with the Steam app on your phone by QR code, see your library,
download your own games straight from Steam to the SD card, and start Windows
games through Autorun (formerly Wine-NX).

## What you need

- Wi-Fi, and free space on the SD card for Autorun (the Autorun screen
  shows its download size; Quick setup adds about 200 MB of DLLs) and the games.

## Install

1. Copy `SteamNX.nro` to `sdmc:/switch/SteamNX/`. If you had an older version, delete `sdmc:/switch/steam-library-nx/`; your games and sign-in stay in `sdmc:/switch/wine/`.
2. Start it from the Homebrew Menu by **holding R while starting a game**
   (full memory). The album/applet route works but games get less memory.
3. On first start the **Autorun** screen opens. Choose **Install Autorun**.
   The app gets the newest official release from
   https://github.com/autorunhq/autorun/releases, checks it, and installs it
   to `sdmc:/switch/wine/`. Don't turn the Switch off while it says
   Installing.
4. Once, after that first install: open **Autorun** from the Homebrew Menu
   and run its **Quick setup**. This app can't do these parts for you:
   - it adds Autorun to the HOME menu, so games get full memory;
   - it downloads the Windows DLLs games need (about 200 MB, from
     autorun-horizon-dlls);
   - it offers the boot changes a few games need (a Mesosphere build that
     allows low memory addresses). Those are system boot files, so they are
     left to Autorun to ask you about.

Later, **X** in the library (or **-** on the sign-in screen) opens the
Autorun screen. The app checks GitHub for a newer Autorun each time it starts
and tells you once when there is one; nothing is downloaded until you choose
Update.

## Use

1. The sign-in screen shows a QR code by itself. In the Steam phone app tap
   the shield (Steam Guard) > Scan a QR code, then approve. On the left, move
   with the D-pad (or tap) and press **A**: Stay signed in, New QR code,
   Play an installed game, Update SteamNX, Autorun and Exit. **Play an
   installed game** lists the games already on the SD card and starts one
   without signing in (downloads and updates still need sign-in). **X** switches Stay signed in. If you
   have a saved sign-in that SteamNX can't open, no new code is made until
   you choose New QR code.
2. **Home** shows **Recent games** (the games you started from this app,
   newest first; before you've started any, your installed games) with a
   **Library** card at the end, and **What's new** under it: news posts for
   those games. Up and down switch rows, **A** opens a game or a post, **Y**
   shows all news, **X** opens Autorun, **+** exits.
3. **-** (or the button at the top left) opens the side menu on any main
   screen: Home, Library, What's new, Autorun, Update SteamNX, Log out, Exit.
4. The library is a grid of covers. **L / R** switch between **Installed** and
   **Not installed**. Move with the D-pad or left stick (hold to scroll),
   **A** opens a game, **Y** searches, **B** clears the search (or goes back
   Home), **ZR** refreshes. Tiles show Installed, Paused, download progress
   and Family (shared through Steam Family). Touch works too: tap a tile to
   pick it, tap again to open it.
5. On a game page, move left and right between the buttons and press **A**.
   Press down to scroll to the game's **Updates and news** (patch notes,
   events) and **A** to read a post; **B** goes back to the top.
   - Not installed: **Install** (the page shows the download size and free
     space first), then **Pause**, **Resume**, **Start over**, **Delete
     download**. Leaving the app keeps what was downloaded; open the game and
     choose Resume download.
   - Installed: **Play** (hands the game to Autorun), **Properties** (size,
     folder, program to start, launch options), **Verify and update** (checks
     every file against Steam and fetches anything missing, damaged or
     newer), **Uninstall**, **News** (the game's posts as a list).
   The top bar shows the running download on every screen, plus the time,
   Wi-Fi and battery.
6. **Properties > Performance** picks a speed preset and the graphics path
   for one game. See "Every game you own" and "Performance" below.
7. **Controller:** every screen works with the D-pad or left stick, **A**,
   **B** to go back and **+** to exit (it asks first while a download runs).
   Handheld, attached or detached Joy-Cons and a Pro Controller all work,
   whichever player number the Switch gave them. Touch works too.

## Cloud saves

When you're signed in, **Play** first syncs the game's Steam Cloud saves:
saves that changed in the cloud (from your PC or Steam Deck) come down before
the game starts. SteamNX closes when the game starts, so what the game saves
goes up the next time SteamNX starts and you're signed in.

- If the saves changed both on the Switch and in the cloud, SteamNX asks:
  **Keep this Switch's saves**, **Keep the cloud saves** or **Decide later**
  (plays without syncing). It shows which side is newer.
- Before anything is replaced, on the Switch or in the cloud, a copy is kept
  in `sdmc:/switch/wine/steam/cloud-backups/<game number>/<date-time>/`
  (`switch/` and `cloud/`). The last 10 syncs that replaced something are kept.
- Nothing is ever deleted from Steam Cloud.
- It works for games that use Steam's automatic cloud saves (Steam Auto-Cloud,
  where Steam lists the save folders). Games that save through Steam itself
  (steam_api) need the Steam client and are left alone, and so are encrypted
  cloud files. Playing without signing in doesn't sync; those saves go up the
  next time you sign in.
- Limits: 32 MB a file, 256 MB a game.

## Every game you own

After sign-in the library first shows Steam's usual owned-games list, then
reads the account's licenses (the packages you bought, redeemed or claimed
for free) and adds any games and apps that list left out, with a
"Finding every game you own..." line at the top while it works.

- Included: every package you own for good, with its games, applications,
  demos, betas and mods. Steam Family games stay marked Family unless you
  also own them.
- Left out on purpose: free weekends and other time-limited licenses,
  subscriptions, expired, refunded, pending or locked licenses, and
  licenses owned by someone else. DLC, soundtracks, tools and videos are
  not shown as games.
- If Steam doesn't answer for some apps, the top line says how many and
  **ZR** tries again.
- If SteamNX stops while it is finding games, the next start skips that
  step once (the top line says so) and **ZR** tries it again. The marker for
  this is `sdmc:/switch/wine/steam/license-scan.running`.
- The library count includes games your Steam Family shares with you, so
  it can be much higher than the number of games you own yourself.
- What kind each app is (game, DLC...) is remembered in
  `sdmc:/switch/wine/steam/app-kinds.txt` (app numbers and names only) so
  later starts are quick. Delete it to check again.

## Performance

Games run inside Autorun, so the speed comes from how Autorun runs them, not
from SteamNX. **Performance** writes Autorun's own per-game files next to the
program. All presets are untested on a real Switch: try one, and go back to
**Autorun default** if the game gets worse or breaks.

- **Speed preset** writes `<name>.box64.txt` (Box64 settings; used only when
  Autorun runs the game with Box64, not FEX):
  - Autorun default: no file.
  - Faster: `BIGBLOCK=3` (suggested for Wine in Box64's guide), `FORWARD=512`.
  - Fastest: Faster plus `FORWARD=1024`, `SAFEFLAGS=0`, `WEAKBARRIER=2`,
    `X87DOUBLE=1`. Least accurate; some games crash or glitch.
  - Many threads: `BIGBLOCK=0`, `WAIT=0`, for Unity and other games with many
    threads.
  - Stable: stricter settings (`STRONGMEM=1`, `SAFEFLAGS=2`, no fast NaN or
    rounding, `CALLRET=0`). Slower, for games that crash.
  - Low memory: `PURGE=1`, for long sessions.
  If the game already has a `.box64.txt` of yours or Autorun's, it is kept
  as `.box64.txt.old` the first time.
- **Graphics** sets `d3d=dxvk` in `<name>.wine-nx.txt` (DXVK, Direct3D 8 to 11
  over Vulkan) or removes it (Wine's own Direct3D, Autorun's default). Other
  lines in that file are kept. DXVK needs Autorun's Windows DLLs installed.
- More speed is in Autorun itself: run its **Quick setup** for the Horizon-OC
  overclock, and its own per-game options (Y in Autorun's game list) for
  upscaling, frame generation and FEX instead of Box64.

## Updates

SteamNX looks for a newer version on start. When one is out it says so once;
choose **Update SteamNX** on the sign-in screen or in the menu (**−**), then **Update to …**.
Nothing is downloaded until you choose that. When it's done, choose
**Restart SteamNX**. The old copy is kept beside it as `SteamNX.nro.bak`; to
go back, delete `SteamNX.nro` and rename the `.bak` file to `SteamNX.nro`.

Releases are at github.com/modforgeyt/SteamNX/releases. Each release has
`SteamNX.nro` (what the app downloads) and `SteamNX-<version>.zip`.

## If it crashes

SteamNX writes what it is doing, one line per step, to
`sdmc:/switch/SteamNX/log.txt` (the run before is in `log-previous.txt`).
After a crash, send that file together with the newest file in
`sdmc:/atmosphere/crash_reports/` (or `sdmc:/atmosphere/fatal_errors/`).
The log holds only step names and numbers: no password, sign-in token,
account name or QR code.

## First test: Quake III Arena (AppID 2200)

1. Press R for Not installed, pick Quake III Arena, press A, then Install
   (the game page shows the exact size).
2. When it says Ready to play, choose Play. On first launch the app writes
   `quake3.args.txt` next to `quake3.exe` with a 720p full-screen preset
   (`+set r_mode -1 +set r_customwidth 1280 +set r_customheight 720 +set r_fullscreen 1`),
   only if you have no launch options yet. Change it in Properties.
3. If the original `quake3.exe` won't start, a fallback is Quake3e (a
   maintained version of the same engine) with your own Steam game files:
   https://github.com/ec-/Quake3e/releases (Windows x86 build into the same
   folder, then pick it in Properties > Choose the program to start).

Please report: did the QR sign-in work, did the library load, how fast was
the download, did Quake III reach its menu, and any error number shown.

## Next test: Undertale (AppID 391540, Steam Windows version)

PCGamingWiki says Undertale's Steam version has no DRM except Steam's own
`steam_api.dll`, which it lists as removable. This app leaves it in place. It's a
32-bit GameMaker game drawn with Direct3D 9; Autorun runs 32-bit games through
WoW64 and Box64 and draws Direct3D 9 through Wine's Direct3D or DXVK. It
hasn't been tried on a Switch yet.

1. Press R for Not installed, pick Undertale, press A, then Install.
2. When it says Ready to play, check the note on the game page. If it says the
   game ships Steam's library but doesn't need it to start, that matches
   PCGamingWiki. If it says it needs the Steam client, the app's check of the
   .exe disagrees: please report that.
3. Choose Play. Controls are the keyboard's: Z or Enter confirms, X or Shift
   goes back, C or Ctrl opens the menu.
4. If it shows a black screen or the controller does nothing, open Autorun,
   press + > Add game, choose the same .exe the game page shows, then in its
   options (Y) switch between Wine's Direct3D and DXVK, or set its controls.

Please report: did it reach the title screen, did it show a Steam message or
close straight away, and did sound and the controller work.

## What won't work

- The real Steam client doesn't run here, so games that need Steam running
  usually won't start. The app reads each game's .exe: if it imports
  `steam_api.dll` (Windows won't start it without the DLL), Play asks first;
  if the game only ships the DLL, the game page says it may still look for
  Steam.
- Steam Workshop isn't supported: most Workshop games load mods through the
  Steam client. No achievements or Steam friends/online. Cloud saves only
  for games that use Steam Auto-Cloud (see "Cloud saves").
- Only games with a Windows version can be installed and started.

## Where things go

- Games: `sdmc:/switch/wine/drive_c/Steam/<game>/` (Autorun's C: drive).
- Download work files: `sdmc:/switch/wine/steam/`.
- Cover pictures: `sdmc:/switch/wine/steam/covers/` (delete the folder to
  fetch them again).
- Error log (numbers only, no account data): `sdmc:/switch/wine/logs/`.
- Recent games list (game numbers only): `sdmc:/switch/wine/steam/recent.txt`.
- App kinds list (app numbers and names): `sdmc:/switch/wine/steam/app-kinds.txt`.
- Per-game speed files, beside each game's program: `<name>.box64.txt`,
  `<name>.wine-nx.txt` (and `<name>.box64.txt.old` for a kept copy).
- Autorun: `sdmc:/switch/wine/` (`wine-nx-runtime.nro` and its files). Its
  install record is `sdmc:/switch/wine/updates/installed-release`.
- SteamNX itself: `sdmc:/switch/SteamNX/SteamNX.nro`, the previous version
  as `SteamNX.nro.bak` after an update, and the step log `log.txt` /
  `log-previous.txt`.
- Cloud saves: each game's sync record `sdmc:/switch/wine/steam/cloud/<game
  number>.state` (file names and SHA-1s), `<game number>.played` until its
  saves go up, and the copies in `sdmc:/switch/wine/steam/cloud-backups/`.
- Saved sign-in, only if "Stay signed in" is Yes:
  `sdmc:/switch/wine/steam-session.vault`.

## Security

- No password is typed or stored. Sign-in is by QR with the Steam app.
- The saved sign-in (a Steam refresh token) is encrypted with AES-GCM using a
  key derived from this console's own hardware key. Copying the SD card to
  another device can't unlock it, but other homebrew running on this Switch
  could. **Log out** deletes it. Turn "Stay signed in" off on the sign-in
  screen to never save it. CorkDeck uses the same file, so if you also use
  CorkDeck, logging out in either app signs both out.
- All connections to Steam are HTTPS/WSS with certificate checks on. Every
  downloaded chunk is decrypted with the game's Steam depot key and checked
  by SHA-1 before it's written.
- Covers are fetched over HTTPS (certificate checks on) from Steam's public
  image server. The request holds only the game's number, never your account
  or sign-in. Each picture is size-checked before it is decoded (at most
  1.5 MB and 2048 pixels a side).
- News comes from Steam's public news feed
  (`api.steampowered.com/ISteamNews/GetNewsForApp`) over HTTPS with
  certificate checks on, no redirects and a 256 KB size limit. The request
  holds only the game's number, never your account or sign-in. Posts are
  shown as plain text: HTML, BBCode, pictures, video and links are stripped,
  nothing in a post is opened or run, and news is kept in memory only.
- Cloud saves use your own signed-in session. File transfers go only to the
  storage address Steam gives for each file, over HTTPS with certificate
  checks on, no redirects; those signed addresses are never logged. Each
  downloaded file must match the SHA-1 Steam lists for it. A file name from
  Steam is used only if it is under one of the save folders Steam's own rules
  name (AppData, Documents, Saved Games or the game's folder) with no `..`,
  drive or absolute path. A copy of anything about to be replaced is kept
  first, and nothing is deleted in the cloud.
- The app downloads only games your account (or your Steam Family) owns. It
  contains no DRM bypass and no steam_api replacement.
- Autorun is installed with Autorun's own updater and installer code. The
  app asks GitHub for the latest release of autorunhq/autorun (drafts and
  pre-releases are refused) and accepts only a zip downloaded from that
  repository's release links over HTTPS. The zip must match the SHA-256
  GitHub publishes for it, or nothing is installed. The installer only
  writes inside `sdmc:/switch/wine/`, refuses any path with `..`, absolute
  paths, links or files outside that folder, keeps your own settings files,
  and keeps a journal: if the install fails or the Switch turns off, the
  next start undoes it (or puts the old Autorun back for an update).

- SteamNX updates itself only from the latest release of modforgeyt/SteamNX
  on GitHub (drafts and pre-releases are refused), over HTTPS with
  certificate checks on. It takes only the asset named exactly `SteamNX.nro`
  from that repository's release links, which must match the SHA-256 GitHub
  publishes for it and start like a Switch homebrew app, or it is deleted and
  nothing changes. The old copy is kept as `SteamNX.nro.bak`. Nothing runs
  until you choose Restart.

## Build

With Docker:

    docker run --rm -v "$PWD":/src -w /src devkitpro/devkita64 make -j8

Or with devkitPro installed, `make` with these portlibs: switch-sdl2,
switch-sdl2_ttf, switch-sdl2_image, switch-curl, switch-wslay, switch-zstd, switch-liblzma,
switch-zlib, switch-mbedtls, switch-libminizip.

Installer tests (Linux, needs libminizip-dev, libcurl and OpenSSL dev
packages) were run with AddressSanitizer: fresh install, update, keeping user
files, refusing bad zips, and undoing a cut-off install.

Screenshots: `sh preview/build-preview.sh` (Linux, needs libsdl2-dev,
libsdl2-ttf-dev, libsdl2-image-dev and Python Pillow). The preview uses
sample data and made-up cover art from `preview/sample-art.py`, and never
contacts Steam.

To publish a version: set `APP_VERSION` in the Makefile, build, then make a
GitHub release tagged `v<version>` (for example `v1.0.1`) with `SteamNX.nro`
as an asset, named exactly that, so the in-app updater finds it. Leave
GitHub's "Set as a pre-release" box unticked: GitHub doesn't show
pre-releases as the latest release, so the updater wouldn't see it.

Version numbers: a big update raises the middle number (1.0.0 to 1.1.0) and a
bug fix raises the last one (1.0.0 to 1.0.1). A beta counts as older than the
release with the same numbers (`v1.0.0-beta` < `v1.0.0` < `v1.0.1`).

License: the code is LGPL-2.1-or-later (LICENSE-LGPL-2.1); the repository is published under GPL-3.0 (LICENSE). See NOTICE.md.
