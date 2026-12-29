#!/bin/sh
# 3ds-cia.sh: build3ds/sf3ds.elf -> build3ds/openflare.cia. Needs makerom and bannertool on the PATH (or in TOOLS_3DS=DIR).
set -eu
cd "$(dirname "$0")/.."
PATH=${TOOLS_3DS:+$TOOLS_3DS:}$PATH
M=src/platform/3ds/meta; B=build3ds
python3 -I -c 'import sys, wave
w = wave.open(sys.argv[1], "wb"); w.setnchannels(2); w.setsampwidth(2); w.setframerate(32000); w.writeframes(bytes(4 * 3200)); w.close()' $B/silent.wav
bannertool makebanner -i $M/banner.png -a $B/silent.wav -o $B/banner.bnr
bannertool makesmdh -s "OpenFlare" -l "OpenFlare map viewer" -p "MBaliver" -i $M/icon.png -o $B/icon.icn
makerom -f cia -target t -exefslogo -rsf $M/app.rsf -elf $B/sf3ds.elf -icon $B/icon.icn -banner $B/banner.bnr -ver "${VER:-1}" -o $B/openflare.cia
ls -l $B/openflare.cia
