# Mac build: the plan

Written 2026-12-09 on branch `MacBuild`. Every release so far has been a Windows download.
This is what it takes to build, check and publish the same plug-in for macOS.

## What is in the way

| Area | Windows today | What a Mac needs |
| --- | --- | --- |
| The standalone's device | `preferredSetup()` looks for the `Windows Audio` type and names a microphone, because the DirectSound default is a loopback | macOS offers `CoreAudio` and no WASAPI name, so the lookup finds nothing and the saved setup, or the system default, opens. It works, but the code does not say so |
| The close tooltip | "Close the window (Ctrl+W)" | The key is Cmd on a Mac: `keyPressed()` already tests `commandModifier`, which is Cmd there |
| The version check | Reads the PE FileVersion of `MorphFX.vst3/Contents/x86_64-win/MorphFX.vst3` | A Mac bundle states its version in `Contents/Info.plist`, as `CFBundleShortVersionString`, and `juce::File::getVersion()` reads it from the bundle directory |
| Packaging | `tools/make_release.py` writes `MorphFX-<v>-windows-x64.zip` with `MorphFX.vst3`, `MorphFX.clap` and `MorphFX.exe` | A Mac download ships `MorphFX.vst3`, `MorphFX.clap` and `MorphFX.app`, and a bundle holds symlinks and executable bits that Python's `zipfile` drops. `ditto` keeps them |
| The offer and the notes | Name `MorphFX.exe` and `C:\Program Files\Common Files\VST3` | Name `MorphFX.app` and `/Library/Audio/Plug-Ins/VST3`, and say whether the build is signed |
| The checks that pin audio | `MorphFXRenderCheck` pins one hash, and the CPU benchmark prints one machine's figures | Both are a fingerprint of a toolchain and a machine, so they stay Windows-only measurements |
| CI | `checks.yml` and `release.yml` run on `windows-2022` | A Mac job on `macos-latest`, building a universal binary |

## Slices

| # | Slice | Change | Proven by |
| --- | --- | --- | --- |
| M1 | The standalone on a Mac | Say what happens where there is no WASAPI: the saved setup or the system default opens. Say Cmd where the close is Cmd | the Mac job builds `MorphFX_Standalone`, and the tooltip reads Cmd+W |
| M2 | The version check | Read `CFBundleShortVersionString` from the bundle directory and name `Contents/MacOS/MorphFX` as the binary | `MorphFXVersionCheck` prints the same number on both systems, tag included |
| M3 | The package | `tools/make_release.py --platform macos` stages `MorphFX.vst3`, `MorphFX.clap`, `MorphFX.app`, the docs and the offer, and zips them with `ditto` | the zip lists `MorphFX.app/Contents/MacOS/MorphFX` with its executable bit |
| M4 | Continuous integration | `.github/workflows/mac.yml`: a Release build on `macos-latest`, the checks that do not pin audio, the package as an artefact, and on a tag the zip and `.pkg` attached to that tag's release | the workflow run |
| M5 | One download for both Macs | `CMAKE_OSX_ARCHITECTURES="arm64;x86_64"` and a deployment floor of 11.0 | `lipo -info` on the built binary lists two architectures |
| M6 | The package as an installer | `tools/make_pkg_macos.sh` builds one `.pkg` from four `pkgbuild` components that `productbuild` combines: the VST3 plug-in in `/Library/Audio/Plug-Ins/VST3`, the CLAP plug-in in `/Library/Audio/Plug-Ins/CLAP`, the app in `Applications`, the guide, the licence texts and the offer in `/Library/Application Support/MorphFX`; `installer/MacAppComponent.plist` stops the Installer from moving the app to a copy it finds elsewhere | the Mac job installs it with `installer -pkg` and finds those paths, then removes them |

M1 to M3 are what makes the build correct. M4 is what makes it repeatable. M5 is what makes
one file right for an Apple silicon Mac and an Intel one. M6 is slice 1.4's Mac half: the
zip stays for a hand copy, and the package is what a player runs.

## What the Mac job runs, and what it does not

It runs `MorphFXVersionCheck`, `MorphFXProgramCheck`, `MorphFXPresetCheck` and
`MorphFXRegisterCheck`: data and documents, compared the same way on both systems.

It does not run the render pin, the standalone audio check or the CPU benchmark. Each reads
either the machine's audio arithmetic or its timing, and a Mac pin would be a second golden
rather than a check of the Windows one. It does not run pluginval yet: another host on a Mac
is worth adding, but it is a separate slice with its own failure modes.

## Signing, and the first launch

When the repository has the six signing secrets, a tag build signs and notarises
`MorphFX.vst3`, `MorphFX.clap` and `MorphFX.app`, so the app opens without a Gatekeeper
warning. Without those secrets an unsigned release is refused unless the repository variable
`MACOS_ALLOW_UNSIGNED` is `true`; then Gatekeeper asks the user to choose Control-click > Open,
or allows it in System Settings > Privacy & Security. The release notes say which case
applies. `docs/Mac-Signing.md` is the plan and the secret list. Pull-request builds never
receive the secrets, and the build job has read-only permissions.

The `.pkg` file itself is built unsigned even in a signed release: it carries the signed,
notarised bundles, but opening the package asks for the same one-time approval. Signing the
package needs a Developer ID Installer certificate and `productsign`, which is a later slice.

The VST3 bundle is loaded by a host rather than opened by the Finder, so Gatekeeper does not
quarantine it the same way; a host that checks signatures may still refuse it.

## How to run it

On a Mac, by hand:

    cmake -S adapter -B build/mac -G Xcode -DCMAKE_OSX_ARCHITECTURES="arm64;x86_64"
    cmake --build build/mac --config Release --target MorphFX_VST3 MorphFX_CLAP MorphFX_Standalone
    python3 tools/make_release.py --tag v0.2.0 --platform macos \
        --artefacts build/mac/MorphFX_artefacts/Release --out build/dist
    tools/make_pkg_macos.sh 0.2.0 build/mac/MorphFX_artefacts/Release build/dist

In CI, a branch build that publishes nothing:

    gh workflow run mac.yml --ref MacBuild

## What the first run measured

Run 48214333177, on the newest macOS image with Xcode 26.6, from a pull request of this
branch:

- `MorphFXVersionCheck`: `RESULT golden=ok projects=ok bundle=ok tag=skipped`
- `MorphFXProgramCheck`: `RESULT progbox=ok`
- `MorphFXRegisterCheck`: `RESULT registers=ok audio=ok bank=ok`
- `MorphFXPresetCheck`: passed
- the package: `MorphFX-0.2.0-macbuild-macos.zip`, 14,469,096 bytes, sha256
  `6035bfafae34716bdb694e0cebe0c23816a7a9b5ac9922fa6577cc746ad49cf8`
- both executables in it are universal (two architectures), mode 0755, and the bundle's 14
  symlinks survived the zip

The package was a pull request build, so `Publish` was skipped: a branch build must not sit
under the v0.2.0 release. The publish step runs on a tag push.

A dispatch that names a tag builds that tag's commit, not the branch, so a release can only
hold what the tag points at. The job proves the checkout is the tag's commit before it builds,
and `tools/make_release.py` refuses again if `HEAD` is not the tag.

A tag push builds the Mac package and attaches its zip and `.pkg` to that tag's release in a
separate publish job with write permission; the build job is read-only. The Windows job
creates the release. The Mac publish job never creates the release itself: it waits for the
Windows job, uploads its files, and rewrites the notes from every asset on the release.

## What this plan does not do

- No Apple silicon-only build: both architectures ship in one binary.
- No signed package: the `.pkg` file is built unsigned even when its bundles are signed.
  It carries the same bundles and the same docs; opening the package still asks for the
  one-time approval, while the app inside a signed build opens without a warning.
- No Mac-specific look and feel work, and no Mac UI review. The editor is the same one.
- No change to the audio path or to any parameter, so a preset written on Windows opens on
  a Mac unchanged.

Updated 2026-12-17: row 38 adds the `MorphFX_CLAP` target to the Mac build, the Mac zip and
the Mac package (`/Library/Audio/Plug-Ins/CLAP`), with the CLAP bundle in the signing and
notarising path. `docs/Feature-Plan-0.15.md` carries that slice.
