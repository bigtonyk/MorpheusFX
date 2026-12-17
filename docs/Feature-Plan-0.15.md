# Feature plan 0.15: CLAP plugin build (item 38)

Written 2026-12-17, after `docs/Feature-Plan-0.14.md` closed. `docs/Feature-Brainstorm.md`
row 38 is the one item this plan takes, lifting its deferral. The CLAP build gives newer hosts
a third format beside VST3 and the standalone, and `HostCheck` proves it loads, restores the
same state and renders the same output.

## Where the plugin is

The processor holds 116 parameters from 80 core parameter ids, 32 register slots, 18 factory
programs, a 23-version preset document and a `.mfxb` bank file. JUCE's VST3 wrapper adds
Bypass and Program, so a VST3 host sees 118 host parameters; the CLAP wrapper exposes the
processor's own 116. The working area has five surfaces, and the project runs as VST3, CLAP
and standalone. The render pin is `cf6591b260cd19ed`.

## The idea

JUCE 8.0.9 has no built-in CLAP target. The build fetches the community
`clap-juce-extensions` extension at the pinned commit
`cacbc07d54a86f35c2c4430ab37cdb57b6b746da`, with its `clap` and `clap-helpers` submodules
(CLAP headers version 1.2.10). `clap_juce_extensions_plugin` adds the `MorphFX_CLAP` target
with:

- CLAP ID `com.bigtonyk.morphfx`, matching the Mac bundle domain.
- CLAP features `audio-effect` and `stereo`.
- The same `MorphFX` processor and editor source as VST3 and the standalone, so no DSP,
  parameter, preset or state code changes.

The Windows bundle is a single `CLAP/MorphFX.clap` file under the build's `CLAP` artefacts
folder; the Mac build is a `MorphFX.clap` bundle. It ships in the Windows zip and installer
(`C:\Program Files\Common Files\CLAP`) and in the Mac zip and package
(`/Library/Audio/Plug-Ins/CLAP`), with the same signing and notarising path as the VST3
bundle.

## The CLAP host check

`adapter/Tests/ClapHost.h` is a small CLAP host that loads the built `.clap` through
`juce::DynamicLibrary`, resolves `clap_entry`, checks the CLAP version and factory, and asks
for the descriptor. It creates the plugin with a minimal `clap_host_t` (no optional host
extensions), finds the stereo main input and output and the wrapper's second stereo sidechain
input (fed zeros), then activates and starts processing at 48 kHz with 512-frame blocks.

`HostCheck` takes an optional second argument, the path to `MorphFX.clap`. Given it, it:

1. Creates a fresh VST3 reference, enables its main buses, prepares it at 48 kHz with a
   512-frame block, applies the wet patch, sets the delays and Position, and saves the VST3
   plugin state.
2. Loads that state into the CLAP instance and saves the CLAP state back. The VST3 state is
   the same XML plus 60 trailing wrapper-private bytes (`JUCEPrivateData`/Bypass), so the check
   parses both states with `getXmlFromBinary` and compares the XML trees with
   `isEquivalentTo(..., true)`. It does not require raw byte equality.
3. Renders 32 blocks of an impulse with 1 kHz and 1.5 kHz sine content through both VST3 and
   CLAP and compares the output sample by sample.

Without the second argument, `HostCheck` prints `clap: skipped (no path)` and keeps the VST3
checks only. With the path missing or the CLAP check failing, `HostCheck` prints
`clap=FAILED` in the result line and returns exit status 1.

## Slices

| Slice | Change | Proven by | Size |
| --- | --- | --- | --- |
| 19.1 | Add the pinned `clap-juce-extensions` fetch and `MorphFX_CLAP` target, the small `ClapHost` check, Windows and Mac packaging, CI targets and docs | `HostCheck`: CLAP descriptor `com.bigtonyk.morphfx`, 116 parameters, XML state equal to VST3 and render match (`maxdiff=0.000000000`); `HostCheck` passes `clap=ok` with the CLAP path and `clap=skipped` without it | M |

### 19.1 checks

Measured by this slice:

- `HostCheck` with the Debug VST3 and CLAP builds prints:
  `clap: id="com.bigtonyk.morphfx" name="MorphFX" identity=1 params=116 state=equal (3775/3715 bytes) render=match maxdiff=0.000000000 energy 35.642990/35.642990`
  and `RESULT ... clap=ok` with exit 0.
- The VST3-only invocation still passes all existing checks and prints `clap: skipped (no path)`;
  its `RESULT` finishes `clap=skipped`.
- `MorphFX_CLAP` builds as `build/adapter/MorphFX_artefacts/Debug/CLAP/MorphFX.clap` from the
  pinned FetchContent source.
- No host parameter id, preset version, bank format, DSP code, engine size or render pin
  changes. ProgramCheck was not rerun because no processor or editor source changed.

## Progress

### 19.1

Done. Added `FetchContent_Declare` for `clap-juce-extensions` at commit
`cacbc07d54a86f35c2c4430ab37cdb57b6b746da`, called `clap_juce_extensions_plugin` for
`MorphFX`, linked `clap` into `MorphFXHostCheck`, and added `adapter/Tests/ClapHost.h`.
`HostCheck` now takes an optional CLAP path and checks identity, features, parameter count,
XML state equality and a 32-block render against VST3; without the path it skips that section.

The Windows CI and release jobs build `MorphFX_CLAP` and pass the built path to `HostCheck`;
the release installer test also checks the installed `.clap` file. The Mac workflow builds
`MorphFX_CLAP` when the checked-out tag declares it, checks it lands in
`/Library/Audio/Plug-Ins/CLAP` after installing the package, and leaves older-tag rebuilds
without CLAP. `tools/make_release.py`, `tools/make_installer.py`, `installer/MorphFX.iss`,
`tools/make_pkg_macos.sh`, `tools/sign_macos.sh` and `tools/notarise_macos.sh` carry the package
and signing paths. The Windows Debug `HostCheck` run prints the measured line above and exits
0 with `clap=ok`; no plugin source, parameter, preset, engine or render pin changed.

The Mac build, package, signing and package install proof, and the Windows installer build,
were not run on this machine; they are wired into the workflows and checked by syntax and
source review here, and the next CI run is their proof.

## Doc updates

- `docs/Feature-Brainstorm.md`: row 38 becomes `done 19.1`; update the 2026-12-17 note and
  closing paragraph, leaving no open feature row.
- `docs/Feature-Plan.md`: the current tree names the CLAP plug-in beside VST3 and standalone,
  and the host check names both VST3 and CLAP.
- `docs/User-Guide.md`: installation and host sections name the CLAP plug-in and its folders.
- `README.md`, `tools/README.md`: describe the CLAP target, fetch dependency and download
  contents.
- `docs/Distribution-Credits.txt`: add the MIT notices for clap-juce-extensions, CLAP and
  clap-helpers.
- `docs/Feature-Plan-0.14.md`: note that row 38 is done as 19.1 from this plan.
- `docs/Mac-Build.md`, `docs/Mac-Signing.md`: name the added CLAP target, package folder,
  sign step and staple step.

## Risks and refusals

- **The extension is pinned and community-maintained.** JUCE 8.0.9 has no built-in CLAP
  wrapper, so the build fetches `clap-juce-extensions` at a fixed commit and submodules; a
  future JUCE or CLAP update needs a deliberate commit change.
- **The CLAP parameter count is 116.** Bypass and Program are JUCE VST3 wrapper parameters,
  not processor parameters. CLAP exposes the processor's own list and does not promise the
  VST3 wrapper's extra two. CLAP also has no host program list, so its hosts use the window's
  program box or preset browser rather than a host preset menu.
- **State is compared as XML, not raw bytes.** The VST3 wrapper appends private bytes to the
  same XML document. The check proves identical XML and identical render, not identical file
  bytes.
- **The host check is a minimal host.** `ClapHost` implements the core CLAP plugin calls and
  stereo audio, not the optional host extensions; third-party CLAP host coverage is still a
  separate check.
- **Mac CI is not locally runnable.** The Mac target and installer paths are included and
  syntax-checked, but only the next Mac workflow run can measure them.

## Not in this plan

No host parameter, preset schema version, bank format, DSP work or render pin change. No
change to the VST3 or standalone behaviour, and no new dependency beyond the pinned CLAP
extension.
