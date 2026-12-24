#!/bin/bash
# linux.sh <SDL3 source folder> [jobs] [CMake options]: builds the Linux x64 package from the repository root.
# Needs clang, cmake, ninja, python3 and the headers of OpenSSL 3, libcurl, X11, Wayland, libGL, udev, ALSA and PulseAudio.
# NO_SDL_TTF: the interface text comes from PPSSPP's own font atlas, as on the Switch.
set -e
cd "$(dirname "$0")/.."; SDL=$1; J=${2:-$(nproc)}; shift 2 || shift; B=Lab/linux; mkdir -p $B
export CC=clang CXX=clang++
[ -f $B/sdl/lib/libSDL3.a ] || { cmake -G Ninja -S "$SDL" -B $B/sdl_build -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$PWD/$B/sdl" -DCMAKE_INSTALL_LIBDIR=lib \
  -DCMAKE_C_FLAGS="-ffile-prefix-map=$(realpath "$SDL")=SDL" -DSDL_SHARED=OFF -DSDL_STATIC=ON -DSDL_TEST_LIBRARY=OFF -DSDL_TESTS=OFF -DSDL_EXAMPLES=OFF -DSDL_CAMERA=OFF; ninja -C $B/sdl_build -j$J install; }
PYTHONPATH=Montick python3 -B -c "import pathlib, stage; stage.stage(pathlib.Path('Montick/client/runtime').resolve())"
mkdir -p $B/build; cmp -s Montick/version.cpp.in $B/build/git-version.cpp || cp Montick/version.cpp.in $B/build/git-version.cpp
# GLEW_NO_GLU: no GLU header needed. The program carries its own ffmpeg, png, zip and zstd.
cmake -G Ninja -S . -B $B/build -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="$PWD/$B/sdl" -DSDL3_DIR="$PWD/$B/sdl/lib/cmake/SDL3" -DCMAKE_CXX_FLAGS=-DGLEW_NO_GLU -DCMAKE_C_FLAGS=-DGLEW_NO_GLU \
  -DUSING_X11_VULKAN=ON -DUSE_WAYLAND_WSI=ON -DUSE_SYSTEM_FFMPEG=OFF -DUSE_SYSTEM_LIBPNG=OFF -DUSE_DISCORD=OFF -DUSE_CCACHE=OFF -DHEADLESS=OFF -DUNITTEST=OFF -DNO_SDL_TTF=ON "$@" -DCMAKE_EXE_LINKER_FLAGS="-static-libstdc++ -static-libgcc"
ninja -C $B/build -j$J PPSSPPSDL
strip -o $B/PPSSPP-Montick $B/build/PPSSPPSDL
python3 -B Montick/portable_linux.py $B/PPSSPP-Montick "$B/PPSSPP-Montick-Infra-R$(tr -dc 0-9 < Montick/update/revision.txt)-Linux-x64.tar.gz"
