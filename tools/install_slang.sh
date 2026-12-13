#!/usr/bin/env bash
# Kompilator shaderów Slang (slangc) - jedyny kompilator shaderów silnika (assets/shaders: *.slang i starsze *.slang,
# które Slang czyta jako HLSL). Pobiera wydanie z GitHuba do third_party/slang-<wersja>/ (tak jak KTX-Software);
# CMake (cmake/ProjectSettings.cmake) szuka slangc najpierw tam, potem w PATH.
#
# Użycie:  tools/install_slang.sh            - wersja przypięta niżej
#          SLANG_VERSION=2026.24 tools/install_slang.sh
# Paczka "glibc-2.28" działa także na starszych systemach (kontener Ubuntu w tools/build_release.sh).
set -euo pipefail

VERSION="${SLANG_VERSION:-2026.24}"
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
DEST="$ROOT/third_party/slang-$VERSION"
ARCHIVE="slang-$VERSION-linux-x86_64-glibc-2.28.tar.gz"
URL="https://github.com/shader-slang/slang/releases/download/v$VERSION/$ARCHIVE"

if [[ -x "$DEST/bin/slangc" ]]; then
    echo "Slang $VERSION już jest: $DEST/bin/slangc"
    exit 0
fi

TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT
echo "Pobieranie $URL"
curl -fL --retry 3 -o "$TMP/$ARCHIVE" "$URL"
mkdir -p "$DEST"
tar -xzf "$TMP/$ARCHIVE" -C "$DEST"
"$DEST/bin/slangc" -v
echo "Zainstalowano: $DEST/bin/slangc (przebuduj: cmake -B build, cmake --build build)"
