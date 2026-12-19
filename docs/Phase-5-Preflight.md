# Phase 5 preflight: VST3, standalone and HaloLoop integration

The Phase 5 plan puts a preflight before its tasks: verify the Phase 4 gate, reinspect the
current HaloLoop source, confirm the callback and device path, confirm the target architecture
and deployment, and verify JUCE/VST3 licensing. This records what was checked on 2026-12-03 at
`2280924` and what this repository cannot answer. It changes no source.

## 1. The Phase 4 gate

`docs/Phase-4-Completion-Report.md` is the gate record. The checks pass at this tree:
`MorphFXProgramCheck` 95, `MorphFXPresetCheck` 112, `MorphFXRegisterCheck` 109, `DelayTest`
145, and `MorphFXHostCheck` exits 0 with `parameters: 66`, `state: 3095 bytes` and all 22
`RESULT` fields ok. Those are the gate's own figures at `2280924`; the tree has since grown to
69 parameters and a 3208-byte state (section 2). The report asks for approval; this
instruction is read as approval to begin the preflight, not as approval of an ABI shape or of
a HaloLoop change.

## 2. What the tree already provides

- **VST3 and Standalone.** `adapter/CMakeLists.txt` builds both from one `juce_add_plugin`
  target, and `Source/StandaloneApp.cpp` supplies the standalone's own window.
  `MorphFXHostCheck` loads the built VST3 the way a host does; the other checks link the
  processor sources directly. `MorphFXStandaloneCheck` drives the application's player path
  (`Phase-5-Standalone-Check.md`), but no check draws its window or opens a device.
- **Parameters and state.** 69 host parameters (66 at the gate) and preset schema version 11
  (`PresetSchema.h`), which adds the one-end document to the beat length version 10 carried. The
  host check reports those 69 parameters and a 3208-byte state.
- **Buses.** `isBusesLayoutSupported()` accepts mono or stereo and requires the input set to
  match the output set. No sidechain or multi-output layout is claimed.
- **MIDI.** The plugin declares `NEEDS_MIDI_INPUT FALSE`, and `acceptsMidi()` and
  `producesMidi()` both return false. MorphFX is an effect; whether HaloLoop needs a MIDI path
  is a Phase 5 question, not something this tree can decide.
- **No native boundary.** There is no `extern "C"` implementation and no `morphfx_*` symbol
  outside the planning document's illustrative API. There is no P/Invoke wrapper and no
  HaloLoop reader.

## 3. The mandatory HaloLoop review is blocked

The repository contains no HaloLoop source. `Phase-0-Assessment.md` records the callback,
buffer format, block size, channel layout and insertion model as not inspected, and that is
still true. The Phase 5 plan and `MorphFX-HaloLoop-Integration.md` require confirming, from
current source:

- the audio callback entry point and thread, buffer ownership, interleaved or planar layout,
  channel count, sample-rate negotiation and block-size behavior;
- the effect-chain API and ordering, bypass and wet/dry conventions, latency reporting, and
  the ASIO/device lifecycle;
- the MIDI/control event path, UI-to-audio parameter handoff, persistence and preset
  conventions, existing native interop, and error/shutdown behavior;
- the target process architecture and deployment layout.

None of these can be answered from this tree. The illustrative C API in the integration
specification is explicitly not final until that review. **The missing input is the HaloLoop
repository or the relevant files, plus permission to inspect them.**

## 4. Licensing, toolchain and packaging

- **JUCE.** `Phase-2-Preflight.md` holds the JUCE 8.0.9 dual licence and the AGPLv3 decision,
  and nothing in Phase 5 changes them.
- **The VST3 SDK's licence, read in the copy that ships.** The pinned tag `8.0.9` (`f72bad64`)
  carries the SDK at `modules/juce_audio_processors/format_types/VST3_SDK`, and it is not the
  MIT licence `Phase-2-Preflight.md` recorded. The SDK repository's README now calls the 3.8.x
  line MIT; that is a newer copy than the one JUCE 8.0.9 pins, which is still the dual 2024
  licence. `VST3_SDK/LICENSE.txt`, and the identical
  `pluginterfaces/LICENSE.txt`, offer two choices: Steinberg's proprietary VST3 licence, which
  forbids distributing the SDK in any part without a signed agreement, or GPLv3, which defers
  VST and logo use to Steinberg's usage guidelines. `base/LICENSE.txt` and
  `public.sdk/LICENSE.txt` are 3-clause BSD instead, and each licence covers only the files in
  its own subtree. JUCE compiles from both: `pluginterfaces/` supplies `funknown.cpp`,
  `coreiids.cpp` and the interface headers, `public.sdk/` the component, controller and
  parameter sources. The shipped `.vst3` therefore carries object code under both licences.
- **What the licence fixes for packaging.** The GPLv3 branch is the one an AGPLv3 adapter takes:
  GPLv3 section 13 permits combining a GPLv3 work with an AGPLv3 one and conveying the
  combination, the SDK's part remaining GPLv3, so no Steinberg agreement or royalty applies and
  no SDK source is redistributed - the bundle is compiled code. Two obligations fall on the
  installer: the BSD subtrees require their copyright notice, conditions and disclaimer in the
  documentation or materials shipped with the binaries, and the trademark rules the licence
  defers to are the next bullet; the BSD terms also forbid using Steinberg's name to endorse.
  The source offer the AGPLv3 release already makes covers the GPLv3 part, because the build
  recipe pins the tag.
- **The trademark rules, read where the licence points.** Steinberg's VST usage guidelines make
  the mark optional: a product that never writes "VST" and shows no logotype owes nothing. Once
  it is used, the VST Compatible logo is required in the same context - on all product
  packaging, on every page that promotes the product (a site-wide footer or imprint is
  explicitly not enough), in the documentation or manual, the marketing, the About box and the
  legal or imprint page - with a text-only attribution only where space rules the logo out. In
  a product name "VST" must be plain text with the logo in immediate proximity; it may not be
  stylised, merged into the product brand, abbreviated ("VSTi") or placed in a company name or
  company logo. A compatibility claim ("Compatible with 64-bit VST") is permitted only if it
  is true and the logo sits beside it. The first use in product material carries the registered
  mark, and "VST is a registered trademark of Steinberg Media Technologies GmbH." must appear
  in all product credits and documentation. The page calls the mark optional "under MIT
  license", which is the portal's claim about the current SDK rather than the dual copy this
  project pins; the rules attach to using the mark either way.
- **What that fixes for the installer and the product page.** The decision is product-wide, not
  per screen: one mention of the mark anywhere obliges the logo on every surface listed above,
  so "MorphFX" stays the product and company name with no VST in either, company logos and
  domain names stay clear of it, and what stays open is whether the product page and installer
  name VST3 at all. If they do, that page, the installer's credits or About box, the manual and
  the packaging each carry the logo and the attribution sentence; if they do not, none needs
  it, and a host still loads the plugin as a VST3 because it reads the bundle, not the page.
  The credits text now exists as `Distribution-Credits.txt`, beside the AGPLv3 and GPLv3
  texts it names, `LICENSE-AGPL-3.0.txt` and `LICENSE-GPL-3.0.txt`: it carries the SDK's
  BSD notice, the trademark sentence and the JUCE notice.
  The source offer names the repository, made public on 2026-12-04. On 2026-12-03 it was
  private: the remote answered 404 to anonymous web and API requests and 401 to an anonymous
  fetch, while an authenticated fetch succeeded, so its URL would have been a dead link in the
  credits and distribution had to offer the source another way - a source archive with the
  release, or the repository made public first. Made public, it needs neither: an anonymous
  fetch of the page, the API and a raw file each answer 200, and the credits already name
  `https://github.com/bigtonyk/MorpheusFX` as the complete corresponding source, with
  `Source-Offer.txt` beside them naming the tag the build was made from.
  The remote's default branch is now `master`; it was `main`, one orphan commit, "Initial
  commit" of 2026-11-25, sharing no ancestor with `master`, so a public view and every clone
  that named no branch opened on that empty commit instead of the project. The switch was made
  on 2026-12-03 with `gh repo edit bigtonyk/MorpheusFX --default-branch master`, from this
  machine (`gh` 2.100.0, logged in as `bigtonyk`, which the API reports as `admin: true` here),
  and verified three ways: `gh repo view` gives `defaultBranchRef` `master`,
  `ls-remote --symref origin HEAD` answers `ref: refs/heads/master` at `f10083a`, and the API's
  `default_branch` reads `master`; the local `origin/HEAD` was then repointed at `master`. The
  Default branch control on Settings > General and a PATCH carrying `default_branch` to
  `/repos/{owner}/{repo}` remain the other routes, both needing admin.
  `main` is now gone, remote and local, and the repository has only `master`. Before deleting
  it, nothing was found to depend on it: no pull requests in any state, no releases or tags, no
  forks, no Pages site, no Actions workflows and no `.github` directory, and no branch
  protection or rulesets, which the API refused while the repository was private without Pro.
  Public since 2026-12-04, that refusal is gone: the protection endpoint answers "Branch not
  protected" for `master` and the rulesets list is empty, so a rule can now be added, and until
  one is the checks workflow reports rather than gates. The deleted branch's tree at `5ab17ea`
  held `README.md`, reading `# MorpheusFX`, and the standard Visual Studio
  `.gitignore` that `master` already carries; `master` had no `README.md`, so a full one was
  added before the deletion left the landing page without one. The remote branch went with
  `git push origin --delete main`, the local branch with `git branch -D main`, and the local
  tracking ref with a pruning fetch; `5ab17ea` is now unreachable by name and fetchable only by
  its hash until GitHub collects it. Deleting it was possible only after the switch, since
  GitHub refuses to remove a default branch - the API answers 422 "Cannot delete the default
  branch".
  The logotypes are not in the pinned tree - JUCE 8.0.9 ships no `vst3_doc` and no VST image
  anywhere - so they have to be fetched before any surface uses the name; the next bullet has
  the source, the folder and the sizes.
- **Obtaining the logotypes, and where they go.** The SDK repository's `doc` entry is a
  submodule pointing at `steinbergmedia/vst3_doc`, and the artwork is that repository's
  `artwork/` folder: four designs in each of eps, png and svg -
  `VST_Compatible_Logo_Steinberg`, `..._with_TM` and the `_negative` form of each - plus the
  `.ico` and `.icns` VST icons. A clone of that repository, or a raw fetch of a named file from
  `raw.githubusercontent.com/steinbergmedia/vst3_doc/HEAD/artwork/`, obtains them unaltered.
  They belong in this tree under `docs/artwork/vst-compatible/`, which the installer copies
  from; nothing in the build references them. The two sizes are not interchangeable: the
  `_with_TM` logo is the 20 x 18.7 mm one and the plain logo the 15 x 10 mm one, the `_negative`
  files share their sizes for dark backgrounds, and the pairing is measured rather than read
  off the page - the guidelines' four sample images are byte-identical to the four artwork
  pngs (474 x 443 beside "20 x 18,7 mm"; 481 x 309 and 473 x 311 beside "15 x 10 mm"), and the
  minimums apply to print and screen alike. The twelve files (four designs in three formats)
  are in place at commit `8bfca19d` - four designs as svg and png, each verified against that
  commit's blob. The eps originals, 12.4 MB of the set, are fetched only for a print job and
  are not tracked; the folder's `README.md` restates the sizes and that fetch route.
- **Toolchain.** The adapter requires CMake 3.22 and C++20; the Debug checks above were built
  and run with the installed MSVC toolchain.
- **Packaging the licence does not decide.** Installer layout, DLL architecture,
  side-by-side dependencies and missing-DLL behaviour are recorded in
  `docs/Installer-Layout.md`. The ASIO test matrix was waiting on the HaloLoop review; with
  that application deferred it stays open, and nothing above is blocked by licensing.

## 5. What this preflight settles

- The VST3 and standalone both build, and 69 parameters, schema 11 and mono/stereo buses
  already exist. Phase 5 task 1 is therefore not greenfield for parameters, automation and
  state, but it is not closed either: MIDI is declared off, the standalone's window and device
  are unexercised (`Phase-5-Standalone-Check.md` covers its player path), and the only DAW
  verification on record is Phase 2's REAPER run, which predates the Phase 4 surface.
- The host-free half of task 11 is built: `MorphFXRenderCheck` renders one fixed state
  through the built VST3 and measures another renderer's file against a stated tolerance
  (`Phase-5-Render-Comparison.md`). No HaloLoop render has been compared, and the
  HaloLoop half is still blocked at section 3.
- No ABI version, handle representation, buffer ownership rule, threading contract or
  deployment layout is fixed here. Fixing one before the review would be inventing the host.
- The next implementable slice is the native boundary, and it starts only after section 3 is
  answered.

## 6. Next input

Provide the HaloLoop repository/path (or the callback, effect-chain and interop files) and
permission to inspect it. Then the review can be completed, the ABI shape decided against the
actual callback, and the first Phase 5 implementation slice can start. Until then Phase 5 is
blocked at its mandatory review, not at a code choice.
