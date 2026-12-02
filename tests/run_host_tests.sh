#!/bin/bash
# Astra Duo iPhone — essais exécutables sans iPhone (Linux ou macOS).
#   géométrie des écrans · reconnaissance et extraction ZIP · interface web (si Playwright)
#   frontal libretro avec un vrai moteur mGBA (si MGBA_CORE pointe vers mgba_libretro.so/.dylib)
set -euo pipefail
cd "$(dirname "$0")/.."
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT
CC="${CC:-cc}"
SAN="-fsanitize=address,undefined"
[ "$(uname)" = Darwin ] && SAN=""

echo "== Géométrie des écrans"
$CC -std=gnu11 -O1 -g $SAN tests/layout_test.c AstraDuo/Core/astra_layout.c -o "$TMP/layout" -lm
"$TMP/layout" | tail -n 1

echo "== Import (reconnaissance, ZIP)"
$CC -std=gnu11 -O1 -g $SAN tests/import_test.c AstraDuo/Core/astra_detect.c AstraDuo/Core/astra_zip.c -o "$TMP/import" -lz
mkdir -p "$TMP/imp" && "$TMP/import" tests/fixtures "$TMP/imp" | tail -n 1

if [ -n "${MGBA_CORE:-}" ]; then
  echo "== Frontal libretro avec $MGBA_CORE"
  $CC -std=gnu11 -O1 -g $SAN tests/host_core_test.c AstraDuo/Core/astra_core.c AstraDuo/Core/astra_audio.c -o "$TMP/core" -ldl -lpthread -lm
  mkdir -p "$TMP/core-run" && ASAN_OPTIONS=detect_leaks=0 "$TMP/core" "$MGBA_CORE" tests/fixtures/test.gba tests/fixtures/test.gb "$TMP/core-run" | tail -n 1
else
  echo "== Frontal libretro : ignoré (définir MGBA_CORE)"
fi

if node -e "require('/opt/npm-tools/node_modules/playwright')" 2>/dev/null; then
  echo "== Interface web (Chromium)"
  node tests/web_ui_test.cjs
fi
