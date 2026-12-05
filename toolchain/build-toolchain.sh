#!/bin/bash

set -e

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
PREFIX="${1#--prefix=}"
PREFIX="${PREFIX:-$SCRIPT_DIR/cross}"
SYSROOT="$SCRIPT_DIR/sysroot"
BUILD_DIR="$SCRIPT_DIR/build"
PATCHES_DIR="$SCRIPT_DIR/patches"

GCC_VERSION="${GCC_VERSION:-14.2.0}"
BINUTILS_VERSION="${BINUTILS_VERSION:-2.43.1}"
TARGET="x86_64-pinex"

JOBS="${JOBS:-$(nproc 2>/dev/null || echo 4)}"

echo "=== Pinex OS Toolchain Builder ==="
echo "  Target:        $TARGET"
echo "  Prefix:        $PREFIX"
echo "  Sysroot:       $SYSROOT"
echo "  GCC:           $GCC_VERSION"
echo "  Binutils:      $BINUTILS_VERSION"
echo "  Jobs:          $JOBS"
echo ""

download() {
    local url="$1"
    local archive="$2"
    if [ ! -f "$archive" ]; then
        echo "[DL] $url"
        wget -q --show-progress "$url" -O "$archive" || curl -L "$url" -o "$archive"
    else
        echo "[DL] Already have $archive"
    fi
}

mkdir -p "$BUILD_DIR"

cd "$SCRIPT_DIR"
download "https://ftp.gnu.org/gnu/binutils/binutils-$BINUTILS_VERSION.tar.xz" \
    "binutils-$BINUTILS_VERSION.tar.xz"
download "https://ftp.gnu.org/gnu/gcc/gcc-$GCC_VERSION/gcc-$GCC_VERSION.tar.xz" \
    "gcc-$GCC_VERSION.tar.xz"

extract() {
    local archive="$1"
    local dir="$2"
    if [ ! -d "$dir" ]; then
        echo "[EXTRACT] $archive"
        tar xf "$archive"
    else
        echo "[EXTRACT] $dir already exists"
    fi
}

extract "binutils-$BINUTILS_VERSION.tar.xz" "binutils-$BINUTILS_VERSION"
extract "gcc-$GCC_VERSION.tar.xz" "gcc-$GCC_VERSION"

echo ""
echo "[PATCH] Applying Pinex target configuration..."

GCC_CONFIG_DIR="gcc-$GCC_VERSION/gcc/config/pinex"
mkdir -p "$GCC_CONFIG_DIR"
if [ -d "$PATCHES_DIR/gcc/config/pinex" ]; then
    cp -v "$PATCHES_DIR/gcc/config/pinex/"* "$GCC_CONFIG_DIR/"
fi

if ! grep -q "x86_64-\*-pinex" "gcc-$GCC_VERSION/gcc/config.gcc" 2>/dev/null; then
    sed -i '/x86_64-\*-elf\*)/a\
x86_64-*-pinex*)\
    tm_file="\$tm_file i386/unix.h i386/att.h elfos.h glibc-stdint.h pinex/pinex.h"\
    tmake_file="pinex/t-pinex"\
    gas=yes\
    gnu_ld=yes\
    default_mmu=elf\
    ;;
' "gcc-$GCC_VERSION/gcc/config.gcc"
    echo "  [OK] Added x86_64-*-pinex* to config.gcc"
else
    echo "  [SKIP] Already in config.gcc"
fi

if ! grep -q "x86_64-\*-pinex" "binutils-$BINUTILS_VERSION/bfd/config.bfd" 2>/dev/null; then
    sed -i '/x86_64-\*-cloudabi\*)/a\
  x86_64-*-pinex*)\
    targ_defvec=x86_64_elf64_vec\
    targ_selvecs="i386_elf32_vec x86_64_elf64_vec"\
    want64=true\
    ;;
' "binutils-$BINUTILS_VERSION/bfd/config.bfd"
    echo "  [OK] Added x86_64-*-pinex* to bfd/config.bfd"
else
    echo "  [SKIP] Already in bfd/config.bfd"
fi

if ! grep -q "x86_64-\*-pinex" "binutils-$BINUTILS_VERSION/gas/configure.tgt" 2>/dev/null; then
    sed -i '/x86_64-\*-cloudabi\*)/a\
  x86_64-*-pinex*)    fmt=elf ;;
' "binutils-$BINUTILS_VERSION/gas/configure.tgt"
    echo "  [OK] Added x86_64-*-pinex* to gas/configure.tgt"
else
    echo "  [SKIP] Already in gas/configure.tgt"
fi

if ! grep -q "x86_64-\*-pinex" "binutils-$BINUTILS_VERSION/ld/configure.tgt" 2>/dev/null; then
    sed -i '/x86_64-\*-cloudabi\*)/a\
x86_64-*-pinex*)    targ_emul=elf_x86_64 ;;
' "binutils-$BINUTILS_VERSION/ld/configure.tgt"
    echo "  [OK] Added x86_64-*-pinex* to ld/configure.tgt"
else
    echo "  [SKIP] Already in ld/configure.tgt"
fi

echo ""
echo "[GCC] Downloading prerequisites..."
cd "gcc-$GCC_VERSION"
./contrib/download_prerequisites 2>/dev/null || echo "  (continuing without download_prerequisites)"
cd "$SCRIPT_DIR"

echo ""
echo "[BINUTILS] Configuring..."
mkdir -p "$BUILD_DIR/build-binutils"
cd "$BUILD_DIR/build-binutils"
"$SCRIPT_DIR/binutils-$BINUTILS_VERSION/configure" \
    --target="$TARGET" \
    --prefix="$PREFIX" \
    --with-sysroot="$SYSROOT" \
    --enable-targets=x86_64-elf \
    --disable-nls \
    --disable-werror \
    --disable-gdb \
    --disable-libdecnumber \
    --disable-readline \
    2>&1 | tail -5
echo "[BINUTILS] Building..."
make -j"$JOBS" 2>&1 | tail -5
echo "[BINUTILS] Installing..."
make install 2>&1 | tail -5
export PATH="$PREFIX/bin:$PATH"
cd "$SCRIPT_DIR"

echo ""
echo "[GCC] Configuring stage 1 (C only)..."
mkdir -p "$BUILD_DIR/build-gcc"
cd "$BUILD_DIR/build-gcc"
"$SCRIPT_DIR/gcc-$GCC_VERSION/configure" \
    --target="$TARGET" \
    --prefix="$PREFIX" \
    --with-sysroot="$SYSROOT" \
    --enable-languages=c \
    --without-headers \
    --disable-nls \
    --disable-libssp \
    --disable-libgomp \
    --disable-libquadmath \
    --disable-threads \
    --disable-shared \
    --enable-initfini-array \
    --disable-libstdcxx \
    --with-newlib \
    2>&1 | tail -5

echo "[GCC] Building (this takes a while)..."
make -j"$JOBS" all-gcc 2>&1 | tail -10
echo "[GCC] Installing..."
make install-gcc 2>&1 | tail -5
cd "$SCRIPT_DIR"

echo ""
echo "[LIBGCC] Building..."
cd "$BUILD_DIR/build-gcc"
make -j"$JOBS" all-target-libgcc 2>&1 | tail -10
make install-target-libgcc 2>&1 | tail -5
cd "$SCRIPT_DIR"

echo ""
echo "[SYSROOT] Installing CRT and libpinex..."
mkdir -p "$SYSROOT/usr/lib" "$SYSROOT/usr/include"

make -C "$SCRIPT_DIR" clean 2>/dev/null || true
make -C "$SCRIPT_DIR" all 2>/dev/null || true

cp -v "$SCRIPT_DIR/crt/crt0.o"   "$SYSROOT/usr/lib/"
cp -v "$SCRIPT_DIR/crt/crti.o"   "$SYSROOT/usr/lib/"
cp -v "$SCRIPT_DIR/crt/crtn.o"   "$SYSROOT/usr/lib/"
cp -v "$SCRIPT_DIR/build/libpinex.a" "$SYSROOT/usr/lib/" 2>/dev/null || true
cp -v "$SCRIPT_DIR/build/libpinex.a" "$SYSROOT/usr/lib/libc.a" 2>/dev/null || true
mkdir -p "$SYSROOT/usr/include/pinex" "$SYSROOT/usr/include/sys"
cp -v "$SCRIPT_DIR/../include/pinex/syscall.h" "$SYSROOT/usr/include/pinex/" 2>/dev/null || true
cp -v "$SCRIPT_DIR/headers/"*.h "$SYSROOT/usr/include/" 2>/dev/null || true
cp -v "$SCRIPT_DIR/headers/sys/"*.h "$SYSROOT/usr/include/sys/" 2>/dev/null || true

cp -v "$SCRIPT_DIR/crt/pinex.ld" "$PREFIX/$TARGET/lib/"

echo ""
echo "=== Toolchain build complete! ==="
echo "  Cross-compiler: $PREFIX/bin/$TARGET-gcc"
echo "  Sysroot:        $SYSROOT"
echo ""
echo "  Test:"
echo "    $PREFIX/bin/$TARGET-gcc -o hello hello.c -T $PREFIX/$TARGET/lib/pinex.ld"
