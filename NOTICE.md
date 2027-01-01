# Notices and credits

SteamNX, by Modforge, is licensed under the GNU Lesser General Public License,
version 2.1 or (at your option) any later version; the full text is in
LICENSE-LGPL-2.1. The repository as a whole is published under the GNU
General Public License, version 3 (LICENSE), which LGPL-2.1 allows: section 3
of the LGPL lets LGPL code be used under the GPL.

It is unofficial. It is not made, endorsed or supported by Valve, Steam or
Nintendo.

## Code from other projects

- **CorkDeck** by plv890, https://github.com/plv890/CorkDeck, commit
  e269e4a1f9cdef6779931ba26dcfb9e68f3007e5 (2026-12-08), LGPL-2.1-or-later.
  `source/steam/*` and `source/json_reader.h`, `source/system_language.h` come
  from `horizon-wine/source/`. Only the Steam sign-in, library and download
  engine was taken. CorkDeck's Steamworks stand-in (`steam_local`, GBE based),
  its prerequisite installer and its UI were left out on purpose: this app
  ships no steam_api replacement and does nothing to get around Steam DRM.
  Changes made here: `steam_provider.c` and `steam_provider.h` gained
  `steam_provider_pause_download()`, which stops a download and keeps the
  verified files (2026-12-17).
- **QR Code generator library** by Project Nayuki,
  https://github.com/nayuki/QR-Code-generator, commit
  9a217d443937f60cc56c1458c39a211d7f2d3af5, MIT license (text kept in the
  header of `source/qrcodegen.c` and `source/qrcodegen.h`).

- **Autorun** (formerly Wine-NX), https://github.com/autorunhq/autorun, commit
  19945cb65bf28a13173b7db3564eafbe00f47c9d (2026-12-16), LGPL-2.1-or-later.
  `source/autorun/autorun_update.c`, `autorun_update.h`, `autorun_install.c`
  and `autorun_install.h` come from `horizon-wine/source/`. Changes made here
  (2026-12-17): the release is looked up at autorunhq/autorun and only its
  download links are accepted; `curl_global_init` is left to the app; own
  user agent; a first install (no `wine-nx-runtime.nro` on the card yet) is
  allowed. Each changed file says so at the top.

## Cover pictures

Game covers are downloaded at run time from Steam's public image server and
kept on the SD card only for display. They belong to their publishers and are
not part of this app. The sample covers in `screenshots/` are made-up art drawn
by `preview/sample-art.py`.

## News

Game news is fetched at run time from Steam's public news feed and shown as
plain text only. Posts belong to their authors and publishers and are not part
of this app. The posts in `screenshots/` are made-up sample text.

## Used at run time, not included

- **Autorun** itself, https://github.com/autorunhq/autorun, LGPL-2.1-or-later.
  The app downloads the official release from GitHub at run time and
  installs it to `sdmc:/switch/wine/`; the release is not inside the NRO.
  Autorun's own license and notices come with it (`switch/wine/licenses/`),
  and its source is at the link above. Games are started with its
  `wine-nx-runtime.nro`.
- devkitPro portlibs linked into the NRO: SDL2, SDL2_ttf, SDL2_image, libjpeg,
  libpng, libwebp, FreeType, libcurl,
  mbedTLS, wslay, zlib, zstd, liblzma, minizip (each under its own license).

This software is based in part on the work of the Independent JPEG Group
(libjpeg, used through SDL2_image to read cover pictures).

## Programs SteamNX carries

- **Q3ArenaNX** by faithvoid, the Switch build of the **ioquake3** engine
  (the ioquake3 team, on id Software's Quake III Arena source, with code from
  fgsfdsfgs's ioquake3-nx), https://github.com/faithvoid/OpenArenaNX, branch
  `q3a`, commit d8614ac75a691140abe81c109c911f9061905f50 (2023-06-28),
  GPL-2.0 (its COPYING.txt). SteamNX's publish workflow builds it from that
  commit (`tools/build-q3arenanx.sh`, pin in `third_party/q3arenanx/PIN.txt`)
  and carries it unchanged as a separate program in SteamNX.nro's RomFS, which
  copies it to `sdmc:/switch/SteamNX/engines/` and starts it for Quake III.
  Its complete source is attached to every SteamNX release as
  `Q3ArenaNX-source-<commit>.tar.gz`, and is at the link above. It is not part
  of SteamNX's own code and keeps its own license.
- **Butterscotch** by MrPowerGamerBR and the Butterscotch contributors, an
  open re-implementation of the GameMaker: Studio runner,
  https://github.com/ButterscotchRunner/Butterscotch, commit
  cc6446dab1e79335e31cb9f6e8651d5e6f017bcd, AGPL-3.0 (its LICENSE). SteamNX's
  publish workflow builds it from that commit with one small change of
  SteamNX's, `third_party/butterscotch/steamnx-args.patch` (it takes the
  game's data.win, its save folder and a log file as arguments), without its
  video player (`tools/build-butterscotch.sh`, pin in
  `third_party/butterscotch/PIN.txt`), and carries it as a separate program in
  SteamNX.nro's RomFS for Undertale and Deltarune. Its complete source as
  built, the change included, is attached to every SteamNX release as
  `Butterscotch-source-<commit>.tar.gz`. It keeps its own license, and so does
  SteamNX's change to it.
- Both engines are linked with libraries from devkitPro's Switch portlibs:
  OpenAL Soft (LGPL-2.0-or-later, both), libmad (GPL-2.0-or-later,
  Q3ArenaNX), SDL2 (zlib), Mesa and libdrm_nouveau (MIT), and for Q3ArenaNX
  libcurl, Mbed TLS, libjpeg-turbo, libogg, libvorbis and zlib. The source of
  the LGPL and GPL ones, with devkitPro's recipes and patches, is attached to
  every release as `Library-sources.tar.gz` (`tools/build-library-sources.sh`).
- **Fan-made ports SteamNX can download** (see `docs/PORTS.md`): Fallout
  Community Edition and Fallout 2 Community Edition by ryandeering (on
  alexbatalov's fallout1-ce and fallout2-ce; Sustainable Use License), and
  PvZ-Portable by wszqkzqk with its Switch build by HayatoG (LGPL-3.0).
  SteamNX carries none of them; on the player's press it downloads the file
  from the author's own GitHub release. It also starts SVPC-NX by zxkzxx,
  Buckshot Roulette NX by HolyJoey and OpenBonk NX by falk once the player has
  made them by their own steps.
- No game files from id Software, Toby Fox or anyone else are in this
  repository or its releases: the engines play the files of the player's own
  Steam copy.
