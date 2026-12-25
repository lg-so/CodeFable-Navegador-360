#!/usr/bin/env bash
set -euo pipefail

# Build reproduzivel do programa de diagnostico nativo (CodeFableDiag360.xex)
# sobre o xenosworks/xsdk em Linux ou WSL Debian.
#
# Pre-requisitos:
#   - XSDK clonado e compilado (libxsdk.a) em $XSDK_DIR (padrao: $HOME/xsdk)
#   - Toolchain powerpc-xsdk-elf em $XSDK_TOOLCHAIN (padrao: $HOME/xsdk-gcc)
#   - CMake >= 3.25, Ninja, Python 3.11+

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"
XSDK_DIR="${XSDK_DIR:-$HOME/xsdk}"
XSDK_TOOLCHAIN="${XSDK_TOOLCHAIN:-$HOME/xsdk-gcc}"
BUILD_DIR="$ROOT_DIR/build/diag_360"
OUT_STAGE="$ROOT_DIR/build/stage/CodeFableDiag360"
RELEASE_ZIP="$ROOT_DIR/release/CodeFable-Diag-360.zip"
HAS_KEYSTROKE="${CF_XSDK_HAS_KEYSTROKE_EX:-OFF}"

if [ ! -f "$XSDK_DIR/cmake/xsdk.cmake" ]; then
    echo "ERRO: XSDK nao encontrado em $XSDK_DIR" >&2
    exit 1
fi
if [ ! -x "$XSDK_TOOLCHAIN/bin/powerpc-xsdk-elf-gcc" ]; then
    echo "ERRO: Toolchain powerpc-xsdk-elf-gcc nao encontrado em $XSDK_TOOLCHAIN/bin" >&2
    exit 1
fi

cmake -S "$ROOT_DIR/apps/diag_360" -B "$BUILD_DIR" -G Ninja \
    -DCMAKE_TOOLCHAIN_FILE="$XSDK_DIR/cmake/xsdk.cmake" \
    -DXSDK_TOOLCHAIN="$XSDK_TOOLCHAIN" \
    -DCMAKE_BUILD_TYPE=RelWithDebInfo \
    -DCF_XSDK_HAS_KEYSTROKE_EX="$HAS_KEYSTROKE"

cmake --build "$BUILD_DIR"

rm -rf "$OUT_STAGE"
mkdir -p "$OUT_STAGE" "$ROOT_DIR/release"
cp "$BUILD_DIR/CodeFableDiag360.xex" "$OUT_STAGE/default.xex"

(cd "$ROOT_DIR/build/stage" && python3 -c "
import pathlib, zipfile
out = pathlib.Path('$RELEASE_ZIP')
with zipfile.ZipFile(out, 'w', zipfile.ZIP_DEFLATED) as zf:
    for p in sorted(pathlib.Path('CodeFableDiag360').rglob('*')):
        if p.is_file():
            zf.write(p, p.as_posix())
")

sha256sum "$OUT_STAGE/default.xex" "$RELEASE_ZIP"
echo "CONCLUIDO: $RELEASE_ZIP (executavel de DIAGNOSTICO, nao navegador completo)"
