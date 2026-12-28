#!/bin/sh
# Builds RecompThunder.exe and libtcc.dll with MinGW-w64 (cross-compiling or MSYS2). No ROMs needed.
# usage: tools/build_windows.sh <SDL3 mingw dir, .../x86_64-w64-mingw32> <ymfm checkout> <tinycc checkout> <out dir>
set -e
[ $# -eq 4 ] || { sed -n 2,3p "$0"; exit 1; }
SDL=$(realpath "$1"); Y=$(realpath "$2")/src; TCC=$(realpath "$3"); mkdir -p "$4"; OUT=$(realpath "$4")
cd "$(dirname "$0")/../runtime"
P=x86_64-w64-mingw32; O=$OUT/obj; mkdir -p "$O/tcc"
# TinyCC, only as a library that compiles into memory; its header needs a config.h
printf '#define TCC_VERSION "0.9.28rc"\n#define CONFIG_TCCDIR "."\n#define CONFIG_TCC_PREDEFS 0\n#define CONFIG_TCC_BACKTRACE 0\n#define CONFIG_TCC_BCHECK 0\n#define CONFIG_TCC_SEMLOCK 0\n' > "$O/tcc/config.h"
$P-gcc -O2 -w -s -shared -DTCC_TARGET_PE -DTCC_TARGET_X86_64 -DONE_SOURCE=1 -DLIBTCC_AS_DLL -iquote "$O/tcc" -I"$TCC" "$TCC/libtcc.c" \
    -o "$OUT/libtcc.dll" -Wl,--out-implib,"$O/libtcc.dll.a" -static-libgcc
for f in main_sdl menu crt upload launcher romset machine video gamecode helpers6301; do $P-gcc -O2 -w $EXTRA -I. -I"$SDL/include" -I"$TCC" -c $f.c -o "$O/$f.o"; done
$P-g++ -O2 -w -std=c++17 -I. -I"$Y" -c sound.cpp -o "$O/sound.o"
$P-g++ -O2 -w -std=c++17 -I"$Y" -c "$Y/ymfm_opm.cpp" -o "$O/ymfm_opm.o"
$P-windres -I. app.rc "$O/app.o"
$P-g++ -s -o "$OUT/RecompThunder.exe" "$O"/*.o -L"$SDL/lib" -L"$O" -lSDL3 -ltcc -lole32 -luuid -lshell32 -lcomctl32 -lgdi32 \
    -static-libgcc -static-libstdc++ -Wl,-Bstatic -lwinpthread -Wl,-Bdynamic -mwindows
cp "$SDL/bin/SDL3.dll" "$OUT/"
echo "Built $OUT/RecompThunder.exe"
