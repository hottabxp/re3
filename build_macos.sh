#!/bin/sh
# Build re3 (hottabxp/re3, GTA III decompilation) natively on Apple Silicon
# without Homebrew: GLFW, mpg123 and openal-soft from source (the vendored audio libs are Windows-only), librw
# (vendored, GL3 + GLFW), Apple's OpenAL.framework skipped in favour of
# openal-soft. Everything installs under deps/.
set -eu
ROOT=$(cd "$(dirname "$0")" && pwd)
DEPS=$ROOT/deps
LOG=$ROOT/build.log
mkdir -p "$DEPS" "$ROOT/third"
cd "$ROOT"
say() { printf '\n==> %s\n' "$*"; }

say "GLFW 3.4 from source"
[ -d third/glfw ] || git clone -q --depth 1 --branch 3.4 https://github.com/glfw/glfw.git third/glfw
cmake -S third/glfw -B third/glfw/build -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=OFF \
      -DGLFW_BUILD_EXAMPLES=OFF -DGLFW_BUILD_TESTS=OFF -DGLFW_BUILD_DOCS=OFF -DCMAKE_INSTALL_PREFIX="$DEPS" > /dev/null
ninja -C third/glfw/build install | tail -1

say "mpg123 from source (vendored copy is Windows-only)"
if [ ! -d third/mpg123 ]; then
  mkdir -p third && cd third
  curl -sSL -o mpg123.tar.bz2 "https://www.mpg123.org/download/mpg123-1.32.10.tar.bz2" || curl -sSL -o mpg123.tar.bz2 "https://sourceforge.net/projects/mpg123/files/mpg123/1.32.10/mpg123-1.32.10.tar.bz2/download"
  tar xjf mpg123.tar.bz2 && mv mpg123-1.32.10 mpg123 && cd ..
fi
cmake -S third/mpg123/ports/cmake -B third/mpg123/build -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=OFF \
      -DCMAKE_INSTALL_PREFIX="$DEPS" > /dev/null
ninja -C third/mpg123/build install | tail -1

say "openal-soft from source (vendored copy is Windows-only)"
[ -d third/openal-soft ] || git clone -q --depth 1 --branch 1.24.3 https://github.com/kcat/openal-soft.git third/openal-soft
cmake -S third/openal-soft -B third/openal-soft/build -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=OFF \
      -DALSOFT_EXAMPLES=OFF -DALSOFT_TESTS=OFF -DALSOFT_UTILS=OFF -DALSOFT_BACKEND_WAVE=OFF \
      -DCMAKE_INSTALL_PREFIX="$DEPS" > /dev/null
ninja -C third/openal-soft/build install | tail -1

say "re3 (librw GL3 + GLFW, OpenAL)"
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo \
      -DCMAKE_PREFIX_PATH="$DEPS" -DMPG123_INCLUDE_DIR="$DEPS/include" -DMPG123_LIBRARIES="$DEPS/lib/libmpg123.a" -DOPENAL_INCLUDE_DIR="$DEPS/include" -DOPENAL_LIBRARY="$DEPS/lib/libopenal.a" -DCMAKE_FIND_FRAMEWORK=NEVER \
      -DLIBRW_GL3_GFXLIB=GLFW -DRE3_INSTALL=OFF > /dev/null
ninja -C build | tail -1
ls -la build/src/re3 && file build/src/re3 | cut -c1-120
say "done"
