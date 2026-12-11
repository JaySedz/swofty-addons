#!/bin/sh
# 1.0.13: builds bin/ai-helmets-helper, the AI Helmets page's Linux helper, on Linux or in WSL's Ubuntu. From Windows,
# in the ai-helmets folder:   wsl -d Ubuntu -u root -- sh build_linux.sh
# A static program (no libraries needed on the player's PC), with the same third_party libraries as the Windows one
# (zstd decoder, libarchive with zlib, liblzma and bzip2), built once into $HOME/ai-helmets-deps (fast; /mnt/c is slow).
set -e
cd "$(dirname "$0")"
HERE="$(pwd)"
command -v cmake >/dev/null || { apt-get update; DEBIAN_FRONTEND=noninteractive apt-get install -y build-essential cmake; }
D="$HOME/ai-helmets-deps"
TP="$HERE/third_party"
if [ ! -f "$D/lib/libarchive.a" ]; then
    rm -rf "$D" && mkdir -p "$D/lib" "$D/include" "$D/obj/zlib" "$D/obj/bz2"
    echo "== zlib"
    for f in adler32 compress crc32 deflate gzclose gzlib gzread gzwrite infback inffast inflate inftrees trees uncompr zutil; do
        gcc -O2 -DHAVE_UNISTD_H -DHAVE_STDARG_H -c "$TP/zlib/$f.c" -o "$D/obj/zlib/$f.o"
    done
    ar rcs "$D/lib/libz.a" "$D"/obj/zlib/*.o
    cp "$TP/zlib/zlib.h" "$TP/zlib/zconf.h" "$D/include/"
    echo "== bzip2"
    for f in blocksort huffman crctable randtable compress decompress bzlib; do
        gcc -O2 -c "$TP/bzip2/$f.c" -o "$D/obj/bz2/$f.o"
    done
    ar rcs "$D/lib/libbz2.a" "$D"/obj/bz2/*.o
    cp "$TP/bzip2/bzlib.h" "$D/include/"
    echo "== liblzma"
    cmake -S "$TP/xz" -B "$D/build/xz" -DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=OFF -DBUILD_TESTING=OFF -DENABLE_NLS=OFF >"$D/xz.log" 2>&1 || { cat "$D/xz.log"; exit 1; }
    cmake --build "$D/build/xz" --target liblzma -j"$(nproc)" >>"$D/xz.log" 2>&1 || { cat "$D/xz.log"; exit 1; }
    cp "$D/build/xz/liblzma.a" "$D/lib/"
    cp -r "$TP/xz/src/liblzma/api/." "$D/include/"
    echo "== libarchive"
    # only the reader and the formats it needs, as build_deps.bat
    cmake -S "$TP/libarchive" -B "$D/build/libarchive" -DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=OFF \
      -DENABLE_TAR=OFF -DENABLE_CPIO=OFF -DENABLE_CAT=OFF -DENABLE_UNZIP=OFF -DENABLE_TEST=OFF -DENABLE_INSTALL=OFF \
      -DENABLE_OPENSSL=OFF -DENABLE_MBEDTLS=OFF -DENABLE_NETTLE=OFF -DENABLE_CNG=OFF -DENABLE_LIBB2=OFF -DENABLE_LZ4=OFF -DENABLE_LZO=OFF -DENABLE_ZSTD=OFF \
      -DENABLE_LIBXML2=OFF -DENABLE_EXPAT=OFF -DENABLE_PCREPOSIX=OFF -DENABLE_PCRE2POSIX=OFF -DENABLE_LIBGCC=OFF -DENABLE_ICONV=OFF -DENABLE_ACL=OFF -DENABLE_XATTR=OFF -DPOSIX_REGEX_LIB=NONE \
      -DENABLE_ZLIB=ON -DZLIB_INCLUDE_DIR="$D/include" -DZLIB_LIBRARY="$D/lib/libz.a" \
      -DENABLE_LZMA=ON -DLIBLZMA_INCLUDE_DIR="$D/include" -DLIBLZMA_LIBRARY="$D/lib/liblzma.a" \
      -DENABLE_BZip2=ON -DBZIP2_INCLUDE_DIR="$D/include" -DBZIP2_LIBRARIES="$D/lib/libbz2.a" -DBZIP2_LIBRARY_RELEASE="$D/lib/libbz2.a" \
      >"$D/libarchive.log" 2>&1 || { cat "$D/libarchive.log"; exit 1; }
    cmake --build "$D/build/libarchive" --target archive_static -j"$(nproc)" >>"$D/libarchive.log" 2>&1 || { cat "$D/libarchive.log"; exit 1; }
    cp "$D/build/libarchive/libarchive/libarchive.a" "$D/lib/"
    cp "$TP/libarchive/libarchive/archive.h" "$TP/libarchive/libarchive/archive_entry.h" "$D/include/"
fi
echo "== zstd decoder"
Z="$TP/zstd/lib"
mkdir -p "$D/obj/zstd"
for f in common/debug common/entropy_common common/error_private common/fse_decompress common/xxhash common/zstd_common decompress/huf_decompress decompress/zstd_ddict decompress/zstd_decompress decompress/zstd_decompress_block; do
    gcc -O2 -DZSTD_DISABLE_ASM -c "$Z/$f.c" -o "$D/obj/zstd/$(basename $f).o"
done
echo "== bin/ai-helmets-helper"
mkdir -p bin
g++ -std=c++2c -O2 -static -s -Wall -Wno-unused -Inative/include -I"$D/include" helper/src/main.cpp "$D"/obj/zstd/*.o \
    "$D/lib/libarchive.a" "$D/lib/liblzma.a" "$D/lib/libbz2.a" "$D/lib/libz.a" -lpthread -o bin/ai-helmets-helper
echo "built bin/ai-helmets-helper"
