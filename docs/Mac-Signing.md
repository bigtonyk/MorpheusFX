# Mac signing and notarisation: the plan

Written 2026-12-09, after `v0.2.1`. This is slice 1.3 of `docs/Feature-Plan-0.3.md`, Mac half.
The download it changes is the one `docs/Mac-Build.md` describes.

## What is wrong today

`MorphFX-<version>-macos.zip` carries an unsigned `MorphFX.vst3`, `MorphFX.clap` and
`MorphFX.app`. A Mac that downloads it quarantines it, and the first launch is refused until the
player finds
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
   `MorphFX.vst3`, `MorphFX.clap` and `MorphFX.app` with the hardened runtime and a secure
   timestamp, and runs `codesign --verify --strict` on each.
2. **Package** - `tools/make_release.py --platform macos` stages the bundles and zips them with
   `ditto`.
3. **Notarise** - `tools/notarise_macos.sh` submits that zip with `notarytool --wait`, so a
   refusal fails the job with Apple's own reason in the log.
4. **Staple** - the same script staples the ticket to all three bundles and validates it.
5. **Package again** - the zip is made a second time, because the one the service read has no
   ticket in it. This is the zip that is published.

## What the job proves

- `codesign --verify --strict` on all three bundles: the signature covers what is in them.
- `notarytool submit --wait`: Apple accepted the build, and the log carries the submission id.
- `stapler validate` on all three bundles: the ticket is in the bundle, not only in the zip.
- `spctl --assess --type execute` on the app: the gate a player's Mac applies says accepted.

## What it does not do

- **Windows.** The Windows zip is still unsigned. Slice 1.3 covers both platforms; the Windows
  half needs an Authenticode certificate and `signtool`, and is a separate change.
- **The package's signature.** Slice 1.4's `.pkg` file is built unsigned even when its
  bundles are signed: signing a package needs `productsign`, a Developer ID Installer
  certificate, and the ticket stapled to the package too. Opening the package therefore asks
  for the same one-time approval.
- **A notary log in the release.** The submission id is in the job log, not in the notes.
- **`--deep`.** The signing script uses it, which Apple discourages. A JUCE bundle carries one
  binary, so the shortcut is safe here; a bundle with frameworks would need each one signed
  first.

## The six secrets, exactly

Set them in this repository: Settings > Secrets and variables > Actions > New repository
secret, or with `gh`, which reads the value from the terminal and keeps it out of your shell
history. No secret can be read back; `gh secret list` shows the names and the dates only. Run
these on the Mac that holds the certificate, from the repository's folder:

```bash
# 1. The certificate and its private key, as a .p12 exported from Keychain Access.
openssl base64 -A -in DeveloperID.p12 -out cert.b64
gh secret set MACOS_CERTIFICATE < cert.b64
rm cert.b64

# 2. The password you chose when you exported the .p12.
gh secret set MACOS_CERTIFICATE_PASSWORD

# 3. The identity, copied exactly from this list, team and brackets included.
security find-identity -v -p codesigning
gh secret set MACOS_SIGN_IDENTITY

# 4 to 6. The account, its app-specific password and the team.
gh secret set APPLE_ID
gh secret set APPLE_PASSWORD
gh secret set APPLE_TEAM_ID
```

- `openssl base64 -A` writes one line with no breaks, which is what `sign_macos.sh` decodes
  with `openssl base64 -d -A`. A file wrapped every 76 columns fails at the import.
- `APPLE_PASSWORD` is an app-specific password, made at appleid.apple.com, not the account's
  own password. It needs two-factor sign-in on the account.
- The certificate needs a paid Apple Developer Program membership.

## The run, in order

### First, prove the secrets without a release

Dispatch the workflow on `master` (Actions > mac > Run workflow, no inputs). The run signs,
packages, notarises and staples, and keeps the zip and package as the `macos-package`
artefact. The publish job stays skipped because the event is not a tag push or a tag dispatch,
so the releases page does not change. This is the cheapest proof of the six secrets.
Pull-request builds never receive the secrets, and the build job has read-only permissions;
only the publish job has write permission.

| Step | What a good run prints |
| --- | --- |
| Refuse a release without a signature | skipped: not a tag push or a tag dispatch |
| Sign the bundles | `signed and verified: .../MorphFX.vst3`, then the same for `MorphFX.clap` and `MorphFX.app` |
| Notarise and staple | `Processing complete`, `status: Accepted`, `The validate action worked!`, then `accepted` and `source=Notarized Developer ID` from `spctl` |
| Package again with the ticket | the zip is written a second time, with the ticket in the bundles |
| Publish | skipped |

### Then the tag

A release is one tag, and the version check reads that tag, so the tag has to name the version
in `adapter/CMakeLists.txt`:

1. Raise the version on `master`: `project(MorphFXAdapter VERSION 0.2.2 ...)`. A new download
   needs a new version, because v0.2.1 is published.
2. `git tag v0.2.2 && git push origin v0.2.2`. Two jobs start: `release` on Windows writes the
   release and its notes, `mac` builds and its `publish` job attaches the zip and package.
   A publishing dispatch of `release.yml` starts `mac.yml` explicitly with the new tag,
   because a tag pushed with `GITHUB_TOKEN` does not start a tag workflow.
3. In the `mac` run: `Prove the build is the tag's commit` prints `building <sha>, the commit
   of v0.2.2`; then the build, the four checks, the signature, the notary verdict and the
   staple.
4. `Publish` waits for the Windows job to make the release, then attaches
   `MorphFX-0.2.2-macos.zip` and `MorphFX-0.2.2-macos.pkg`. It then rewrites the notes from
   the files on the release, so every asset and its hash is named.

### An intentionally unsigned release

Set the repository variable `MACOS_ALLOW_UNSIGNED` to `true` before the tag push. The tag
build then skips the refusal, builds without signing, packages the zip and the package, and
attaches them to the release. The sign and notarise steps stay skipped, and the download asks
the player to approve it on first launch. Delete the variable, or set it to `false`, to
restore the refusal for accidental unsigned tags.

### What a failure means

| Where it fails | What it means |
| --- | --- |
| `Refuse a release without a signature` | `MACOS_CERTIFICATE` is empty and `MACOS_ALLOW_UNSIGNED` is not `true`: the secret is missing, or the tag is in a fork with no secrets |
| Sign: `unable to build chain` or `no identity found` | the `.p12`, its password or the identity string is wrong; the identity must carry the team in brackets |
| Notarise: `status: Invalid` | Apple refused it; the log lists the issues, usually a wrong team id or unsigned nested code |
| `Publish` fails after 40 minutes | the Windows job failed, so there is no release to attach to |

### Check the download on a Mac

1. Download `MorphFX-0.2.2-macos.zip` from the release and unzip it.
2. `spctl --assess --type execute --verbose=4 MorphFX.app` prints `accepted` and
   `source=Notarized Developer ID`.
3. `xcrun stapler validate MorphFX.app` and `xcrun stapler validate MorphFX.clap` print
   `The validate action worked!`.
4. `codesign -dv --verbose=4 MorphFX.app` prints `Authority=Developer ID Application: ...`.
5. Open the app from Finder. No warning is the proof a player needs.

Without the secrets, a pull request or a dispatch still builds, checks and packages: the sign
and notarise steps report as skipped and the zip stays an artefact. A tag push does the same
when `MACOS_ALLOW_UNSIGNED` is `true`, and then attaches the unsigned zip and package to the
release. That is how the workflow is exercised today.

## What is unverified

Everything that needs the certificate: the import, the signature, the notary verdict, the
staple and the `spctl` reading. No run of this workflow has had the secrets, so the first
signed run is the first evidence. The unsigned path is measured: the job builds, checks and
packages, and the two signing steps report as skipped.
