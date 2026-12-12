#!/usr/bin/env bash
# Build the macOS installer: one package that puts the plug-in where a host searches, the
# standalone where a player looks, and the guide, the licence texts and the source offer in
# one folder. Run after the Release build and the package:
#
#     tools/make_pkg_macos.sh 0.2.2 build/adapter/MorphFX_artefacts/Release build/dist
#
# pkgbuild, not productbuild: a component package installs with `installer -pkg` and opens
# from the Finder, and a distribution's welcome and licence screens are a document this
# release does not have yet. The package is not signed or notarised - that is slice 1.3, and
# it waits on the Apple certificate - so a downloaded copy asks for the same one-time
# approval the zip does.
set -euo pipefail

version=$1
artefacts=$2
out=$3

bundle="$artefacts/VST3/MorphFX.vst3"
app="$artefacts/Standalone/MorphFX.app"
for path in "$bundle" "$app" "$out/Source-Offer.txt"; do
  if [ ! -e "$path" ]; then
    echo "$path is missing: build Release and package before the installer" >&2
    exit 1
  fi
done

root=$(mktemp -d)
trap 'rm -rf "$root"' EXIT

plugdir="$root/Library/Audio/Plug-Ins/VST3"
appdir="$root/Applications"
docdir="$root/Library/Application Support/MorphFX"
mkdir -p "$plugdir" "$appdir" "$docdir"

# ditto keeps a bundle's symlinks and executable bits, which a copy of files would drop.
ditto "$bundle" "$plugdir/MorphFX.vst3"
ditto "$app" "$appdir/MorphFX.app"
for name in User-Guide.md LICENSE-AGPL-3.0.txt Distribution-Credits.txt; do
  cp "docs/$name" "$docdir/"
done
cp "$out/Source-Offer.txt" "$docdir/"

pkg="$out/MorphFX-$version-macos.pkg"
pkgbuild --root "$root" \
  --ownership recommended \
  --identifier com.bigtonyk.morphfx \
  --version "$version" \
  --install-location / \
  "$pkg"

echo "version  $version"
echo "$(basename "$pkg")   $(wc -c < "$pkg" | tr -d ' ')"
