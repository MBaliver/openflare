#!/bin/sh
# 3ds-cia.sh: build3ds/openflare.elf (the map viewer: APP=sf3ds) -> build3ds/openflare.cia. GAME=DIR (a copy of ShadowFlare): its icon and the
# town's music in the HOME Menu (3ds-meta.py); else a flame and silence. Needs makerom and bannertool on the PATH (or in TOOLS_3DS=DIR).
set -eu
cd "$(dirname "$0")/.."
PATH=${TOOLS_3DS:+$TOOLS_3DS:}$PATH
V=${VER:-1} # 1 to 1023, always going up: the console refuses a lower one, and makerom keeps 4 bits of -ver and drops the minor
M=src/platform/3ds/meta; B=build3ds; I=$M; A=$B/silent.wav
python3 -I -c 'import sys, wave
w = wave.open(sys.argv[1], "wb"); w.setnchannels(2); w.setsampwidth(2); w.setframerate(32000); w.writeframes(bytes(4 * 3200)); w.close()' $B/silent.wav
if [ -n "${GAME:-}" ]; then I=$B/meta; A=$I/banner.wav; mkdir -p $I; python3 tools/3ds-meta.py "$GAME" $I; fi
bannertool makebanner -i $I/banner.png -a $A -o $B/banner.bnr
bannertool makesmdh -s "OpenFlare" -l "ShadowFlare on OpenFlare" -p "MBaliver" -i $I/icon.png -o $B/icon.icn
makerom -f cia -target t -exefslogo -rsf $M/app.rsf -elf $B/${APP:-openflare}.elf -icon $B/icon.icn -banner $B/banner.bnr -major $((V / 16)) -micro $((V % 16)) -o $B/openflare.cia
ls -l $B/openflare.cia
