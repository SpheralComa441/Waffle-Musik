#!/usr/bin/env bash
# Builds Waffle-Musik.exe. Needs only: sudo apt install gcc-mingw-w64-x86-64
set -euo pipefail
cd "$(dirname "$0")/.."

tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

x86_64-w64-mingw32-windres -c 65001 -I src src/waffle.rc "$tmp/waffle.o"
x86_64-w64-mingw32-gcc -std=gnu11 -Os -s -municode -mwindows \
    -Wall -Wextra -Werror -D_WIN32_WINNT=0x0A00 -DWINVER=0x0A00 \
    -Wl,--dynamicbase,--nxcompat,--high-entropy-va \
    src/waffle.c "$tmp/waffle.o" -o Waffle-Musik.exe -static-libgcc

echo "Built Waffle-Musik.exe ($(wc -c < Waffle-Musik.exe) bytes)"
