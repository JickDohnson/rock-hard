#!/usr/bin/env bash
# Builds rock-hard.dll, the mod for the Windows ports, on Linux. ./build-win.sh runs it.
# Needs git and zig (pip install ziglang).
set -euo pipefail
cd "$(dirname "$0")"
D=.cache/win OUT=${1:-.cache/win/out}
mkdir -p "$OUT"
get() { [ -e "$D/$1" ] || { git clone -q "https://github.com/$2" "$D/$1" && git -C "$D/$1" checkout -q "$3"; }; }
get minhook TsudaKageyu/minhook 6c159f4
get DirectX-Headers microsoft/DirectX-Headers 364a2f4
VERSION="$(sed -n 's/^version = "\(.*\)"/\1/p' mod/mod.toml)"
F="-target x86_64-windows-gnu -O2 -DUNICODE -D_UNICODE"
[ -f "$OUT/hde64.o" ] || for c in buffer hook trampoline hde/hde64; do python3 -m ziglang cc $F -I$D/minhook/include -c $D/minhook/src/$c.c -o "$OUT/$(basename $c).o"; done
python3 -m ziglang c++ $F -std=c++20 -fms-extensions -Wall -Wextra -Wno-unused-parameter -Wno-microsoft -Wno-missing-field-initializers -Wno-unknown-attributes -Wno-ignored-attributes -Wno-cast-function-type \
  -DRH_VERSION="\"$VERSION\"" -DRH_SETTLE_MS=${RH_SETTLE_MS:-20000} -isystem $D/DirectX-Headers/include -isystem $D/DirectX-Headers/include/directx -I$D/minhook/include \
  -shared -s mod/src/win/host.cpp mod/src/rock_hard.cpp "$OUT"/{buffer,hook,trampoline,hde64}.o -o "$OUT/rock-hard.dll" -luser32 -lpsapi -lbcrypt
