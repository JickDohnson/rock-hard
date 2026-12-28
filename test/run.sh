#!/usr/bin/env bash
# Plays through the built mod without GTA: a stand-in for PengVIn, VISE's phone and the player loads the
# real rock_hard.so, which starts the real app. Takes about a minute. Run it on a desktop (it needs a display).
#   test/run.sh <built mod folder> [no-vise]
#   RH_OVER=1 test/offscreen.sh test/run.sh ...   over GTA, on the phone in a made-up frame. Without offscreen.sh it shows up on your screen.
#   RH_CONSOLE=1 test/run.sh ... no-vise     on the in-game console, from its menu. With RH_OVER=1 too: over GTA, on its screen
#   RH_BRIGHT=1 RH_OVER=1 test/run.sh ... no-vise   light that hides the phone. Needs X11
#   RH_GUITAR=1 test/run.sh ... no-vise      a guitar with a modkit, made up with /dev/uinput
#   RH_SETUP=1 test/run.sh ... no-vise       the settings' tab "In the title". With RH_CONSOLE=1 too: on the TV
#   RH_SOFTWARE=1 test/run.sh ...     on a machine without a graphics card
# It always plays the test song (demo/), whatever game is packed in, and never changes the folder you give it.
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
MOD="$(cd "${1:?which mod folder?}" && pwd)"
[ -f "$MOD/rock_hard.so" ] || { echo "$MOD has no rock_hard.so"; exit 1; }
[ -n "${DISPLAY:-}${WAYLAND_DISPLAY:-}" ] || { echo "Run this on a desktop, or under xvfb-run."; exit 1; }
T="$(mktemp -d)"; trap 'rm -rf "$T"' EXIT
cp -r "$MOD" "$T/rock-hard"; mkdir "$T/data"
APP="$T/rock-hard/app"; PAGE="$APP/resources/app/game"
rm -rf "$PAGE"; mkdir "$PAGE"
cp -r "$HERE/../game/Bridge/wwwroot/." "$HERE/../demo/." "$HERE/hooks.js" "$PAGE/"
[ -z "${RH_GUITAR:-}" ] || sed -i '1i globalThis.REBOUND = 1;' "$PAGE/hooks.js"
[ -z "${RH_SETUP:-}" ] || sed -i '1i globalThis.SETUP = 1;' "$PAGE/hooks.js"
sed -i 's|<script type="module" src="main.js">|<script type="module" src="hooks.js"></script>&|' "$PAGE/index.html"
# Always muted: the song plays, but nothing comes out of the speakers.
FLAGS="--mute-audio"
[ "${RH_SOFTWARE:-0}" = 1 ] && FLAGS="$FLAGS --disable-gpu-compositing --use-angle=swiftshader --enable-unsafe-swiftshader"
mv "$APP/rock-hard" "$APP/rock-hard.bin"
printf '#!/bin/sh\nexec "$(dirname "$0")/rock-hard.bin" "$@" %s\n' "$FLAGS" > "$APP/rock-hard"; chmod +x "$APP/rock-hard"
# As after a time with the other setting: Chromium remembers a page's zoom, and once every click went astray by it.
[ -z "${RH_OVER:-}" ] || (sleep 5 | "$APP/rock-hard" --rh-data="$T/data" 3>/dev/null >/dev/null 2>&1 || true)
[ -z "${RH_CRASHED:-}" ] || touch "$T/data/adding-the-icon"
g++ -std=c++20 -O1 -rdynamic "$HERE/fake_host.cpp" -o "$T/fake_host" -ldl -pthread
timeout -s KILL 170 "$T/fake_host" "$T/rock-hard" "$T/data" ${2:+"$2"} | tee "$T/log" | grep -E "^PASS|^FAIL|failed$|TOAST|^   \([0-9]" || true
cp "$T/log" "${RH_LOG:-/dev/null}"
tail -1 "$T/log" | grep -qx "0 failed" || { echo; echo "It did not pass. The game's own messages:"; grep "game:" "$T/log" | tail -20; exit 1; }
