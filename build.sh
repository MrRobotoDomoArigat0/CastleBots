#!/usr/bin/env bash
# Castle Bots - reproducible build of the proxy dinput8.dll (32-bit) on Linux with mingw-w64.
# Prereqs: sudo apt-get install g++-mingw-w64-i686 binutils-mingw-w64-i686 git
# Third-party sources live in src/third_party (fetched below if missing).
# src/font_dejavu_bold.h = DejaVu Sans Bold (Latin subset, src/fonts/) compressed with imgui misc/fonts/binary_to_compressed_c;
#   license in licenses/DejaVu-LICENSE.txt. Regenerate only if the font changes.
set -euo pipefail
cd "$(dirname "$0")"
ROOT=$PWD; SRC=$ROOT/src; TP=$SRC/third_party; OUT=$ROOT/out; OBJ=$ROOT/build
IMGUI_TAG=v1.93.0
MINHOOK_TAG=v1.3.4
mkdir -p "$TP" "$OUT" "$OBJ"
[ -d "$TP/imgui" ]   || git -c advice.detachedHead=false clone -q --depth 1 -b $IMGUI_TAG   https://github.com/ocornut/imgui "$TP/imgui"
[ -d "$TP/minhook" ] || git -c advice.detachedHead=false clone -q --depth 1 -b $MINHOOK_TAG https://github.com/TsudaKageyu/minhook "$TP/minhook"

CC=i686-w64-mingw32-gcc
CXX=i686-w64-mingw32-g++
COMMON="-ffile-prefix-map=$(pwd)=. -O2 -m32 -march=i686 -DWIN32_LEAN_AND_MEAN -DNOMINMAX -D_WIN32_WINNT=0x0601"
INC="-I$SRC -I$TP/imgui -I$TP/imgui/backends -I$TP/minhook/include"
CXXFLAGS="$COMMON -std=c++17 -fno-exceptions -fno-rtti -Wall -Wno-unused-function $INC -DIMGUI_USER_CONFIG=\"cb_imconfig.h\""
CFLAGS="$COMMON -w -I$TP/minhook/include"

objs=()
for f in "$TP/minhook/src/buffer.c" "$TP/minhook/src/hook.c" "$TP/minhook/src/trampoline.c" "$TP/minhook/src/hde/hde32.c"; do
  o="$OBJ/mh_$(basename "${f%.c}").o"; $CC $CFLAGS -c "$f" -o "$o"; objs+=("$o")
done
for f in "$TP/imgui/imgui.cpp" "$TP/imgui/imgui_draw.cpp" "$TP/imgui/imgui_tables.cpp" "$TP/imgui/imgui_widgets.cpp" \
         "$TP/imgui/backends/imgui_impl_dx9.cpp" "$TP/imgui/backends/imgui_impl_win32.cpp"; do
  o="$OBJ/ig_$(basename "${f%.cpp}").o"; $CXX $CXXFLAGS -w -c "$f" -o "$o"; objs+=("$o")
done
for f in dllmain proxy hooks menu log mhutil xinput_virtual rtti gamediag bots botai track inputblock gamestate botini botmenu; do
  $CXX $CXXFLAGS -c "$SRC/$f.cpp" -o "$OBJ/$f.o"; objs+=("$OBJ/$f.o")
done

$CXX -shared -o "$OUT/dinput8.dll" "${objs[@]}" "$SRC/dinput8.def" \
  -static -static-libgcc -static-libstdc++ \
  -Wl,--enable-stdcall-fixup -Wl,--dynamicbase -Wl,--nxcompat -Wl,--subsystem,windows -s \
  -luser32 -lgdi32 -ldwmapi

python3 "$(dirname "$0")/scripts/scrub_paths.py" "$OUT/dinput8.dll"
echo "Built $OUT/dinput8.dll ($(stat -c %s "$OUT/dinput8.dll") bytes)"
