#!/usr/bin/env bash
# Submit the download to Apple's notary service, wait for the verdict, staple the ticket to
# all three bundles and prove the ticket is there. Run on a Mac, after sign_macos.sh and after the
# zip is made: the service reads the zip, the ticket goes on the bundles, and the zip is made
# again afterwards.
#
#   APPLE_ID        the Apple ID that owns the Developer ID certificate
#   APPLE_PASSWORD  an app-specific password for that Apple ID
#   APPLE_TEAM_ID   the team the certificate belongs to
set -euo pipefail

zip=${1:?usage: notarise_macos.sh <zip> <artefacts directory>}
artefacts=${2:?usage: notarise_macos.sh <zip> <artefacts directory>}
apple_id=${APPLE_ID:?APPLE_ID is not set}
password=${APPLE_PASSWORD:?APPLE_PASSWORD is not set}
team=${APPLE_TEAM_ID:?APPLE_TEAM_ID is not set}

# --wait turns a refusal into a failed step here, with the service's own reason in the log,
# rather than a download that fails on a player's machine.
xcrun notarytool submit "$zip" --apple-id "$apple_id" --password "$password" \
    --team-id "$team" --wait

for bundle in "$artefacts/VST3/MorphFX.vst3" "$artefacts/CLAP/MorphFX.clap" \
    "$artefacts/Standalone/MorphFX.app"; do
    xcrun stapler staple "$bundle"
    xcrun stapler validate "$bundle"
done

# The gate a player's Mac applies: accepted here means no warning on the first launch.
spctl --assess --type execute --verbose=4 "$artefacts/Standalone/MorphFX.app"
