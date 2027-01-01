# SteamNX guide

An unofficial Steam app for a modded Nintendo Switch, as a homebrew NRO (no
Linux). Sign in with the Steam app on your phone by QR code, see your library,
download your own games straight from Steam to the SD card, and start Windows
games through Autorun (formerly Wine-NX).

## What you need

- Wi-Fi, and free space on the SD card for Autorun (the Autorun screen
  shows its download size; on newer Autorun builds, Quick setup adds about
  200 MB of DLLs) and the games.

## Install

1. Copy `SteamNX.nro` to `sdmc:/switch/SteamNX/`. If you had an older version, delete `sdmc:/switch/steam-library-nx/`; your games and sign-in stay in `sdmc:/switch/wine/`.
2. Start it from the Homebrew Menu by **holding R while starting a game**
   (full memory). The album/applet route works but games get less memory.
3. On first start the **Autorun** screen opens. Choose **Install Autorun**.
   The app gets the newest official release from
   https://github.com/autorunhq/autorun/releases, checks it, and installs it
   to `sdmc:/switch/wine/`. Don't turn the Switch off while it says
   Installing.
4. Once, after that first install: open **Autorun** from the Homebrew Menu.
   On Autorun's released test build, use **Make an Autorun forwarder** in its
   settings, so Autorun is on the HOME menu and games get full memory; its
   Windows files come with the install. Newer Autorun builds have a **Quick
   setup** instead, which also downloads the Windows DLLs (about 200 MB) and
   offers boot changes a few games need. This app doesn't do these for you.
   Before each Play, SteamNX checks that Autorun's main Windows files are on
   the card and tells you if they aren't.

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
   screen: Home, Library, Friends and chat, What's new, Autorun, Update
   SteamNX, Crash logs, Log out, Exit.
4. The library is a grid of covers. **L / R** switch between **Installed** and
   **Not installed**. Move with the D-pad or left stick (hold to scroll),
   **A** opens a game, **Y** searches, **B** clears the search (or goes back
   Home), **ZR** refreshes. Tiles show Installed, Paused, download progress
   and Family (shared through Steam Family). Touch works too: tap a tile to
   pick it, tap again to open it. Covers load several at a time, and the rest
   of the library's covers are prepared in the background (paused while a
   game downloads), so scrolling finds them ready.
5. On a game page, move left and right between the buttons and press **A**.
   Press down to scroll to the game's **Updates and news** (patch notes,
   events) and **A** to read a post; **B** goes back to the top.
   - Not installed: **Install** (the page shows the download size and free
     space first), then **Pause**, **Resume**, **Start over**, **Delete
     download**. Leaving the app keeps what was downloaded; open the game and
     choose Resume download.
   - Before you install, the page says what Steam's store lists that stops a
     game here: a minimum memory above the Switch's 4 GB, Valve Anti-Cheat,
     or an account with the game's maker.
   - Installed: **Play** (hands the game to Autorun), **Properties** (size,
     folder, program to start, launch options), **Verify and update** (checks
     every file against Steam and fetches anything missing, damaged or
     newer), **Uninstall**, **News** (the game's posts as a list).
   The top bar shows the running download on every screen, plus the time,
   Wi-Fi and battery.
6. **Properties > Performance** picks a speed preset and the graphics path
   for one game. See "Every game you own" and "Performance" below.
7. **Play** opens a loading screen with the game's art and a bar that follows
   the real steps: syncing cloud saves, checking the game files, then closing
   SteamNX. Then Autorun loads the game; the screen can stay dark until the
   game draws its first picture, because Autorun has no loading screen of its
   own.
8. **Friends and chat** (in the side menu) lists your Steam friends with who
   is online or playing, and one-to-one messages with recent history. Up and
   down pick a friend, **A** opens the conversation, **A** again writes a
   message with the Switch keyboard, up and down scroll, **B** goes back.
   Opening it shows you as Online to your friends. A message goes out only
   when you type it and confirm the keyboard. Chat closes when a game starts,
   because SteamNX closes then. Group chats, voice, pictures and invites
   aren't supported.
9. **Controller:** every screen works with the D-pad or left stick, **A**,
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

Games run inside Autorun, so their speed comes from how Autorun runs them.
**Properties > Performance** writes Autorun's own per-game settings file,
`<name>.wine-nx.txt` beside the program, with the same keys Autorun's own
per-game menu uses; any other lines in it are kept. None of this has been
tried with a game on a real Switch yet: if a game gets worse or breaks, pick
**Autorun default** (or **Compatible**).

- **Low (big games)**: the first time you play a big game (8 GB or more on
  the card, or a minimum memory above 4 GB on Steam's store page), SteamNX
  sets **Low memory** instead of Fast, turns on **FSR upscaling** and **Cap
  at 30 fps** unless the game's file already says otherwise, and for Unity
  and Source games with no launch options yet asks for a 960x540 picture
  with their own documented options (`-screen-width 960 -screen-height 540
  -screen-fullscreen 1`, or `-w 960 -h 540`) in `<name>.args.txt`, which FSR
  scales up. If the game doesn't start or looks wrong, pick another preset
  and clear the launch options in Properties. Texture quality is in each
  game's own settings menu; SteamNX doesn't change it.
- **Fast** is set the first time you play a game from SteamNX, unless you
  already picked a preset or the game has speed settings from Autorun's menu:
  `sync=horizon` (Autorun's faster thread waits), `lazy-file-views=1`
  (faster loading: only the parts of files the game uses) and
  `FEX_MAXINST=5000` (bigger blocks of translated code).
- **Fastest**: Fast with `FEX_MAXINST=10000` and FEX's second lookup cache on
  (`FEX_DISABLEL2CACHE=0`), for fewer stutters. Uses more memory.
- **Compatible**: exact x86 memory order (`FEX_TSOENABLED=1`), checks for code
  that changes itself (`FEX_SMCCHECKS=mtrack`) and full x87 math. Slower,
  for games that crash, freeze or draw wrong.
- **Box64**: runs the game with Box64 instead of FEX (`cpu=box64`), with
  Box64's bigger blocks for Wine games in `<name>.box64.txt`. A `.box64.txt`
  of your own is kept as `.box64.txt.old`.
- **Low memory**: smaller blocks and caches, for big games that close after a
  while.
- **Autorun default** removes SteamNX's settings and stays that way.
- **Graphics**: **DXVK (Vulkan)** is Autorun's default for Direct3D 9 to 11
  (a game set to DXVK + VKD3D for Direct3D 12 stays so); **Wine Direct3D**
  (`d3d=wine`) is for games that draw wrong with DXVK. **Cap at 30 fps**
  (`frame-limit=30`) gives steadier frame times in heavy games, and **FSR
  upscaling** (`upscaling=fsr`) sharpens a game you set to a lower resolution.
  Both work for Vulkan and DXVK games only.
- Which settings work depends on the Autorun on the card. Autorun's released
  test build runs games with **Box64** and starts them in Wine Direct3D unless
  `d3d=dxvk` is set. There **Fast** (set on a game's first Play) keeps
  Autorun's own Box64 settings; Fastest, Compatible and Low memory write
  Box64's options in `<name>.box64.txt` (and SteamNX brings that file in line
  before Play if you picked the preset earlier). Newer builds run games with **FEX**, where the presets set
  FEX options. SteamNX reads which one you have from Autorun's runtime.
- More speed is in Autorun itself: newer builds' **Quick setup** offers the
  Horizon-OC overclock. SteamNX doesn't change clock speeds.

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
The log holds only step names and numbers: no password, sign-in token,
account name or QR code.

After SteamNX closes without exiting normally (a crash, or the Switch
turning off), the next start opens **SteamNX closed unexpectedly** before
signing in. **Crash logs** is also on the sign-in screen and in the side menu.

- On a phone or computer on the same Wi-Fi, scan the code or open the address
  it shows, and download `steamnx-logs.txt`: what is on the card for the last
  game (`setup.txt`), SteamNX's last two logs, the last game's own Autorun
  log, Autorun's other logs since the last Play, Autorun's own log and the
  crash reports since the last Play, in one file. They are also there one by
  one.
- `setup.txt` names the Autorun build and whether its Windows files are
  there, and shows the game's folder and the files beside the game
  (`.wine-nx.txt`, `.box64.txt`, `.args.txt`).
- Each crash report says when it was written and, for SteamNX, which
  version wrote it, so an old one doesn't pass for a new crash.
- Crash reports since the last Play are sent from any app, each named;
  otherwise the newest from SteamNX or Autorun. Older reports from other apps
  (Tinfoil, for example) are named, not sent.
- Memory dumps from the crash report and anything that looks like a sign-in
  token are left out. Nothing is uploaded anywhere.
- The address has a random part made each time the screen opens, so only
  someone who sees the screen can use it. It works only while the screen is
  open, answers only for those few files, and stops after 64 wrong addresses.
- `game-log.txt` is the end of the last game's own log from Autorun
  (`switch/wine/logs/<name>.log`, for example `quake3.log`). Autorun writes
  it just before the game starts, so when there is none, or it didn't change
  at the last Play, the file says that the game never got that far. Its
  `[PROGRESS]` lines, every 10 seconds, show how long the game spent reading
  the SD card and how many frames it drew.
- `autorun-log.txt` is `autorun_runtime.log`, Autorun's last run. After a game
  ends, Autorun opens its menu again, and this log is then the menu's.
- `other-program-logs.txt` holds every other program log Autorun wrote since
  the last Play, such as its Windows components setup, which runs once before
  the first game (or the newest one if none).
- SteamNX's own log times each step from Play to the hand-over to Autorun
  (`launch:` lines) and names the Autorun build on the card.
- **Continue to sign-in** (or B) closes it, then signs in as usual.

## Before Play: programs Autorun can't start here

SteamNX reads the game's program before Play, with the same rule Autorun uses:

- **Needs the low 4 GB.** A program with no relocations, linked for an
  address under 4 GB (Steam's `quake3.exe` is linked for 0x400000), can only
  load there. Autorun started from the Homebrew Menu has a 36-bit address
  space, which begins above it, so such a game closes at once (its log says
  `status c0000018`). If you made Autorun's **32-bit forwarder** (Autorun,
  Settings, **Make a 32-bit forwarder**), SteamNX offers to start the game
  through it: it closes, and the console opens the forwarder, which picks the
  game up from Autorun's `run-next.txt`. If not, it says where Autorun makes
  one. Autorun warns that the forwarder installs as an application, and that
  consoles have been banned for homebrew in that list: use emuMMC only.
  SteamNX never installs it. A game's **Address space** set in Autorun
  (`address-space=` in its `.wine-nx.txt`) comes first.
- **Wrapped by Steam.** A program whose entry point is in a `.bind` section is
  wrapped by Steam's own copy protection, which starts only with the Steam
  client running. SteamNX says so before Play; it doesn't get around it.
- **64-bit.** Autorun's WoW64 builds (`nx-wow64-...`, such as test-build-4)
  start 32-bit Windows programs only. A 64-bit program gets a
  note before Play instead of closing with no word.
- **Anti-cheat files.** Easy Anti-Cheat, BattlEye, XIGNCODE3 or GameGuard
  beside the program: SteamNX says the game will probably refuse to start. It
  only looks for them; it never changes or removes them.

## 32-bit or 64-bit download

Many games have both a 32-bit and a 64-bit Windows version on Steam. SteamNX
downloads the **32-bit** one, with its own start program (the launch entry
Steam marks `osarch 32`), unless the Autorun on the card names itself a 64-bit
build (`nx-amd64-...`). While no Autorun is on the card yet it takes the
32-bit one too, as the Autorun release it installs runs 32-bit games only.

- A game page that isn't installed says which version it downloads. A game
  with only a 64-bit version is said so before the download (**Download
  anyway** or Cancel).
- **Verify and update** keep the version a game was installed with (`arch=`
  in its `autorun-steam-install.ini`). A game installed by SteamNX 1.2.6 or
  older with both versions on Steam has the 64-bit one: uninstall and install
  it again to get the 32-bit one. Cloud saves are kept by Steam and aren't
  touched by either.
- If Autorun later gains a 64-bit build on your card, new downloads take the
  64-bit version; games already installed keep theirs until reinstalled.

## Store notes before a download

From the game's public Steam store page (no account data is sent): the
minimum memory (over 4 GB won't fit the Switch), Valve Anti-Cheat, an
account with the game's maker, and **online only** (Steam lists online play
and no single-player, as with Among Us). Online games usually sign in through
the Steam client, which can't run here.

## Undertale (391540) and Deltarune (1671210): Butterscotch

SteamNX starts Undertale and Deltarune with **Butterscotch**, an open,
fan-made GameMaker runner with a Switch build, on the Steam copy's own
`data.win`. For Deltarune that is the chapter selector, which hands over to
each chapter's own `data.win` as the Windows game does.

1. Install the game from the library as usual, then choose Play.
2. SteamNX copies Butterscotch, which it carries, to
   `sdmc:/switch/SteamNX/engines/Butterscotch.nro` (again only when it
   changed), closes, and starts it on the game's files.
3. Saves go where the Windows game keeps them,
   `sdmc:/switch/wine/drive_c/users/steamuser/AppData/Local/UNDERTALE` (or
   `DELTARUNE`), so Steam Cloud, if the game uses it, and Autorun see the same
   saves. Verifying the game doesn't touch them.
4. Start SteamNX by holding R on a game: Butterscotch needs full memory.
5. Crash logs sends Butterscotch's log (`sdmc:/switch/SteamNX/butterscotch/<app>-log.txt`)
   as `game-log.txt`.

Butterscotch is still being worked on and may have quirks that the original
runner doesn't. It is built without its video player. Not tested on a real
Switch by us.

## Fan-made ports

Fallout, Fallout 2 and Plants vs. Zombies have a **Fan-made port** button
next to Play: it downloads that port from its author's GitHub release, checks
it, and starts it on the game's own files. Stardew Valley, Buckshot Roulette
and Megabonk get the same button, which starts their port once it was made on
a computer by its own steps. The list, the authors, and what was left out and
why are in [PORTS.md](PORTS.md). Start SteamNX by holding R on a game: the
ports need full memory.

## Quake III Arena (AppID 2200): Q3ArenaNX

Steam's `quake3.exe` can't start in Autorun here (it needs the low 4 GB of
memory, and it looks wrapped by Steam's copy protection). So SteamNX starts
Quake III with **Q3ArenaNX**, faithvoid's Switch build of the ioquake3 engine,
on the Steam copy's own `baseq3` files (`pak0.pk3` to `pak8.pk3`).

1. Install Quake III Arena from the library as usual.
2. Choose Play. SteamNX copies Q3ArenaNX, which it carries, to
   `sdmc:/switch/SteamNX/engines/Q3ArenaNX.nro` (again only when it changed),
   closes, and starts it on the game's folder.
3. Its settings, saves and console log are in `sdmc:/switch/SteamNX/q3arenanx/`,
   so neither a SteamNX update nor verifying the game touches them.
4. Start SteamNX by holding R on a game: Q3ArenaNX needs full memory.
5. Quitting the game goes back to the Homebrew Menu.
6. Crash logs sends Q3ArenaNX's console log as `game-log.txt`.

Fan-made and not tested on a real Switch by us. Its controls are in its own
README (https://github.com/faithvoid/OpenArenaNX/tree/q3a).

Please report: did the QR sign-in work, did the library load, how fast was
the download, did Quake III reach its menu, and any error number shown.

## Next test: Undertale (AppID 391540, Steam Windows version)

PCGamingWiki says Undertale's Steam version has no DRM except Steam's own
`steam_api.dll`, which it lists as removable. This app leaves it in place. It's a
32-bit GameMaker game drawn with Direct3D 9; Autorun runs 32-bit games through
WoW64 and FEX (or Box64) and draws Direct3D 9 through DXVK or Wine's Direct3D. It
hasn't been tried on a Switch yet.

1. Press R for Not installed, pick Undertale, press A, then Install.
2. When it says Ready to play, check the note on the game page. If it says the
   game ships Steam's library but doesn't need it to start, that matches
   PCGamingWiki. If it says it needs the Steam client, the app's check of the
   .exe disagrees: please report that.
3. Choose Play. Controls are the keyboard's: Z or Enter confirms, X or Shift
   goes back, C or Ctrl opens the menu.
4. If it shows a black screen, try **Wine Direct3D** in Properties >
   Performance, then the **Compatible** preset. If the controller does
   nothing, open Autorun, press + > Add game, choose the same .exe the game
   page shows, and set its controls in its options (Y).

Please report: did it reach the title screen, did it show a Steam message or
close straight away, and did sound and the controller work.

## What won't work

- The real Steam client doesn't run here, so games that need Steam running
  usually won't start. The app reads each game's .exe: if it imports
  `steam_api.dll` (Windows won't start it without the DLL), Play asks first;
  if the game only ships the DLL, the game page says it may still look for
  Steam.
- Steam Workshop isn't supported: most Workshop games load mods through the
  Steam client. No achievements. Cloud saves only for games that use Steam
  Auto-Cloud (see "Cloud saves").
- Online play: Autorun gives games the Switch's network, so a game with its
  own online servers and no Steam sign-in or anti-cheat might play online.
  Games that sign in to Steam for online play, and games with anti-cheat
  (Valve Anti-Cheat, Easy Anti-Cheat, BattlEye and others), won't. This
  hasn't been tried on a real Switch.
- Big recent games such as Counter-Strike 2 won't run: they need more memory
  than the Switch has, and the Steam client and anti-cheat.
- Only games with a Windows version can be installed and started.

## Where things go

- Games: `sdmc:/switch/wine/drive_c/Steam/<game>/` (Autorun's C: drive).
- Download work files: `sdmc:/switch/wine/steam/`.
- Cover pictures: `sdmc:/switch/wine/steam/covers/`, the downloaded picture
  and the finished tile (`<game number>.tile`, compressed) for each game,
  about 100 to 200 KB a game (delete the folder to fetch them again).
- Error log (numbers only, no account data): `sdmc:/switch/wine/logs/`.
- Recent games list (game numbers only): `sdmc:/switch/wine/steam/recent.txt`.
- App kinds list (app numbers and names): `sdmc:/switch/wine/steam/app-kinds.txt`.
- Per-game speed files, beside each game's program: `<name>.wine-nx.txt`
  (Autorun's own; SteamNX's choice is the line `steamnx-preset=...`),
  `<name>.box64.txt` for the Box64 preset (and `<name>.box64.txt.old` for a
  kept copy).
- Autorun: `sdmc:/switch/wine/` (`wine-nx-runtime.nro` and its files). Its
  install record is `sdmc:/switch/wine/updates/installed-release`.
- SteamNX itself: `sdmc:/switch/SteamNX/SteamNX.nro`, the previous version
  as `SteamNX.nro.bak` after an update, the step log `log.txt` /
  `log-previous.txt`, and `running.txt` while it runs (left there means it
  didn't close normally).
- Cloud saves: each game's sync record `sdmc:/switch/wine/steam/cloud/<game
  number>.state` (file names and SHA-1s), `<game number>.played` until its
  saves go up, and the copies in `sdmc:/switch/wine/steam/cloud-backups/`.
- Friends and messages are kept in memory only, never on the SD card, and
  are gone when SteamNX closes or you log out.
- Saved sign-in, only if "Stay signed in" is Yes:
  `sdmc:/switch/wine/steam-session.vault`.

## Security

- No password is typed or stored. Sign-in is by QR with the Steam app.
- The Crash logs screen is the only time SteamNX listens on the network: a
  small web server on the Switch's Wi-Fi address (port 8080 to 8089), only
  while that screen is open. It answers only GET for a few fixed file names
  under a random 16-character path, one connection at a time, with 5-second
  time limits and a 2 KB request limit, and stops after 64 wrong addresses.
  It's plain HTTP inside your home network, so anyone on the same Wi-Fi who
  sees the address could fetch the same files; they hold no password or
  sign-in token.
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
- Chat uses your own signed-in Steam connection. Friends' names and messages
  are other people's text: they are cut to a fixed length, made valid text,
  and control characters and hidden direction marks are replaced. Nothing in
  a message is opened or followed, and message text is never written to the
  log or the shared crash logs. Only friends' messages are shown.
- The game page's notes come from Steam's public store page
  (`store.steampowered.com/api/appdetails`) over HTTPS with certificate
  checks on, no redirects and a 512 KB limit. The request holds only the
  game's number. Only three things are kept from it, in memory.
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

License: the code is LGPL-2.1-or-later (../LICENSE-LGPL-2.1); the repository is published under GPL-3.0 (../LICENSE). See ../NOTICE.md.

## Steam Family games

Games lent to you through Steam Families show in the library with a
**Steam Family** chip. They download, update, play and sync cloud saves the
same way as your own: Steam decides per game whether this account gets the
files. When it refuses (the owner is playing it, or its maker doesn't allow
sharing), the game page says so in plain words. SteamNX doesn't get around
Steam's sharing limits. Steam leaves games it marks as not shareable out of
the family list, so they don't show.
