#!/bin/sh
# Builds Q3ArenaNX from the commit in third_party/q3arenanx/PIN.txt with the
# devkitPro image in $IMAGE (default devkitpro/devkita64), checks the NRO's
# SHA-256 against the pin, and puts it in romfs/engines/ for SteamNX's build.
# Also writes build/Q3ArenaNX-source-<commit>.tar.gz, its source, which goes
# with every release (GPL-2.0). Run from the repository's top folder; needs
# git and docker.
set -eu
pin=third_party/q3arenanx/PIN.txt
val() { sed -n "s/^$1=\(.*\)$/\1/p" "$pin"; }
repo=$(val repo); branch=$(val branch); commit=$(val commit); epoch=$(val source_date_epoch); want=$(val nro_sha256)
case "$repo" in https://github.com/*) ;; *) echo "unexpected repo in $pin" >&2; exit 1;; esac
echo "$commit" | grep -Eq '^[0-9a-f]{40}$' || { echo "commit in $pin must be 40 hex digits" >&2; exit 1; }
echo "$want" | grep -Eq '^[0-9a-f]{64}$' || { echo "nro_sha256 in $pin must be 64 hex digits" >&2; exit 1; }
src=build/q3arenanx-src
rm -rf "$src"
mkdir -p "$src" build romfs/engines
git -c safe.directory="*" -C "$src" init -q
git -c safe.directory="*" -C "$src" fetch -q --depth 1 "$repo" "$commit"
git -c safe.directory="*" -C "$src" -c advice.detachedHead=false checkout -q FETCH_HEAD
got=$(git -c safe.directory="*" -C "$src" rev-parse HEAD)
[ "$got" = "$commit" ] || { echo "fetched $got, not $commit" >&2; exit 1; }
git -c safe.directory="*" -C "$src" archive --format=tar --prefix="Q3ArenaNX-$branch-$commit/" HEAD | gzip -n -9 > "build/Q3ArenaNX-source-$commit.tar.gz"
rm -rf "$src/.git"
docker run --rm -e SOURCE_DATE_EPOCH="$epoch" -v "$PWD/$src:/src" -w /src "${IMAGE:-devkitpro/devkita64}" \
    sh -c "make -f Makefile.nx -j4 > build.log 2>&1 || { tail -40 build.log; exit 1; }"
have=$(sha256sum "$src/Q3ArenaNX.nro" | cut -d' ' -f1)
echo "Built Q3ArenaNX.nro: $have"
[ "$have" = "$want" ] || { echo "Q3ArenaNX.nro is $have, expected $want" >&2; exit 1; }
cp "$src/Q3ArenaNX.nro" romfs/engines/Q3ArenaNX.nro
