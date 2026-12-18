#!/usr/bin/env bash
# Build the macOS installer: one package that puts the plug-in where a host searches, the
# standalone where a player looks, and the guide, the licence texts and the source offer in
# one folder. Run after the Release build and the package:
#
#     tools/make_pkg_macos.sh 0.2.1 build/adapter/MorphFX_artefacts/Release build/dist
#
# Four components, each with its own install location, combined by productbuild into the
# one .pkg a player runs. One pkgbuild over a root holding all four placed the plug-ins and
# the documents and left the application out, so each path is its own component and the
# installer has no bundle to infer a home for.
#
# The package file itself is not signed or notarised: it carries the signed, notarised
# bundles when the release is signed, but signing the package needs productsign and a
# Developer ID Installer certificate. Opening it asks for the same one-time approval.
set -euo pipefail

version=$1
artefacts=$2
out=$3

bundle="$artefacts/VST3/MorphFX.vst3"
clap="$artefacts/CLAP/MorphFX.clap"
app="$artefacts/Standalone/MorphFX.app"
for path in "$bundle" "$clap" "$app" "$out/Source-Offer.txt"; do
  if [ ! -e "$path" ]; then
    echo "$path is missing: build Release and package before the installer" >&2
    exit 1
  fi
done

stage=$(mktemp -d)
trap 'rm -rf "$stage"' EXIT

# ditto keeps a bundle's symlinks and executable bits, which a copy of files would drop.
mkdir -p "$stage/vst" "$stage/clap" "$stage/app" "$stage/docs"
ditto "$bundle" "$stage/vst/MorphFX.vst3"
ditto "$clap" "$stage/clap/MorphFX.clap"
ditto "$app" "$stage/app/MorphFX.app"
for name in User-Guide.md LICENSE-AGPL-3.0.txt Distribution-Credits.txt; do
  cp "docs/$name" "$stage/docs/"
done
if [ -d docs/tutorials ]; then
  python3 tools/check_tutorials.py --dir "$out/tutorials"
  mkdir -p "$stage/docs/Tutorials"
  cp "$out"/tutorials/*.pdf "$stage/docs/Tutorials/"
fi
cp "$out/Source-Offer.txt" "$stage/docs/"

pkgbuild --root "$stage/vst" --ownership recommended \
  --identifier com.bigtonyk.morphfx.vst3 --version "$version" \
  --install-location "/Library/Audio/Plug-Ins/VST3" "$stage/vst.pkg"
pkgbuild --root "$stage/clap" --ownership recommended \
  --identifier com.bigtonyk.morphfx.clap --version "$version" \
  --install-location "/Library/Audio/Plug-Ins/CLAP" "$stage/clap.pkg"
pkgbuild --root "$stage/app" --ownership recommended \
  --component-plist installer/MacAppComponent.plist \
  --identifier com.bigtonyk.morphfx.app --version "$version" \
  --install-location "/Applications" "$stage/app.pkg"
pkgbuild --root "$stage/docs" --ownership recommended \
  --identifier com.bigtonyk.morphfx.docs --version "$version" \
  --install-location "/Library/Application Support/MorphFX" "$stage/docs.pkg"

pkg="$out/MorphFX-$version-macos.pkg"
productbuild --package "$stage/vst.pkg" --package "$stage/clap.pkg" \
  --package "$stage/app.pkg" --package "$stage/docs.pkg" "$pkg"

echo "version  $version"
echo "$(basename "$pkg")   $(wc -c < "$pkg" | tr -d ' ')"
