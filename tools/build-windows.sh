#!/bin/sh
# tools/build-windows.sh <disc image> : monsterhouse.exe for 64-bit Windows, from Linux or WSL.
# The result is dist/, to be copied anywhere, with the disc image in dist/rom.
set -e
[ -f "$1" ] || { echo "usage: tools/build-windows.sh <your Monster House .iso or .ciso>" >&2; exit 1; }
iso=$(realpath "$1")
cd "$(dirname "$0")/.."
python3 -m ziglang version >/dev/null 2>&1 || { echo "Zig is missing: python3 -m pip install ziglang==0.17.1" >&2; exit 1; }

sdl=2.30.9
prefix=$PWD/build-windows/SDL2-$sdl
if [ ! -f "$prefix/built" ]; then
  mkdir -p build-windows
  curl -fL -o build-windows/sdl.tgz "https://github.com/libsdl-org/SDL/releases/download/release-$sdl/SDL2-devel-$sdl-mingw.tar.gz"
  tar -xzf build-windows/sdl.tgz -C build-windows
  cp -r "build-windows/SDL2-$sdl/x86_64-w64-mingw32/." "$prefix/"
  touch "$prefix/built"
fi
cmake -S . -B build-windows/game -G Ninja -DCMAKE_TOOLCHAIN_FILE="$PWD/cmake/windows-zig.cmake" \
  -DCMAKE_EXE_LINKER_FLAGS=-static -DGCN_OPENXR=OFF -DGCN_SDL2_PREFIX="$prefix" -DGAME_ISO="$iso"
cmake --build build-windows/game --target monsterhouse
mkdir -p dist/rom
cp build-windows/game/monsterhouse.exe dist/
echo "Done: dist/monsterhouse.exe. Put your disc image in dist/rom."
