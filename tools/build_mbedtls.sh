#!/bin/sh
# Descarrega (com SHA-256 fixo) e compila o mbedTLS: build_mbedtls.sh host|ps5
set -e
cd "$(dirname "$0")/.."
T=mbedtls-3.6.8
D="$PWD/build/mbedtls"
mkdir -p "$D"
[ -f "$D/$T.tar.bz2" ] || curl -fsSL -o "$D/$T.tar.bz2" \
  "https://github.com/Mbed-TLS/mbedtls/releases/download/$T/$T.tar.bz2"
echo "bc54b818e87f49c0b3281dd85d24adaede0e63b4e822e3fbd49c005a38b9595b  $D/$T.tar.bz2" | sha256sum -c -
[ -d "$D/$T" ] || tar -xjf "$D/$T.tar.bz2" -C "$D"
if [ "$1" = ps5 ]; then
  S="${PS5_PAYLOAD_SDK:?defina PS5_PAYLOAD_SDK}"
  set -- ps5 -DCMAKE_SYSTEM_NAME=FreeBSD -DCMAKE_SYSTEM_PROCESSOR=x86_64 \
    -DCMAKE_C_COMPILER="$S/bin/prospero-clang" -DCMAKE_AR="$S/bin/prospero-ar" \
    -DCMAKE_RANLIB="$S/bin/prospero-ranlib"
else
  set -- host
fi
W=$1; shift
cmake -S "$D/$T" -B "$D/$W" "$@" -DCMAKE_BUILD_TYPE=MinSizeRel \
  -DENABLE_PROGRAMS=OFF -DENABLE_TESTING=OFF -DMBEDTLS_FATAL_WARNINGS=OFF >/dev/null
cmake --build "$D/$W" --parallel 4 >/dev/null
