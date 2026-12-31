#!/bin/sh
# Builds Butterscotch from the commit in third_party/butterscotch/PIN.txt with
# SteamNX's small change (third_party/butterscotch/steamnx-args.patch), with
# the devkitPro image in $IMAGE (default devkitpro/devkita64), checks the NRO's
# SHA-256 against the pin, and puts it in romfs/engines/ for SteamNX's build.
# Also writes build/Butterscotch-source-<commit>.tar.gz, the source as built,
# change included, which goes with every release (AGPL-3.0). Run from the
# repository's top folder; needs git and docker. Built without its video
# player (VIDEO_BACKEND=none), which would link devkitPro's GPL FFmpeg.
set -eu
pin=third_party/butterscotch/PIN.txt
patch=third_party/butterscotch/steamnx-args.patch
val() { sed -n "s/^$1=\(.*\)$/\1/p" "$pin"; }
repo=$(val repo); commit=$(val commit); epoch=$(val source_date_epoch); want=$(val nro_sha256)
case "$repo" in https://github.com/*) ;; *) echo "unexpected repo in $pin" >&2; exit 1;; esac
echo "$commit" | grep -Eq '^[0-9a-f]{40}$' || { echo "commit in $pin must be 40 hex digits" >&2; exit 1; }
echo "$epoch" | grep -Eq '^[0-9]+$' || { echo "source_date_epoch in $pin must be a number" >&2; exit 1; }
src=build/butterscotch-src
name=Butterscotch-$commit
rm -rf "$src"
mkdir -p "$src" build romfs/engines
git -c safe.directory="*" -C "$src" init -q
git -c safe.directory="*" -C "$src" fetch -q --depth 1 "$repo" "$commit"
git -c safe.directory="*" -C "$src" -c advice.detachedHead=false checkout -q FETCH_HEAD
got=$(git -c safe.directory="*" -C "$src" rev-parse HEAD)
[ "$got" = "$commit" ] || { echo "fetched $got, not $commit" >&2; exit 1; }
git -c safe.directory="*" -C "$src" apply "$PWD/$patch"
cp "$patch" "$src/STEAMNX-CHANGES.patch"
rm -rf "$src/.git"
tar --sort=name --mtime="@$epoch" --owner=0 --group=0 --numeric-owner --transform "s,^build/butterscotch-src,$name," \
    -cf - "$src" | gzip -n -9 > "build/Butterscotch-source-$commit.tar.gz"
docker run --rm -e DEVKITPRO=/opt/devkitpro -e SOURCE_DATE_EPOCH="$epoch" -v "$PWD/$src:/src" -w /src "${IMAGE:-devkitpro/devkita64}" \
    sh -c "{ cmake -B build -G Ninja -DPLATFORM=switch -DVIDEO_BACKEND=none -DCMAKE_BUILD_TYPE=Release -DCMAKE_INTERPROCEDURAL_OPTIMIZATION=ON \
              -DBUTTERSCOTCH_COMMIT_HASH=$commit -DBUTTERSCOTCH_COMMIT_DATE=unknown && cmake --build build -j4; } > build.log 2>&1 || { tail -40 build.log; exit 1; }"
have=$(sha256sum "$src/build/butterscotch.nro" | cut -d' ' -f1)
echo "Built Butterscotch.nro: $have"
[ "$have" = "$want" ] || { echo "Butterscotch.nro is $have, expected $want" >&2; exit 1; }
cp "$src/build/butterscotch.nro" romfs/engines/Butterscotch.nro
