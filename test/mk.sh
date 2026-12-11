#!/usr/bin/env bash
# build a Wine test: test/mk.sh name  (links the DLL's objects except dllmain/proxy)
set -e
cd "$(dirname "$0")/.."
T=$1
SRC=src; TP=src/third_party
O="build/botai.o build/bots.o build/gamediag.o build/gamestate.o build/hooks.o build/inputblock.o build/log.o build/menu.o build/mhutil.o build/rtti.o build/track.o build/xinput_virtual.o build/mh_buffer.o build/mh_hook.o build/mh_trampoline.o build/mh_hde32.o build/ig_imgui.o build/ig_imgui_draw.o build/ig_imgui_tables.o build/ig_imgui_widgets.o build/ig_imgui_impl_dx9.o build/ig_imgui_impl_win32.o"
for x in $EXCL; do O=${O//build\/$x.o/}; done
i686-w64-mingw32-g++ -O1 -std=c++17 -fno-exceptions -fno-rtti -DWIN32_LEAN_AND_MEAN -DNOMINMAX -D_WIN32_WINNT=0x0601 -I$SRC -I$TP/imgui -I$TP/minhook/include test/$T.cpp $O -o test/$T.exe -static -static-libgcc -static-libstdc++ -luser32 -lgdi32 -ldwmapi -ld3d9 2>&1 | grep -v "^$" | head -20
