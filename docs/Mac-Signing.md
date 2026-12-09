# Mac signing and notarisation: the plan

Written 2026-12-09, after `v0.2.1`. This is slice 1.3 of `docs/Feature-Plan-0.3.md`, Mac half.
The download it changes is the one `docs/Mac-Build.md` describes.

## What is wrong today

`MorphFX-<version>-macos.zip` carries an unsigned `MorphFX.vst3` and `MorphFX.app`. A Mac that
downloads it quarantines it, and the first launch is refused until the player finds
Control-click > Open, or System Settings > Privacy & Security > Open Anyway. The release notes
say so, which is honest and is not a product: a player who does not know that rule reads the
refusal as a broken download.

Signing alone is not enough. A Developer ID signature makes the bundle attributable; the notary
service makes it trusted. macOS checks the notary ticket on the first launch, so the ticket has
to be stapled into the bundle before it is zipped.

## What is needed, and only the owner can supply it

| Secret | What it is | Where it comes from |
| --- | --- | --- |
| `MACOS_CERTIFICATE` | the Developer ID Application certificate and its private key, as a `.p12`, base64 encoded | Keychain Access > your certificate > Export, then `base64 -i cert.p12` |
| `MACOS_CERTIFICATE_PASSWORD` | the password the `.p12` was exported with | chosen at export |
| `MACOS_SIGN_IDENTITY` | the certificate's name, as `codesign` reads it | `security find-identity -v -p codesigning`, e.g. `Developer ID Application: Name (TEAMID)` |
| `APPLE_ID` | the Apple ID that owns the certificate | the developer account |
| `APPLE_PASSWORD` | an app-specific password for that Apple ID | appleid.apple.com > Sign-In and Security > App-Specific Passwords |
| `APPLE_TEAM_ID` | the team the certificate belongs to | the developer account's membership page |

The certificate needs a paid Apple Developer Program membership. Nothing in this repository can
make one, so the slice is written and unproven until the six secrets exist.

## The flow the job runs

1. **Sign** - `tools/sign_macos.sh` imports the certificate into a throwaway keychain, signs
   `MorphFX.vst3` and `MorphFX.app` with the hardened runtime and a secure timestamp, and runs
   `codesign --verify --strict` on each.
2. **Package** - `tools/make_release.py --platform macos` stages the bundles and zips them with
   `ditto`.
3. **Notarise** - `tools/notarise_macos.sh` submits that zip with `notarytool --wait`, so a
   refusal fails the job with Apple's own reason in the log.
4. **Staple** - the same script staples the ticket to both bundles and validates it.
5. **Package again** - the zip is made a second time, because the one the service read has no
   ticket in it. This is the zip that is published.

## What the job proves

- `codesign --verify --strict` on both bundles: the signature covers what is in them.
- `notarytool submit --wait`: Apple accepted the build, and the log carries the submission id.
- `stapler validate` on both bundles: the ticket is in the bundle, not only in the zip.
- `spctl --assess --type execute` on the app: the gate a player's Mac applies says accepted.

## What it does not do

- **Windows.** The Windows zip is still unsigned. Slice 1.3 covers both platforms; the Windows
  half needs an Authenticode certificate and `signtool`, and is a separate change.
- **An installer.** The download is still a zip a player unpacks. Slice 1.4 is the installer.
- **A notary log in the release.** The submission id is in the job log, not in the notes.
- **`--deep`.** The signing script uses it, which Apple discourages. A JUCE bundle carries one
  binary, so the shortcut is safe here; a bundle with frameworks would need each one signed
  first.

## How to try it

- **Without the secrets:** open a pull request, or dispatch the workflow. The build, the four
  checks and the package run; the sign and notarise steps are skipped, and the zip stays an
  artefact. This is how the workflow is exercised today.
- **With the secrets:** dispatch the workflow on `master`. The sign, notarise and staple steps
  run, and the artefact is the signed zip. Check the log for `signed and verified:`,
  `stapler validate` and `accepted`.
- **A tag:** a tag push without the certificate now fails at "Refuse a release without a
  signature", before the build. A release cannot ship unsigned by accident.

## What is unverified

Everything that needs the certificate: the import, the signature, the notary verdict, the
staple and the `spctl` reading. No run of this workflow has had the secrets, so the first
signed run is the first evidence. The unsigned path is measured: the job builds, checks and
packages, and the two signing steps report as skipped.
