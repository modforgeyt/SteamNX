#!/bin/sh
# Writes build/Library-sources.tar.gz: the source of the LGPL and GPL
# libraries from devkitPro that the engines SteamNX carries are linked with
# (third_party/portlibs/PIN.txt), with devkitPro's recipes and patches, for
# every release. Run from the repository's top folder; needs git and curl.
set -eu
pin=third_party/portlibs/PIN.txt
val() { sed -n "s/^$1=\(.*\)$/\1/p" "$pin"; }
epoch=$(val source_date_epoch)
for c in "$(val openal_commit)" "$(val devkitpro_commit)"; do
    echo "$c" | grep -Eq '^[0-9a-f]{40}$' || { echo "commits in $pin must be 40 hex digits" >&2; exit 1; }
done
out=build/library-sources
rm -rf "$out" build/libsrc-git
mkdir -p "$out" build/libsrc-git
g() { git -c safe.directory="*" "$@"; }
# OpenAL Soft at its 1.21.1 tag
g -C build/libsrc-git init -q
g -C build/libsrc-git fetch -q --depth 1 "$(val openal_repo)" "$(val openal_commit)"
[ "$(g -C build/libsrc-git rev-parse FETCH_HEAD)" = "$(val openal_commit)" ] || { echo "openal-soft commit differs" >&2; exit 1; }
g -C build/libsrc-git archive --format=tar --prefix=openal-soft-1.21.1/ FETCH_HEAD | gzip -n -9 > "$out/openal-soft-1.21.1.tar.gz"
# libmad 0.15.1b, as devkitPro's recipe downloads it
curl -fsSL --retry 3 -o "$out/libmad-0.15.1b.tar.gz" "$(val libmad_url)"
echo "$(val libmad_sha256)  $out/libmad-0.15.1b.tar.gz" | sha256sum -c - >/dev/null
# devkitPro's recipes and patches
rm -rf build/libsrc-git && mkdir build/libsrc-git
g -C build/libsrc-git init -q
g -C build/libsrc-git fetch -q --depth 1 "$(val devkitpro_repo)" "$(val devkitpro_commit)"
[ "$(g -C build/libsrc-git rev-parse FETCH_HEAD)" = "$(val devkitpro_commit)" ] || { echo "pacman-packages commit differs" >&2; exit 1; }
g -C build/libsrc-git archive --format=tar --prefix=devkitpro-recipes/ FETCH_HEAD switch/openal-soft switch/libmad | tar -xf - -C "$out"
cat > "$out/README.txt" <<'TXT'
Sources of the LGPL and GPL libraries in the engines SteamNX carries
(Q3ArenaNX and Butterscotch), as devkitPro builds them for the Switch:

- openal-soft-1.21.1: OpenAL Soft, LGPL-2.0-or-later. Both engines.
- libmad-0.15.1b: libmad, GPL-2.0-or-later. Q3ArenaNX.
- devkitpro-recipes/switch/*: devkitPro's build recipe and patches for each
  (PKGBUILD), from github.com/devkitPro/pacman-packages.

Each engine's own source is in its own file next to this one in the release.
TXT
rm -rf build/libsrc-git
tar --sort=name --mtime="@$epoch" --owner=0 --group=0 --numeric-owner -C build -cf - library-sources | gzip -n -9 > build/Library-sources.tar.gz
sha256sum build/Library-sources.tar.gz
