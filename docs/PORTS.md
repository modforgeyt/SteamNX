# Fan-made ports

SteamNX knows a few fan-made Switch ports of games in a Steam library. Each
one plays the Steam copy's own files. On a game that has one, the game page
shows **Fan-made port** next to Play. SteamNX carries none of them: on that
press it downloads the one file below from the port's own author's GitHub
release, checks its size and the SHA-256 GitHub publishes for it, and starts
it. None is made by SteamNX, and none has been tested on a Switch by us.

If the author's release is removed, or its file changes, SteamNX says so and
doesn't start it; it never takes the file from anywhere else. A copy already
downloaded and checked keeps working.

| Game (Steam app) | Port, author | Release file | License | Where it goes |
|---|---|---|---|---|
| Fallout (38400) | Fallout Community Edition, ryandeering, on alexbatalov's fallout1-ce | `ryandeering/fallout-ce-switch` v1.1.0, `fallout-ce.nro` | Sustainable Use License (free, non-commercial) | the game's folder, where it reads `master.dat` and `fallout.cfg` as the PC game does |
| Fallout 2 (38410) | Fallout 2 Community Edition, ryandeering, on alexbatalov's fallout2-ce | `ryandeering/fallout2-ce-switch` v1.1.1, `fallout2-ce.nro` | Sustainable Use License | the game's folder; SteamNX writes the `fallout2_nx.ini` its page asks for if there is none |
| Plants vs. Zombies GOTY (3590) | PvZ-Portable, wszqkzqk, Switch build by HayatoG | `HayatoG/PvZ-Portable` v2026.07.02, `pvz-portable.nro` | LGPL-3.0 | `sdmc:/switch/SteamNX/ports/3590/`, told the game's folder; saves where the Windows game keeps them (`drive_c/ProgramData/PopCap Games/PlantsVsZombies`) |

Fallout and Fallout 2 Community Edition use their own `sdmc:/switch/fallout1`
(or `fallout2`) folder instead when it has a `master.dat`, as their pages say.

## Ports made on a computer

These need a one-time step on a computer, by their own instructions. SteamNX
doesn't make or download them: once their steps put the program on the card,
Fan-made port starts it, and until then it says what the step is.

| Game (Steam app) | Port, author | The step | Program |
|---|---|---|---|
| Stardew Valley (413150) | SVPC-NX, zxkzxx, on exelix11's mono-nx (MIT) | SMAPI 4.5.2 installed into the game on a PC, then files copied as its page says | `sdmc:/switch/SVPC-NX/SVPC-NX.nro` |
| Buckshot Roulette (2835570) | Buckshot Roulette NX, HolyJoey (GPL-3.0) | its builder website makes the pack from your game file in the browser | `sdmc:/switch/buckshot_roulette/buckshot_roulette.nro` |
| Megabonk (3405340) | OpenBonk NX, falk, on martin2844's OpenBonk and Project Dream NX (no license file) | built on a Linux PC with Docker and Unity (`switch/build.sh --unity`), from the Linux version of Megabonk installed through Steam | `sdmc:/switch/openbonk-unity/openbonk-unity.nro` |

OpenBonk NX's Unity build takes the art, sound and data from your copy; the
game's scripts come from the project itself (rebuilt C#, from OpenBonk). It
checks the game's Linux language files by their exact contents, so a Windows
or Proton install, or a newer game version, stops its build. SteamNX points
only to this build, not to its simple one, and carries or downloads nothing
from the project: it only starts what is on the card. Its `OpenBonk.apk`
holds your game files: keep it private.

## Left out, and why

- **Doom 3 and Resurrection of Evil** (fgsfdsfgs/dhewm3 v0.1.0_nx): its
  release notes say it loads only the test map; every other map runs out of
  memory.
- **Call of Duty (2003)** (cznn999/cod-nx): its release NROs are built from
  the PC game's own program, recompiled, so they carry the game's code.
- **Sonic CD** (LittlePlanetCD/Sonic-CD-2011-SwitchEdition): its release
  publishes no checksum, and its file couldn't be fetched from here to pin
  one. It also reads its data from its own folder only.
- **Day of the Tentacle and Full Throttle Remastered** (ScummVM): ScummVM's
  Switch download page couldn't be read from here, so neither the file nor
  how it reads the remastered releases could be checked.
- **Megabonk without a Unity licence** (OpenBonk NX's simple build): it uses a
  ready-made Android build of the game's code from someone else. **megakip/megabonk-port**:
  no license for most of it, and only one level.
- **Half-Life 2, Counter-Strike: Source, Team Fortress 2**: their Switch ports
  need engine files from an unofficial Android build.
- Ports that need another console's or a phone's copy, or ship game files, or
  get around copy protection or anti-cheat, aren't offered.
- VR games have no port work.
