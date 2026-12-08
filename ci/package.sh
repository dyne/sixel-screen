#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Dyne.org foundation
# Designed, written and maintained by Denis Roio <jaromil@dyne.org>
# Build in a fresh directory, stage an install, and exercise the staged consumer.
set -euo pipefail

version=${1:?version required}
target=${2:?target required}
repo=$(pwd -P)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
prefix="$work/deps"
stage="$work/install/$target"
mkdir -p "$prefix" "$stage/bin" "$repo/dist"
cc=${CC:-cc}
configure=(--prefix="$prefix" --libdir="$prefix/lib" --enable-static
    --disable-img2sixel --disable-sixel2png --disable-python
    --without-gdk-pixbuf2 --without-gd --without-libcurl --without-jpeg --without-png)
cmake_args=(-DCMAKE_C_COMPILER="$cc" -DCMAKE_BUILD_TYPE=Release
    -DCMAKE_INSTALL_PREFIX="$stage" -DCMAKE_INSTALL_LIBDIR=lib
    -DSIXEL_SCREEN_BUILD_VERSION="$version")
link=(-lm)
emulator=(env)
exe=framebuffer
case "$target" in
    linux-x86_64)
        configure+=(--enable-shared)
        cmake_args+=("-DSIXEL_SCREEN_RECEIVER_SOURCE=${SIXEL_SCREEN_RECEIVER_SOURCE:-$repo/receiver}")
        link+=('-Wl,--disable-new-dtags,-rpath,$ORIGIN/../lib')
        ;;
    macos-arm64)
        configure+=(--disable-shared)
        link+=('-Wl,-rpath,@loader_path/../lib')
        ;;
    windows-cygwin-x86_64)
        configure+=(--disable-shared)
        # CTest runs the version probe from tests/ and loads the newly built DLL.
        export PATH="$work/build:$PATH"
        exe=framebuffer.exe
        ;;
    linux-musl-*)
        triplet=$("$cc" -dumpmachine)
        bin=$(dirname "$cc")
        sdk=$(cd "$bin/../../$triplet" && pwd)
        export LDFLAGS="-L$sdk/lib -static"
        export AR="$bin/$triplet-ar" RANLIB="$bin/$triplet-ranlib"
        configure+=(--disable-shared --build="$(cc -dumpmachine)" --host="$triplet")
        export PKG_CONFIG_LIBDIR="$prefix/lib/pkgconfig:$sdk/lib/pkgconfig"
        cmake_args+=(-DSIXEL_SCREEN_BUILD_SHARED=OFF -DCMAKE_SYSTEM_NAME=Linux
            "-DCMAKE_FIND_ROOT_PATH=$prefix;$sdk;$bin/../$triplet"
            -DCMAKE_FIND_ROOT_PATH_MODE_PROGRAM=NEVER -DCMAKE_FIND_ROOT_PATH_MODE_LIBRARY=ONLY
            -DCMAKE_FIND_ROOT_PATH_MODE_INCLUDE=ONLY -DCMAKE_FIND_ROOT_PATH_MODE_PACKAGE=ONLY
            -DZLIB_INCLUDE_DIR="$sdk/include" -DZLIB_LIBRARY="$sdk/lib/libz.a"
            -DCMAKE_EXE_LINKER_FLAGS=-static)
        link+=(-static)
        case "$target" in
            linux-musl-arm_64) emulator=(qemu-aarch64);;
            linux-musl-arm_hf) emulator=(qemu-arm);;
            linux-musl-riscv_64) emulator=(qemu-riscv64);;
            linux-musl-x86_64) ;;
            *) exit 2;;
        esac
        # Upstream configure cannot run its zero-allocation probes when crossing.
        "$cc" -static -x c -o "$work/check-allocator" - <<'C'
#include <stdlib.h>
int main(void) {
    void *a = malloc(0), *b = realloc(NULL, 0);
    int failed = !a || !b;
    free(a);
    free(b);
    return failed;
}
C
        "${emulator[@]}" "$work/check-allocator"
        configure+=(ac_cv_func_malloc_0_nonnull=yes ac_cv_func_realloc_0_nonnull=yes)
        if [[ ${emulator[0]} != env ]]; then
            cmake_args+=("-DCMAKE_CROSSCOMPILING_EMULATOR=${emulator[0]}")
        fi
        ;;
    *) exit 2;;
esac

revision=72ed7d6b4a2252a6245567908c32c4e8e8c226ea
curl -fsSL --retry 3 "https://codeload.github.com/saitoha/libsixel/tar.gz/$revision" -o "$work/libsixel.tar.gz"
python3 - "$work/libsixel.tar.gz" <<'PY'
import hashlib, pathlib, sys
if hashlib.sha256(pathlib.Path(sys.argv[1]).read_bytes()).hexdigest() != 'a8af23f3e9559231ff962b32eb2007922ed8521fdce87ec5f2ac51f987b4d385':
    sys.exit('libsixel archive checksum mismatch')
PY
mkdir "$work/libsixel"
tar -xf "$work/libsixel.tar.gz" --strip-components=1 -C "$work/libsixel"
(
    cd "$work/libsixel"
    if [[ $target == linux-musl-* ]]; then cp /usr/share/misc/config.sub config.sub; fi
    CC="$cc" CFLAGS="-O2 -fPIC -std=gnu11" ./configure "${configure[@]}" || {
        grep -A20 "checking whether the C compiler works" config.log >&2 || true
        exit 1
    }
    make -C include install
    make -C src -j4 install
    make install-pkgconfigDATA
)
export PKG_CONFIG_PATH="$prefix/lib/pkgconfig"
cmake -S . -B "$work/build" "${cmake_args[@]}"
cmake --build "$work/build" --parallel 4
ctest --test-dir "$work/build" --output-on-failure --no-tests=error
cmake --install "$work/build"

# Ship libsixel with the development package, using relocatable pkg-config paths.
cp -R "$prefix/include/." "$stage/include/"
cp -R "$prefix/lib/." "$stage/lib/"
rm -f "$stage/lib/libsixel.la"
sed -e 's|^prefix=.*|prefix=${pcfiledir}/../..|' -e 's|^libdir=.*|libdir=${prefix}/lib|' "$prefix/lib/pkgconfig/libsixel.pc" > "$stage/lib/pkgconfig/libsixel.pc"
mkdir -p "$stage/share/licenses/libsixel"
cp "$work/libsixel"/LICENSE* "$stage/share/licenses/libsixel/"
if [[ $target == linux-musl-* ]]; then
    cp "$sdk/lib/libz.a" "$stage/lib/"
    cp "$sdk/include/zlib.h" "$sdk/include/zconf.h" "$stage/include/"
    cp -R "$repo/ci/musl-sdk-licenses" "$stage/share/licenses/musl-sdk"
fi
export PKG_CONFIG_PATH="$stage/lib/pkgconfig"
test "$(cd "$(pkg-config --variable=libdir libsixel)" && pwd -P)" = "$(cd "$stage/lib" && pwd -P)"
"$cc" examples/framebuffer.c -I"$stage/include" -L"$stage/lib" -lsixel-screen \
    -lsixel -lz "${link[@]}" -o "$stage/bin/$exe"
if [[ $target == linux-musl-* ]]; then
    readelf -lW "$stage/bin/$exe" > "$work/segments"
    readelf -dW "$stage/bin/$exe" > "$work/dynamic"
    if grep -q INTERP "$work/segments" || grep -q NEEDED "$work/dynamic"; then
        echo 'musl example contains a dynamic dependency' >&2
        exit 1
    fi
fi
test "$("${emulator[@]}" "$stage/bin/$exe" checksum)" = 'checksum 3b923f904405dec5'
tar -czf "$repo/dist/sixel-screen-$version-$target.tar.gz" -C "$work/install" "$target"
