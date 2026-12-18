#!/usr/bin/env bash
# Sign the three bundles a Mac download carries with a Developer ID certificate, and prove the
# signature. Run on a Mac. The certificate arrives in the environment and is never in the tree:
#
#   MACOS_CERTIFICATE           the .p12, base64 encoded
#   MACOS_CERTIFICATE_PASSWORD  the password the .p12 was exported with
#   MACOS_SIGN_IDENTITY         "Developer ID Application: Name (TEAMID)"
#
# The hardened runtime is on, because the notary service refuses a bundle without it.
set -euo pipefail

artefacts=${1:?usage: sign_macos.sh <artefacts directory>}
identity=${MACOS_SIGN_IDENTITY:?MACOS_SIGN_IDENTITY is not set}
certificate=${MACOS_CERTIFICATE:?MACOS_CERTIFICATE is not set}
certificate_password=${MACOS_CERTIFICATE_PASSWORD:?MACOS_CERTIFICATE_PASSWORD is not set}

if [ -n "${RUNNER_TEMP:-}" ]; then
    work=$RUNNER_TEMP
    made_work=0
else
    work=$(mktemp -d)
    made_work=1
fi
keychain=$work/morphfx-signing.keychain-db
keychain_password=$(openssl rand -hex 16)
original_keychains=$(security list-keychains -d user | tr -d '"')

# Always remove the imported certificate and the temporary keychain, and put the keychain
# search list back, however this script ends.
cleanup() {
    rm -f "$work/certificate.p12"
    security delete-keychain "$keychain" > /dev/null 2>&1 || true
    if [ -n "$original_keychains" ]; then
        # shellcheck disable=SC2086
        security list-keychains -d user -s $original_keychains > /dev/null 2>&1 || true
    fi
    if [ "$made_work" -eq 1 ]; then
        rm -rf "$work"
    fi
}
trap cleanup EXIT

# A keychain of its own, unlocked for six hours: the runner is thrown away afterwards, and the
# certificate never reaches the login keychain a later step could read.
printf '%s' "$certificate" | openssl base64 -d -A -out "$work/certificate.p12"
security create-keychain -p "$keychain_password" "$keychain"
security set-keychain-settings -lut 21600 "$keychain"
security unlock-keychain -p "$keychain_password" "$keychain"
security import "$work/certificate.p12" -k "$keychain" -P "$certificate_password" \
    -T /usr/bin/codesign
security set-key-partition-list -S apple-tool:,apple: -k "$keychain_password" \
    "$keychain" > /dev/null
security list-keychains -d user -s "$keychain" \
    $(security list-keychains -d user | tr -d '"')

for bundle in "$artefacts/VST3/MorphFX.vst3" "$artefacts/CLAP/MorphFX.clap" \
    "$artefacts/Standalone/MorphFX.app"; do
    # --deep signs the bundle's own nested code as well. A JUCE bundle carries one binary, and
    # the app's is the one the notary service reads.
    codesign --force --deep --options runtime --timestamp --sign "$identity" "$bundle"
    codesign --verify --strict --verbose=2 "$bundle"
    echo "signed and verified: $bundle"
done
