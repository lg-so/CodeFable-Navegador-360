#!/usr/bin/env bash
set -euo pipefail

# Build reproduzivel do CodeFable Navegador 360 v0.3 (CodeFableNavegador360/default.xex)
# sobre xenosworks/xsdk + mbedtls-xenon + curl-xenon (WS/WSS) + QuickJS-NG +
# stb_image + stb_truetype + libwebp + nanosvg + dr_libs + pl_mpeg.

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"

XSDK_DIR="${XSDK_DIR:-$HOME/nav360-xsdk}"
XSDK_TOOLCHAIN="${XSDK_TOOLCHAIN:-$HOME/xsdk-gcc}"
QUICKJS_DIR="${CF_QUICKJS_DIR:-$HOME/cf/.deps/js}"
MBEDTLS_DIR="${CF_MBEDTLS_DIR:-$HOME/cf/.deps/tls}"
CURL_DIR="${CF_CURL_DIR:-$HOME/cf/.deps/curl}"
STB_DIR="${CF_STB_DIR:-$HOME/nav360-deps/stb}"
LIBWEBP_DIR="${CF_LIBWEBP_DIR:-$HOME/nav360-deps/libwebp}"
NANOSVG_DIR="${CF_NANOSVG_DIR:-$HOME/nav360-deps/nanosvg}"
DR_LIBS_DIR="${CF_DR_LIBS_DIR:-$HOME/nav360-deps/dr_libs}"
PL_MPEG_DIR="${CF_PL_MPEG_DIR:-$HOME/nav360-deps/pl_mpeg}"
ZLIB_DIR="${CF_ZLIB_DIR:-$HOME/nav360-deps/zlib}"
WASM3_DIR="${CF_WASM3_DIR:-$HOME/nav360-deps/wasm3}"
FFMPEG_PREFIX="${CF_FFMPEG_PREFIX:-$ROOT_DIR/build/prefix_360_ff}"
FONT_REG_SRC="${CF_FONT_REGULAR:-$HOME/nav360-deps/fonts/NotoSans-Static.ttf}"
FONT_BOLD_SRC="${CF_FONT_BOLD:-$HOME/nav360-deps/fonts/NotoSans-Bold.ttf}"
CA_SRC="${CF_CA_BUNDLE:-/etc/ssl/certs/ca-certificates.crt}"
HAS_KEYSTROKE="${CF_XSDK_HAS_KEYSTROKE_EX:-ON}"

BUILD_MBEDTLS="$ROOT_DIR/build/mbedtls_360"
PREFIX_MBEDTLS="$ROOT_DIR/build/prefix_360"
BUILD_DIR="$ROOT_DIR/build/browser_360"
STAGE_DIR="$ROOT_DIR/build/stage/CodeFableNavegador360"
RELEASE_ZIP="$ROOT_DIR/release/CodeFable-Navegador-360.zip"

if [ ! -f "$XSDK_DIR/cmake/xsdk.cmake" ]; then
    echo "ERRO: XSDK nao encontrado em $XSDK_DIR" >&2
    exit 1
fi
if [ ! -x "$XSDK_TOOLCHAIN/bin/powerpc-xsdk-elf-gcc" ]; then
    echo "ERRO: Toolchain powerpc-xsdk-elf-gcc nao encontrado em $XSDK_TOOLCHAIN/bin" >&2
    exit 1
fi

echo "=== 1. Compilando e instalando mbedtls-xenon (TLS 1.2) ==="
cmake -S "$MBEDTLS_DIR" -B "$BUILD_MBEDTLS" -G Ninja \
    -DCMAKE_TOOLCHAIN_FILE="$XSDK_DIR/cmake/xsdk.cmake" \
    -DXSDK_TOOLCHAIN="$XSDK_TOOLCHAIN" \
    -DCMAKE_BUILD_TYPE=Release \
    -DENABLE_TESTING=OFF \
    -DENABLE_PROGRAMS=OFF \
    -DCMAKE_INSTALL_PREFIX="$PREFIX_MBEDTLS"
cmake --build "$BUILD_MBEDTLS"
cmake --install "$BUILD_MBEDTLS"

echo "=== 2. Compilando CodeFableNavegador360.xex (Versao Final 1.0) ==="
cmake -S "$ROOT_DIR/apps/browser_360" -B "$BUILD_DIR" -G Ninja \
    -DCMAKE_TOOLCHAIN_FILE="$XSDK_DIR/cmake/xsdk.cmake" \
    -DXSDK_TOOLCHAIN="$XSDK_TOOLCHAIN" \
    -DCMAKE_BUILD_TYPE=RelWithDebInfo \
    -DCF_XSDK_HAS_KEYSTROKE_EX="$HAS_KEYSTROKE" \
    -DCF_QUICKJS_DIR="$QUICKJS_DIR" \
    -DCF_CURL_DIR="$CURL_DIR" \
    -DCF_STB_DIR="$STB_DIR" \
    -DCF_LIBWEBP_DIR="$LIBWEBP_DIR" \
    -DCF_NANOSVG_DIR="$NANOSVG_DIR" \
    -DCF_DR_LIBS_DIR="$DR_LIBS_DIR" \
    -DCF_PL_MPEG_DIR="$PL_MPEG_DIR" \
    -DCF_ZLIB_DIR="$ZLIB_DIR" \
    -DCF_WASM3_DIR="$WASM3_DIR" \
    -DCF_FFMPEG_PREFIX="$FFMPEG_PREFIX" \
    -DMbedTLS_DIR="$PREFIX_MBEDTLS/lib/cmake/MbedTLS"
cmake --build "$BUILD_DIR"

echo "=== 3. Empacotando release/CodeFable-Navegador-360.zip (Versao Final 1.0) ==="
rm -rf "$STAGE_DIR"
mkdir -p "$STAGE_DIR" "$ROOT_DIR/release"
cp "$BUILD_DIR/CodeFableNavegador360.xex" "$STAGE_DIR/default.xex"
if [ -f "$CA_SRC" ]; then
    cp "$CA_SRC" "$STAGE_DIR/cacert.pem"
else
    echo "ERRO: Bundle CA nao encontrado em $CA_SRC" >&2
    exit 1
fi
if [ -f "$FONT_REG_SRC" ]; then
    cp "$FONT_REG_SRC" "$STAGE_DIR/font.ttf"
fi
if [ -f "$FONT_BOLD_SRC" ]; then
    cp "$FONT_BOLD_SRC" "$STAGE_DIR/font_b.ttf"
fi
if [ -f "$ROOT_DIR/docs/THIRD_PARTY_LICENSES.txt" ]; then
    cp "$ROOT_DIR/docs/THIRD_PARTY_LICENSES.txt" "$STAGE_DIR/LICENSES.txt"
fi

(cd "$ROOT_DIR/build/stage" && python3 -c "
import pathlib, zipfile
out = pathlib.Path('$RELEASE_ZIP')
with zipfile.ZipFile(out, 'w', zipfile.ZIP_DEFLATED) as zf:
    for p in sorted(pathlib.Path('CodeFableNavegador360').rglob('*')):
        if p.is_file():
            zf.write(p, p.as_posix())
")

sha256sum "$STAGE_DIR"/* "$RELEASE_ZIP"
echo "CONCLUIDO: $RELEASE_ZIP (v1.0)"
