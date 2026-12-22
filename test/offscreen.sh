#!/usr/bin/env bash
# Runs a command on a virtual screen of its own, so that a test shows nothing on yours and pictures of the screen
# hold nothing of yours. Needs KWin 6 and dbus-run-session.
#   RH_OVER=1 test/offscreen.sh test/run.sh dist/rock-hard
#   NW=2560 NH=1440 NO=2 test/offscreen.sh ...      its size, and how many monitors
set -u
D="$(mktemp -d /tmp/rh-nest-XXXX)"; chmod 700 "$D"; trap 'rm -rf "$D"' EXIT
mkdir "$D/config" "$D/state" "$D/share" "$D/cache"         # or KWin saves its made-up monitors in your own settings
env -u DISPLAY -u WAYLAND_DISPLAY XDG_CONFIG_HOME="$D/config" XDG_STATE_HOME="$D/state" XDG_DATA_HOME="$D/share" XDG_CACHE_HOME="$D/cache" XDG_RUNTIME_DIR="$D" PIPEWIRE_RUNTIME_DIR="${XDG_RUNTIME_DIR:-}" KWIN_WAYLAND_NO_PERMISSION_CHECKS=1 KWIN_SCREENSHOT_NO_PERMISSION_CHECKS=1 \
  D="$D" NW="${NW:-1920}" NH="${NH:-1080}" NO="${NO:-1}" dbus-run-session -- bash -c '
    kwin_wayland --virtual --width "$NW" --height "$NH" --output-count "$NO" --socket wayland-rh --no-lockscreen --no-global-shortcuts > "$D/kwin.log" 2>&1 & K=$!
    for _ in $(seq 50); do [ -S "$D/wayland-rh" ] && break; sleep 0.1; done
    WAYLAND_DISPLAY=wayland-rh QT_QPA_PLATFORM=wayland "$@"; R=$?
    kill $K; wait $K 2>/dev/null; exit $R' _ "$@"
