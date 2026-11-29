#!/usr/bin/env bash
set -e; cd "$(dirname "$0")/.."
i686-w64-mingw32-g++ -O1 -std=c++17 -fno-exceptions -fno-rtti -DWIN32_LEAN_AND_MEAN -DNOMINMAX -D_WIN32_WINNT=0x0601 -Isrc test/kbtest.cpp build/log.o -o test/kbtest.exe -static -static-libgcc -static-libstdc++ -luser32 2>&1 | head -20
