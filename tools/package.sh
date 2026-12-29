#!/usr/bin/env bash
# package.sh linux|windows BUILD SDL-LICENSE: the archive a player downloads, in the current folder.
set -eu
os=$1 build=$2 sdl=$3
v=$(git -c safe.directory='*' describe --tags --always 2>/dev/null || echo dev); v=${GITHUB_REF_NAME:-$v}; v=${v//\//-}
d=OpenFlare-$v-$os-x86_64
rm -rf "$d"; mkdir -p "$d/lang"
cp README.md LICENSE openflare.cfg.example "$d/"; cp lang/*.txt "$d/lang/"; cp "$sdl" "$d/SDL3-LICENSE.txt"
if [ "$os" = windows ]; then
  cp "$build/sfplay.exe" "$d/OpenFlare.exe"; strip "$d/OpenFlare.exe"; cp "$build/SDL3.dll" "$d/"
  if command -v 7z >/dev/null; then 7z a -bso0 "$d.zip" "$d"; else zip -qr "$d.zip" "$d"; fi
else
  cp "$build/sfplay" "$d/OpenFlare"; strip "$d/OpenFlare"
  tar czf "$d.tar.gz" "$d"
fi
ls -l "$d" "$d".*z*
