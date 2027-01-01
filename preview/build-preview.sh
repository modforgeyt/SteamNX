#!/bin/sh
# Desktop preview: draws the real UI (source/main.c) with sample data and
# saves 1280x720 screenshots into ../screenshots. Needs SDL2, SDL2_ttf and
# SDL2_image dev packages and Python 3 with Pillow. Covers are made-up sample
# art from sample-art.py, not Steam's. Not part of the NRO.
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
SRC="$HERE/../source"
OUT="$HERE/../screenshots"
RUN=$(mktemp -d)
cc -std=gnu11 -O1 -Wall -Wextra ${CFLAGS_EXTRA:-} -DCOVERS_OFFLINE -DSTEAMNX_VERSION=\"1.4.0\" -I"$HERE" -I"$SRC" -I"$SRC/steam" \
   "$SRC/main.c" "$SRC/ui.c" "$SRC/covers.c" "$SRC/pe_scan.c" "$SRC/perf.c" "$SRC/logshare.c" "$SRC/autorun_env.c" "$SRC/ports.c" "$HERE/preview.c" "$SRC/qrcodegen.c" "$SRC/steplog.c" "$SRC/steam/steam_library.c" "$SRC/steam/steam_wire.c" "$SRC/steam/steam_chat.c" \
   $(pkg-config --cflags --libs sdl2 SDL2_ttf SDL2_image) -lz -lm -o "$RUN/preview"
python3 -I "$HERE/sample-art.py" "$RUN/sdmc:/switch/wine/steam/covers"
# A pretend SD card layout so the installed-game screens have files to show.
G="$RUN/sdmc:/switch/wine/drive_c/Steam/Quake 3 Arena"
mkdir -p "$G/baseq3" "$OUT"
# Games "started" before, for the home screen's Recent games shelf.
printf '2200\n367520\n504230\n1145360\n400\n' > "$RUN/sdmc:/switch/wine/steam/recent.txt"
# A bare 32-bit Windows program header, so the Performance screen knows which DXVK folder to look for.
python3 -I -c 'import struct,sys; h=bytearray(256); h[0:2]=b"MZ"; h[0x3c:0x40]=struct.pack("<I",64); h[64:68]=b"PE\0\0"; h[68:70]=struct.pack("<H",0x14c); open(sys.argv[1],"wb").write(h)' "$G/quake3.exe"
mkdir -p "$RUN/sdmc:/switch/wine/drive_c/dxvk"
# Autorun's main Windows files, which SteamNX looks for before Play.
W="$RUN/sdmc:/switch/wine/drive_c/windows"
mkdir -p "$W/system32" "$W/syswow64"
for f in system32/ntdll.dll syswow64/ntdll.dll syswow64/kernel32.dll syswow64/kernelbase.dll; do printf 'MZ' > "$W/$f"; done
printf 'nx-wow64-dynarec-248' > "$RUN/sdmc:/switch/wine/wine-nx-runtime.nro"
printf 'autorun_steam_install=1\nappid=2200\nsize=503316480\nexecutable=quake3.exe\n' > "$G/autorun-steam-install.ini"
printf '+set r_mode -1 +set r_customwidth 1280 +set r_customheight 720 +set r_fullscreen 1\n' > "$G/quake3.args.txt"
cd "$RUN"
SDL_VIDEODRIVER=${SDL_VIDEODRIVER:-offscreen} SDL_RENDER_DRIVER=software SHOTS="$RUN" ./preview
for f in "$RUN"/*.bmp; do
  python3 -I -c 'import sys; from PIL import Image; Image.open(sys.argv[1]).save(sys.argv[2])' "$f" "$OUT/$(basename "$f" .bmp).png"
done
rm -rf "$RUN"
ls -l "$OUT"
