#!/usr/bin/env bash
# link + run every Wine suite against the current build/*.o (does not touch out/dinput8.dll)
cd "$(dirname "$0")/.."
SRC=src; TP=src/third_party; OBJ=build
ALL="$OBJ/botai.o $OBJ/bots.o $OBJ/gamediag.o $OBJ/gamestate.o $OBJ/hooks.o $OBJ/inputblock.o $OBJ/log.o $OBJ/menu.o $OBJ/mhutil.o $OBJ/rtti.o $OBJ/track.o $OBJ/xinput_virtual.o $OBJ/botini.o $OBJ/botmenu.o $OBJ/mh_buffer.o $OBJ/mh_hook.o $OBJ/mh_trampoline.o $OBJ/mh_hde32.o $OBJ/ig_imgui.o $OBJ/ig_imgui_draw.o $OBJ/ig_imgui_tables.o $OBJ/ig_imgui_widgets.o $OBJ/ig_imgui_impl_dx9.o $OBJ/ig_imgui_impl_win32.o"
EX=$(echo $ALL | sed "s#$OBJ/gamediag.o##; s#$OBJ/xinput_virtual.o##; s#$OBJ/hooks.o##")
# Uses WINEPREFIX if it is set; otherwise Wine's default prefix.
rc=0
for T in ${@:-v073test v072test v071test v070test v064test v063test v062test v061test v060test statetest doortest grasstest racktest aitest logtest}; do
  case $T in v061test|v062test|statetest|v071test|v072test|v073test) O=$EX;; logtest) O=$OBJ/log.o;; *) O=$ALL;; esac
  i686-w64-mingw32-g++ -O1 -std=c++17 -fno-exceptions -fno-rtti -DWIN32_LEAN_AND_MEAN -DNOMINMAX -D_WIN32_WINNT=0x0601 -I$SRC -I$TP/imgui -I$TP/minhook/include test/$T.cpp $O -o test/$T.exe -static -static-libgcc -static-libstdc++ -luser32 -lgdi32 -ldwmapi -ld3d9 || { echo "LINK FAIL $T"; rc=1; continue; }
  out=$(wine test/$T.exe all 2>/dev/null); e=$?
  echo "$out" > test/$T.out
  n=$(echo "$out" | grep -c "FAIL")
  echo "== $T exit $e fails $n :: $(echo "$out" | tail -1)"
  [ $e -ne 0 ] && rc=1
done
exit $rc
