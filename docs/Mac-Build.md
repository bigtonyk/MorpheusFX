# Mac build: the plan

Written 2026-12-09 on branch `MacBuild`. Every release so far has been a Windows download.
This is what it takes to build, check and publish the same plug-in for macOS.

## What is in the way

| Area | Windows today | What a Mac needs |
| --- | --- | --- |
| The standalone's device | `preferredSetup()` looks for the `Windows Audio` type and names a microphone, because the DirectSound default is a loopback | macOS offers `CoreAudio` and no WASAPI name, so the lookup finds nothing and the saved setup, or the system default, opens. It works, but the code does not say so |
| The close tooltip | "Close the window (Ctrl+W)" | The key is Cmd on a Mac: `keyPressed()` already tests `commandModifier`, which is Cmd there |
| The version check | Reads the PE FileVersion of `MorphFX.vst3/Contents/x86_64-win/MorphFX.vst3` | A Mac bundle states its version in `Contents/Info.plist`, as `CFBundleShortVersionString`, and `juce::File::getVersion()` reads it from the bundle directory |
| Packaging | `tools/make_release.py` writes `MorphFX-<v>-windows-x64.zip` with `MorphFX.vst3` and `MorphFX.exe` | A Mac download ships `MorphFX.vst3` and `MorphFX.app`, and a bundle holds symlinks and executable bits that Python's `zipfile` drops. `ditto` keeps them |
| The offer and the notes | Name `MorphFX.exe` and `C:\Program Files\Common Files\VST3` | Name `MorphFX.app` and `/Library/Audio/Plug-Ins/VST3`, and say the build is unsigned |
| The checks that pin audio | `MorphFXRenderCheck` pins one hash, and the CPU benchmark prints one machine's figures | Both are a fingerprint of a toolchain and a machine, so they stay Windows-only measurements |
| CI | `checks.yml` and `release.yml` run on `windows-2022` | A Mac job on `macos-latest`, building a universal binary |

## Slices

| # | Slice | Change | Proven by |
| --- | --- | --- | --- |
| M1 | The standalone on a Mac | Say what happens where there is no WASAPI: the saved setup or the system default opens. Say Cmd where the close is Cmd | the Mac job builds `MorphFX_Standalone`, and the tooltip reads Cmd+W |
| M2 | The version check | Read `CFBundleShortVersionString` from the bundle directory and name `Contents/MacOS/MorphFX` as the binary | `MorphFXVersionCheck` prints the same number on both systems, tag included |
| M3 | The package | `tools/make_release.py --platform macos` stages `MorphFX.vst3`, `MorphFX.app`, the docs and the offer, and zips them with `ditto` | the zip lists `MorphFX.app/Contents/MacOS/MorphFX` with its executable bit |
| M4 | Continuous integration | `.github/workflows/mac.yml`: a Release build on `macos-14`, the checks that do not pin audio, the package as an artefact, and on a tag the zip attached to that tag's release | the workflow run |
| M5 | One download for both Macs | `CMAKE_OSX_ARCHITECTURES="arm64;x86_64"` and a deployment floor of 11.0 | `lipo -info` on the built binary lists two architectures |

M1 to M3 are what makes the build correct. M4 is what makes it repeatable. M5 is what makes
one file right for an Apple silicon Mac and an Intel one.

## What the Mac job runs, and what it does not

It runs `MorphFXVersionCheck`, `MorphFXProgramCheck`, `MorphFXPresetCheck` and
`MorphFXRegisterCheck`: data and documents, compared the same way on both systems.

It does not run the render pin, the standalone audio check or the CPU benchmark. Each reads
either the machine's audio arithmetic or its timing, and a Mac pin would be a second golden
rather than a check of the Windows one. It does not run pluginval yet: another host on a Mac
is worth adding, but it is a separate slice with its own failure modes.

## Signing, and the first launch

The download is not code-signed and not notarised. Gatekeeper therefore refuses the first
launch of `MorphFX.app` until the user chooses Control-click > Open, or allows it in System
Settings > Privacy & Security. The release notes say that. Signing needs an Apple Developer
account, a certificate and a notary credential in the repository's secrets, which is a slice
of its own.

The VST3 bundle is loaded by a host rather than opened by the Finder, so Gatekeeper does not
quarantine it the same way; a host that checks signatures may still refuse it.

## How to run it

On a Mac, by hand:

    cmake -S adapter -B build/mac -G Xcode -DCMAKE_OSX_ARCHITECTURES="arm64;x86_64"
    cmake --build build/mac --config Release --target MorphFX_VST3 MorphFX_Standalone
    python3 tools/make_release.py --tag v0.2.0 --platform macos \
        --artefacts build/mac/MorphFX_artefacts/Release --out build/dist

In CI, a branch build that publishes nothing:

    gh workflow run mac.yml --ref MacBuild

A tag push builds the Mac package and attaches it to that tag's release. The Windows job
creates the release and writes the notes, so the Mac job only adds its zip; it never creates
the release itself, and the two cannot overwrite each other's notes.

## What this plan does not do

- No Apple silicon-only build: both architectures ship in one binary.
- No Mac installer or `.pkg`: the zip holds the two bundles and the docs.
- No Mac-specific look and feel work, and no Mac UI review. The editor is the same one.
- No change to the audio path or to any parameter, so a preset written on Windows opens on
  a Mac unchanged.
