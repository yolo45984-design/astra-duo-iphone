#!/bin/bash
# Astra Duo iPhone — récupération des moteurs iOS et de MoltenVK.
#
# Moteurs : compilations iOS arm64 officielles de libretro (buildbot), non
# modifiées, emballées en .framework pour être signées par Sideloadly.
# MoltenVK : dernière version publiée par Khronos (Vulkan sur Metal).
# Les empreintes SHA-256 sont notées dans AstraDuo/Resources/cores-versions.txt.
#
# Usage : scripts/fetch-cores.sh            (depuis la racine du projet, sur macOS)
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
OUT="$ROOT/Frameworks"
WORK="$ROOT/.cores-download"
BUILDBOT="https://buildbot.libretro.com/nightly/apple/ios-arm64/latest"
VERSIONS="$ROOT/AstraDuo/Resources/cores-versions.txt"

# nom du framework : fichier sur le buildbot
CORES=(
  "melonds:melonds_libretro_ios.dylib.zip"
  "azahar:azahar_libretro.dylib.zip"
  "dolphin:dolphin_libretro.dylib.zip"
  "mgba:mgba_libretro.dylib.zip"
)

rm -rf "$WORK"
mkdir -p "$WORK" "$OUT"
{
  echo "Moteurs téléchargés le $(date -u '+%d/%m/%Y à %H:%M') UTC depuis $BUILDBOT"
  echo
} > "$VERSIONS"

make_framework() {
  local name="$1" dylib="$2"
  local fw="$OUT/$name.framework"
  rm -rf "$fw"
  mkdir -p "$fw"
  cp "$dylib" "$fw/$name"
  chmod 755 "$fw/$name"
  install_name_tool -id "@rpath/$name.framework/$name" "$fw/$name"
  cat > "$fw/Info.plist" <<EOF
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
  <key>CFBundleDevelopmentRegion</key><string>fr</string>
  <key>CFBundleExecutable</key><string>$name</string>
  <key>CFBundleIdentifier</key><string>fr.astra.duo.core.$name</string>
  <key>CFBundleInfoDictionaryVersion</key><string>6.0</string>
  <key>CFBundleName</key><string>$name</string>
  <key>CFBundlePackageType</key><string>FMWK</string>
  <key>CFBundleShortVersionString</key><string>1.0</string>
  <key>CFBundleVersion</key><string>1</string>
  <key>CFBundleSupportedPlatforms</key><array><string>iPhoneOS</string></array>
  <key>MinimumOSVersion</key><string>14.0</string>
</dict>
</plist>
EOF
  # Signature ad hoc ; Sideloadly signe ensuite avec ton identifiant Apple.
  codesign --force --sign - --timestamp=none "$fw/$name" >/dev/null 2>&1 || true
}

for entry in "${CORES[@]}"; do
  name="${entry%%:*}"
  file="${entry#*:}"
  echo "→ $name ($file)"
  curl -fL --retry 4 --retry-delay 5 -o "$WORK/$file" "$BUILDBOT/$file"
  mkdir -p "$WORK/$name"
  unzip -q -o "$WORK/$file" -d "$WORK/$name"
  dylib="$(find "$WORK/$name" -name '*.dylib' -type f | head -n 1)"
  if [ -z "$dylib" ]; then echo "Aucune dylib dans $file" >&2; exit 1; fi
  if ! lipo -info "$dylib" | grep -q arm64; then echo "$file n'est pas arm64" >&2; exit 1; fi
  sha="$(shasum -a 256 "$dylib" | cut -d' ' -f1)"
  printf '%-8s %s\n         SHA-256 %s\n' "$name" "$(basename "$dylib")" "$sha" >> "$VERSIONS"
  make_framework "$name" "$dylib"
  echo "   dépendances :"
  otool -L "$OUT/$name.framework/$name" | tail -n +2 | sed 's/^/     /'
done

echo "→ MoltenVK"
tarball=""
for pattern in "MoltenVK-ios.tar" "MoltenVK-all.tar"; do
  if gh release download --repo KhronosGroup/MoltenVK --pattern "$pattern" --dir "$WORK" --clobber 2>/dev/null; then
    tarball="$WORK/$pattern"; break
  fi
done
if [ -z "$tarball" ]; then echo "MoltenVK introuvable" >&2; exit 1; fi
mkdir -p "$WORK/moltenvk"
tar -xf "$tarball" -C "$WORK/moltenvk"
xcf="$(find "$WORK/moltenvk" -type d -path '*dynamic*' -name 'MoltenVK.xcframework' | head -n 1)"
inc="$(dirname "$(find "$WORK/moltenvk" -path '*include/vulkan/vulkan.h' | head -n 1)")"
if [ -z "$xcf" ] || [ -z "$inc" ]; then echo "Paquet MoltenVK inattendu" >&2; find "$WORK/moltenvk" -maxdepth 4 >&2; exit 1; fi
rm -rf "$OUT/MoltenVK.xcframework" "$OUT/MoltenVK-include"
cp -R "$xcf" "$OUT/MoltenVK.xcframework"
mkdir -p "$OUT/MoltenVK-include"
cp -R "$(dirname "$inc")"/* "$OUT/MoltenVK-include/"
mvk_tag="$(gh release view --repo KhronosGroup/MoltenVK --json tagName -q .tagName 2>/dev/null || echo inconnu)"
printf '%-8s %s\n' "MoltenVK" "$mvk_tag" >> "$VERSIONS"

# Un moteur qui dépend d'une bibliothèque absente échouerait au lancement :
# on le signale ici plutôt que sur l'iPhone.
missing=0
for entry in "${CORES[@]}"; do
  name="${entry%%:*}"
  while read -r dep _; do
    case "$dep" in
      /usr/lib/*|/System/*|@rpath/$name.framework/*) ;;
      @rpath/MoltenVK.framework/*) ;;
      *) echo "⚠ $name dépend de $dep, absent de l'application" >&2; missing=1 ;;
    esac
  done < <(otool -L "$OUT/$name.framework/$name" | tail -n +2)
done
if [ "$missing" = 1 ]; then exit 1; fi

rm -rf "$WORK"
echo
cat "$VERSIONS"
