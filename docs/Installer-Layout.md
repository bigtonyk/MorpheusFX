# Installer layout and dependencies

Written 2026-12-19 as slice 7.3 of `docs/Feature-Plan.md`. This records what each download
places, what its binaries need from the system, and what happens when a dependency is missing.
It closes the installer layout and dependency questions `docs/Phase-5-Preflight.md` left as
design work; the ASIO test matrix stays with the deferred HaloLoop review.

## Supported systems

- Windows 10 (x64) or newer.
- macOS 11 or newer, as a universal binary (Apple silicon and Intel).

## Windows setup

`MorphFX-<version>-windows-x64-setup.exe` installs for all users, so every host on the machine
finds the plug-ins. It needs administrator rights and keeps one AppId across versions, so a
newer setup upgrades an older install. `tools/make_installer.py` and `installer/MorphFX.iss`
build it.

| Component | Source | Installed path |
| --- | --- | --- |
| VST3 plug-in | `VST3/MorphFX.vst3/*` | `C:\Program Files\Common Files\VST3\MorphFX.vst3` |
| CLAP plug-in | `CLAP/MorphFX.clap` | `C:\Program Files\Common Files\CLAP\MorphFX.clap` |
| Standalone | `Standalone/MorphFX.exe` | `C:\Program Files\MorphFX\MorphFX.exe` |
| Guide, licence, credits | `docs/User-Guide.md`, `LICENSE-AGPL-3.0.txt`, `Distribution-Credits.txt` | `C:\Program Files\MorphFX\` |
| Tutorial PDFs | `build/dist/tutorials/*.pdf` | `C:\Program Files\MorphFX\Tutorials\` |
| Source offer | `build/dist/Source-Offer.txt` | `C:\Program Files\MorphFX\Source-Offer.txt` |

It also writes a Start menu entry and an uninstaller, and offers an optional desktop icon.
The installer does not run another package and needs no runtime installer.

## Windows zip

`MorphFX-<version>-windows-x64.zip`, built by `tools/make_release.py`, is the hand-copy route
for a machine where the setup cannot run. Its top folder
`MorphFX-<version>-windows-x64/` holds `MorphFX.vst3`, `MorphFX.clap`, `MorphFX.exe`,
`User-Guide.md`, `Tutorials/`, `LICENSE-AGPL-3.0.txt`, `Distribution-Credits.txt` and
`Source-Offer.txt`. The plug-ins are copied into `C:\Program Files\Common Files\VST3` and
`C:\Program Files\Common Files\CLAP` (or a user folder the host scans).

## macOS package and zip

`MorphFX-<version>-macos.pkg`, built by `tools/make_pkg_macos.sh`, combines four components:

| Component | Installed path |
| --- | --- |
| VST3 plug-in | `/Library/Audio/Plug-Ins/VST3/MorphFX.vst3` |
| CLAP plug-in | `/Library/Audio/Plug-Ins/CLAP/MorphFX.clap` |
| Standalone application | `/Applications/MorphFX.app` |
| Guide, credits, tutorials and offer | `/Library/Application Support/MorphFX/` |

`MorphFX-<version>-macos.zip`, built by `tools/make_release.py --platform macos`, holds the
same bundles and documents in a top folder `MorphFX-<version>-macos/` for a hand copy. In a
signed release the plug-ins and app inside the zip and package are signed and notarised; the
package file itself is built unsigned.

## Dependencies

### Windows

Before this slice, the Release binaries imported the MSVC runtime DLLs `MSVCP140.dll`,
`VCRUNTIME140.dll` and `VCRUNTIME140_1.dll`, plus the `api-ms-win-crt-*` UCRT API sets. Those
DLLs are not part of Windows, so a fresh machine needed the VC++ Redistributable before the
plug-ins or the standalone could start.

`adapter/CMakeLists.txt` now sets `CMAKE_MSVC_RUNTIME_LIBRARY` to the static runtime
(`MultiThreaded`, and its Debug variant in Debug), so every target - VST3, CLAP, standalone
and the console checks - links the runtime into its own binary. `dumpbin /dependents` on the
Release binaries then reads only Windows system DLLs: `KERNEL32.dll`, `USER32.dll`,
`GDI32.dll`, `SHELL32.dll`, `ole32.dll`, `OLEAUT32.dll`, `COMDLG32.dll`, `SHLWAPI.dll`,
`WINMM.dll`, `IMM32.dll`, `COMCTL32.dll`, `dwmapi.dll`, `d2d1.dll`, `dxgi.dll`, `d3d11.dll`
and `dcomp.dll`. The Graphics and DirectComposition DLLs are JUCE's rendering path; the rest
are the Win32 window, event and audio-device path. All are components of Windows 10 (x64).

`tools/check_windows_deps.py` reads each PE import table with the Python standard library and
fails if a binary imports `MSVCP140*`, `VCRUNTIME140*`, `CONCRT140*`, `ucrtbase` or an
`api-ms-win-crt-*` API set. `checks.yml` runs it on the Debug VST3 and CLAP binaries, and
`release.yml` runs it on the Release VST3, CLAP and standalone before packaging.

**Missing-DLL behaviour.** The setup installs no runtime package and the downloads carry no
extra DLLs. On Windows 10 (x64) the system DLLs above are present, so the standalone starts and
a host loads either plug-in with no other install step. On an older Windows or a damaged
system install, Windows shows its missing-DLL message when the standalone starts, and the host
refuses the plug-in and names the missing module; the fix is the supported Windows version,
not a separate runtime package. A 32-bit host cannot load the x64 plug-ins.

### macOS

The universal bundles link macOS system frameworks (including CoreAudio, CoreFoundation,
AppKit, Metal and Accelerate) and the system C++ runtime. The tree adds no third-party dynamic
library, and no dependency installer runs. `docs/Mac-Build.md` records the build and package;
the Mac workflow builds the bundles and installs the package in CI. To read the linkage on a
Mac, run `otool -L` on `MorphFX.vst3/Contents/MacOS/MorphFX`, `MorphFX.clap/Contents/MacOS/MorphFX`
and `MorphFX.app/Contents/MacOS/MorphFX`: it should list only `/System/Library/...` and
`/usr/lib/...` entries.

## ASIO and device paths

JUCE's ASIO support is not enabled: `adapter/CMakeLists.txt` does not set `JUCE_ASIO`, and the
ASIO SDK is neither fetched nor shipped. The standalone uses JUCE's own device types - Windows
Audio (WASAPI) and DirectSound on Windows, CoreAudio on macOS - and the plug-ins use the audio
device of the host that loads them, which may be ASIO. There is therefore no ASIO test matrix
for the downloads; the ASIO path in `docs/Phase-5-Preflight.md` belongs to the HaloLoop
application and stays with that deferred review.
