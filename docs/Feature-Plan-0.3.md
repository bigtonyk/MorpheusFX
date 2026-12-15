# Feature plan 0.3: what the plugin sells next

Written 2026-12-09, after `v0.2.0` was published and the checks moved to every push. The
previous plan (`docs/Feature-Plan.md`) covered phases 1 to 6; all of them shipped except 6.3
(accessibility) and 6.4 (MIDI), which move here with their numbers. Phase 7's delivery work is
partly here too: `v0.2.0` ships on pluginval's evidence, not on a DAW render.

Nothing here ships by being written. A slice is done when a measurement in `adapter/Tests/`
fails without it, and when the guide describes it the way the window and the host show it.

This plan is closed except 1.3, which waits on the Apple certificate. The counts, limits and
status in "Where the plugin is" are the state when it was written.

## Where the plugin is

Two complete ends per patch, 93 host parameters, 32 register slots, 18 factory programs, eight
modules per end, a 16-version preset document and a `.mfxb` bank file. It builds as a VST3 and
a standalone on Windows x64, and `v0.2.0` is the first release that reads its own version back
and fails when it drifts. The gate runs ten adapter checks, the core's `DelayTest`, the CPU and
allocation benchmark (printed, not compared), pluginval 1.0.4 at level 5 with GUI tests skipped,
pluginval 2.0.0 beta3 rendering the committed state and input against a checked-in reference,
and the render pin `cf6591b260cd19ed`. The audio checks now play the 32 factory ends at 48,
44.1 and 96 kHz, time a 120 ms echo at each rate, and load the plugin for a mono track.

What the plugin does not yet do: run on a Mac, mount in an Apple host, ship signed, install
itself, let a player own a program name, or morph between two presets that are not a program.
It does hear a MIDI controller now, through the input the host gives it: a CC a control was
taught moves that control, and a program change selects its row. Those two are all it reads
from a MIDI message.

## Principles

- **A slice is a sound, not a control.** It changes what a player hears or can reach, and
  arrives with an assertion that fails before it.
- **The host contract moves deliberately.** A new parameter id goes at the end of its list, and
  `adapter/Tests/ParameterIds.txt` grows in the same commit. A preset field goes behind a schema
  version, with the reader accepting every older one.
- **Goldens are compared, never regenerated.** A slice that moves a measured number says why in
  the commit that moves it.
- **The rate is part of every audio claim.** A new sound path is measured at 44.1, 48 and 96 kHz
  before it is called done, because two of the three are where a project actually runs.

## Ranking

| # | Item | Why it matters | Size |
| --- | --- | --- | --- |
| 1 | A macOS build (`1.1`, `1.2`) | The download runs on Windows only, and an AU is what many Mac hosts open. | L |
| 2 | Morph any two presets (`3.3`) | Done: two files become the pair, and the program list says `Two files` while they play. | M |
| 3 | One level across rates (`2.1`) | The 0.2.0 check read 0.45x to 0.70x at 96 kHz; 2.1 shows the probe caused it and the level holds within 1 dB. | M |
| 4 | Programs a player can own (`3.1`) | Done: a row can be named, and a saved document gives the pair a row of its own beside the 18 the build ships. | M |
| 5 | Signing, notarising, installing (`1.3`, `1.4`) | Done for installing: Windows ships a setup and macOS a package that place the plug-in and the app. An unsigned download still asks the player to trust a warning, which waits on the Apple certificate. | M |
| 6 | A browser that can be searched (`3.2`) | Done: words filter the strip by name or tag, `*` shows the favourites, and a right press marks one. | M |
| 7 | MIDI learn and program change (`4.1`, `4.2`) | Done: a right press on a control teaches it the next CC, a program change selects its row, and the host's display follows it. | L |
| 8 | Tempo-synced LFO (`4.3`) | Done: a box beside the tap makes one LFO cycle a note value at the tempo in force. | S |
| 9 | Record the morph (`4.4`) | Done: a capture holds the position of each block, a replay plays them over the span the capture took, Record and Play are buttons on the Sequencer page, and the project carries the sweep. | M |
| 10 | Accessibility (`5.1`) | Done: Tab reaches every control in reading order, a ring marks it, a screen reader gets a name and a description for each control, and every drawn word meets a 4.5:1 contrast floor. | M |
| 11 | A/B/C/D snapshots (`3.4`) | Done: four slots on the Sequencer page hold a whole pair each, a press puts one back, a right press stores over one, and a saved project brings all four back. | S |
| 12 | Master output trim (`6.2`) | Done: one knob and one host parameter set the level the whole pair leaves at, and the ends keep their balance. | S |
| 13 | Tail display (`5.3`) | Done: the meter draws how long the echoes take to fall 60 dB, from the delay and the feedback of the longest line. | S |
| 14 | A sidechain key for the duck (`6.1`) | Done: a host's key rides a second input bus, and a signal on it lowers the wet without reaching the output. | M |
| 15 | An editor that scales (`5.2`) | Done: a host's scale request draws the whole window at 125 or 150 percent, the design keeps its 620x768, and a request past 150 stops there. | M |
| 16 | A mono bus check (`2.2`) | Done: a mono instance reads 1.000x of one channel of the stereo one on the same tone. | S |
| 17 | Undo a list, not a value (`5.4`) | Done: a right press on Undo lists the steps by name, and a press on any line puts that pair back. | S |
| 18 | Position as a matrix destination (`6.3`) | Done: a cell aimed at Position moves the morph, so an LFO row sweeps the pair from one end to the other. | M |
| 19 | pluginval acceptance tests (`2.3`-`2.9`) | Done: a host this project does not own renders every config in `adapter/Tests/acceptance/` bit for bit - five today: the render pin's patch, a Modern page with reverb and a moving LFO at 48, 44.1 and 96 kHz, and a tempo-synced patch under a fixed playhead - and a self-test proves the gate can fail. | S |
| 20 | MIDI program change (`4.2`) | Done in row 7: a change from the host's input selects its row. | S |

The order is what a player notices first, then what the tree can measure cheaply. A row that
depends on another is placed after it, not before.

## Phase 1: reach

| Slice | Change | Proven by | Size |
| --- | --- | --- | --- |
| 1.1 | A universal macOS VST3 build | checks.yml on a macOS runner builds both slices; a load in JUCE's host renders the 48 kHz reference | L |
| 1.2 | An AU (Audio Unit) on macOS | the same load through the AU wrapper restores the same state | M |
| 1.3 | Sign and notarise both platforms | a downloaded, installed bundle carries a valid signature; the notary log is the evidence | S |
| 1.4 | An installer that places the files | a fresh machine installs and a host finds the plugin without a hand copy | M |

1.1 first, because every other Mac slice rides on it. The render pin is not portable: a second
toolchain produces its own fingerprint, so the macOS check compares the plugin against the same
state and input through its own reference, recorded once from the first build and labelled with
its toolchain, as `docs/Phase-5-Render-Comparison.md` already requires.

1.3 needs a certificate and a notary account, so it is a decision before it is a slice; the
builds are already reproducible enough to sign.

## Phase 2: trust

| Slice | Change | Proven by | Size |
| --- | --- | --- | --- |
| 2.1 | One level across rates | HostCheck: every factory end within 1 dB of its 48 kHz reading on a steady tone, tightened from the 0.30x-1.60x band | M |
| 2.2 | A mono host hears the patch | HostCheck: a mono instance reads 0.89x to 1.12x of one channel of the stereo one on the same tone | S |
| 2.3 | Acceptance tests in the gate | checks.yml: pluginval 2.0.0 beta3 runs every config in `adapter/Tests/acceptance/` - five today: the render pin's patch, a Modern page with reverb and a moving LFO at 48, 44.1 and 96 kHz, and a tempo-synced patch under a fixed playhead - and each matches its own reference | S |

2.1 was the open question from the 0.2.0 work: the ends measured 0.45x to 0.70x of their
per-sample 48 kHz level at 96 kHz, the delay time was right, and nothing said why. It is
answered, and it was the probe rather than the engine: see Phase 2 progress below.

2.3 was scoped in the previous plan's 7.2 as the one route to a third-party render that costs no
DAW licence. It waited on pluginval 2.0.0 leaving beta, because acceptance testing is new in
2.0.0. That gate was lifted on 2026-12-11: beta3 is the newest release, and this plan pins the
tag rather than waiting again. The stable `v1.0.4` validate step stays beside it.

## Phase 3: library

| Slice | Change | Proven by | Size |
| --- | --- | --- | --- |
| 3.1 | Programs a player can own | ProgramCheck: a renamed row survives save and reopen and shows its name in the box; a saved document adds a row, and its pair returns after a reopen | M |
| 3.2 | Tag, search and favourite presets | PresetCheck: a tag filters the list; a search finds a file the arrows would not show first | M |
| 3.3 | Morph any two presets | PresetCheck: two `.mfxp` files become the pair, and the blend renders their middle | M |
| 3.4 | Snapshots A, B, C and D | ProgramCheck: four stored pairs each return the sound they stored, each from its button on the Sequencer page, a right press stores over a slot, and a saved project brings all four back | S |

3.1 is the smallest step that makes the library personal, and it needs a place to live: the
factory rows are program data inside the plugin, so a user row is a document, which is why
3.1 and 3.3 share the file the browser already reads.

3.3 is the one to watch for scope. Loading a file into an end already exists (3.1 of the old
plan); the new part is a pair the player picks, stored with the state so a project reopens on
it, and a rule for what the program list shows while a pair is loaded.

## Phase 4: play

| Slice | Change | Proven by | Size |
| --- | --- | --- | --- |
| 4.1 | MIDI CC learn | ProgramCheck: a CC moves the parameter it was learned on, through processBlock(); the window says which control waits, names the CC it took, and leaves the line empty when the CC goes; HostCheck: the wrapper advertises a MIDI input and a saved state keeps the map | L |
| 4.2 | Program change selects a row | HostCheck: a change through the host's input leaves the pair on the values the host gets from the same row, and the host's program index and name follow it; ProgramCheck: a change selects its row, and one past the last row selects nothing | S |
| 4.3 | LFO rates as divisions | ProgramCheck: one cycle per division at the tempo in force, 1/4 at 120 bpm is 2 Hz and 1/4 at 90 is 1.5 Hz; the output's own level rises four times in two seconds at 1/4 and once at 2 bars; HostCheck: the host's list holds one division control | S |
| 4.4 | Record a morph gesture | HostCheck: a one-second sweep of Position, captured through the host, plays back over one second - the pair's level rises at 0.50 s of the replay, and a new instance that reads the saved state plays it back at the same point; ProgramCheck: Record and Play are buttons on the Sequencer page, each writing its own host parameter | M |

4.1 changes `NEEDS_MIDI_INPUT`, which a host reads at scan time, so it is a surface change and
not a dialog. The learned map belongs to the state, not to the plugin, or a project would sound
different on another machine.

4.4 reuses the sequencer's clock and the morph's own duration; what is new is a buffer of
positions and the transport that replays it. Its two switches are host parameters and buttons
on the Sequencer page at once, so a hand and an automation lane reach the same pair. The buffer
is not a parameter, so it travels in the project's state under a `GESTURE` element, and a
project opened at another rate scales the span, so the sweep keeps the time it took.

## Phase 5: surface

| Slice | Change | Proven by | Size |
| --- | --- | --- | --- |
| 5.1 | Accessibility and keyboard control | ProgramCheck: Tab reaches every control on every page, the ring is drawn on the focused control, four rotaries, a button, four lists and a cell answer a screen reader with a title and a description, and the 434 words on the four surfaces, a pinned count, meet 4.5:1 | M |
| 5.2 | Scale the editor | ProgramCheck: the design keeps its 620x768 at 100, 125 and 150 percent, the window draws 775x960 and 930x1152, every cell is its own rectangle times the scale, and 200 percent stops at 150 | M |
| 5.3 | The tail, drawn | ProgramCheck: the drawn length follows the delay and the feedback - 120 ms at 0.5 draws 1.20 s and 0.9 draws 7.87 s, the bar 15 and 96 px | S |
| 5.4 | An undo list | ProgramCheck: the history names each step - three edits read back by name - and a press restores the middle one, the two after it gone; the window's list names the dial the edit was made on | S |

5.1 is the old plan's 6.3 and the follow-ups' item 9. The audit comes first because a custom
look and feel decides how much this costs.

## Phase 6: engine

| Slice | Change | Proven by | Size |
| --- | --- | --- | --- |
| 6.1 | A sidechain key for the duck | HostCheck: a signal on the key lowers the wet without reaching the output | M |
| 6.2 | Master output trim | HostCheck: the pair's level moves and both ends keep their balance; ProgramCheck: the trim's knob sits on the Modern page beside the duck, and the contrast check holds 434 words on the four surfaces | S |
| 6.3 | Position as a matrix destination | HostCheck: an LFO source moves Position and the ends cross | M |

6.1 added a second bus, which is the largest host-surface change in this plan after MIDI. It
came last for that reason, and because the duck already answers the common case. It is done:
see Phase 6 progress. 6.3 is done as well: the matrix has a ninth destination, and a cell there
moves the morph. See Phase 6 progress for both.

## Sequencing

Phase 1 and 2 are independent. Phase 3's 3.1 must land before 3.2 and 3.3, because both write
to the same folder and the same document. Phase 4 is independent of the library and can run in
parallel with it, unless 3.1 lands first and the learned map travels in the state it introduces.
Phase 5 is independent throughout. Phase 6.3 depends on the matrix path, not on the window.

## Not in this plan

- Linux. A third toolchain and a third package, for a share no measurement here can see yet.
- AAX. The SDK is licensed per developer and the audio path is the same one; nothing in it
  would teach this project anything about its own sound.
- Oversampling. The engine has no aliasing report against it, and the benchmark would have to
  carry a second figure for every case.
- Mobile. The editor is a desk instrument, and every gesture in the guide assumes a mouse.

## Phase 1 progress

1.4 is done: the download a player runs places the files. On Windows,
`installer/MorphFX.iss` builds `MorphFX-<version>-windows-x64-setup.exe` through
`tools/make_installer.py`: the VST3 bundle goes to `C:\Program Files\Common Files\VST3`, the
folder every host searches, and the standalone to `Program Files\MorphFX` with a Start menu
entry, the guide, the licence texts, the source offer and an uninstaller. The release job
builds it after the package, names it and its hash in the notes, and then measures it:
the setup runs silently, the plug-in file is at the standard path, `MorphFXHostCheck` loads
the installed bundle, and the uninstaller takes both away again. A setup that wrote to the
build folder, or somewhere only its wizard knows, fails the first file test; one that left
the bundle behind fails the last. Measured on a dry run: the setup is 5 139 499 bytes, the
notes name it and its SHA-256, and `MorphFXHostCheck` on the installed bundle printed
`RESULT load=ok params=ok ... key=ok`.

On macOS, `tools/make_pkg_macos.sh` builds `MorphFX-<version>-macos.pkg` from three
`pkgbuild` components that `productbuild` combines: the plug-in in
`/Library/Audio/Plug-Ins/VST3`, the app in `Applications`, and the guide, licence texts and
offer in `/Library/Application Support/MorphFX`. The app's component is pinned in
`installer/MacAppComponent.plist`, because a bundle component is relocatable by default and
an Installer that found a second copy of the app would put it there instead. The Mac job
installs it with `installer -pkg`, finds those three paths and removes them. Measured on a
dry run: the package is 14 662 730 bytes and all three paths appear after the install. The
package is not signed or notarised, like the zip: that is 1.3, and it waits on the
certificate.

The zip stays the download for a machine where the setup cannot run, and the guide names it
that way. A dry run of the release job packages under a local tag, so the installer and its
install test are measured on every dispatch and every tag rather than only on a release.

## Phase 2 progress

2.1 is done, and it was a measurement before it was a change. The 0.45x to 0.70x the ends read
at 96 kHz was the probe. The sweep played a click of one sample, and one sample carries half the
energy per second at twice the rate, so every end reads 1/sqrt(2) = 0.71 before the engine is
asked: the gap was the test signal, not damping, the level law or module memory.

The sweep now plays a steady 1 kHz tone whose phase runs across blocks, so the tone is
continuous at every rate, and each end is held to its own 48 kHz reading within 1 dB.
`HostCheck` prints 1.00x to 1.01x at 44.1 kHz and 1.00x to 1.00x at 96 kHz, 0 ends outside the
band, 0 silent, and the same end quietest at every rate. The band was 0.30x to 1.60x, which the
click's own 0.71 passed; the 1 dB bar fails that 96 kHz reading at every end.

The sweep leaves each end's modulation as its program stores it, so a moving read is measured
too: 1.00x to 1.01x at 44.1 kHz and 1.00x to 1.02x at 96 kHz, 0 ends outside the band. Holding
the depth at 0 was a narrower question, and this slice's first sweep asked only that one.

A core experiment during the slice resolved the envelope's destinations on a fixed time step
instead of once per chunk. It moved the end named Sweep A to 0.35x at 96 kHz, and the level
sweep with the depth moving now fails that move; the experiment was reverted, and the plan
keeps the figure as the case the bar is there to catch.

2.2 is done. `HostCheck` loads the plugin twice, once as a host configures it for one channel
and once for two, and plays the program named Reflexion at A on the same 1 kHz tone for the
same 1.88 s. The mono instance has one output and reads 1.000x of the stereo instance's left
channel (0.1176 against 0.1176), so a mono track is not quieter and does not lose the patch.
The bar is the same 1 dB either way. The check fails on either part of the claim: with the
mono load asking for two channels it printed `2 out` and failed, and with the mono tone at
half the amplitude the ratio fell to 0.421x and failed, because the patch's shifter does not
scale with it. The tone is a synthetic input; what the check proves is the level path, not a
listening test.

2.3 is done, and its gate was lifted on purpose. pluginval 2.0.0 is still a beta
(`v2.0.0-beta3`, 14 October 2026) and is the only release with acceptance testing: it renders a
committed state and input and compares the output with a checked-in WAV. `checks.yml` pins that
tag beside the stable `v1.0.4` validate step, so the contract keeps its stable check and the
sound gains a third-party one. A beta is a known risk, written here rather than discovered
later.

The fixture is the render pin's own, so the two checks play one patch and not two assemblies of
it. `RenderCheck` now writes the project state it applies (`morphfx-render-vst3-state.bin`)
beside the state document, the input and its render; those first two and the config and the
reference live in `adapter/Tests/acceptance/`. pluginval's render is bit-identical to
`RenderCheck`'s: 144384 frames on two channels, 0 difference, against a tolerance of 1e-6 per
sample. `RenderCheck`'s hash still reads `cf6591b260cd19ed`, so the host's render is the pinned
sound and not merely a repeat of itself.

The check fails on either half of its claim. With no state the render is the default patch and
reads `max abs diff 0.151459 > tolerance 1e-06`, exit 1 - and 0.151459 is also the peak
`RenderCheck` reports against its own defaults render, so the two checks name one difference.
With A's End Trim moved 1 dB, the sound the state holds changes and the check reads
`max abs diff 0.0155547 > tolerance 1e-06 (first at channel 0, sample 5071)`, exit 1. The
reference was recorded from this build on a Windows machine; a runner whose arithmetic differs
would show it as a small difference, and the tolerance is the number to raise then.

2.4 adds a second config, so the gate pins two sounds rather than one. The patch is the render
pin's own document with the Modern page in use: the second LFO moves a read by 35 ms and 20 ms
at its ends, and the reverb network runs at a decay of 2.5 s and 1.8 s with a level of 0.45 and
0.35. `RenderCheck` writes that state and its render as `morphfx-render-modern-*`, and
`adapter/Tests/acceptance/` holds its blob, its config and its reference, whose config hash is
`e8b6d89d13aaaaf4`.

The render reads peak 0.141968 (-17.0 dBFS) and rms 0.017717 (-35.0 dBFS), and pluginval's
render of the committed blob is bit-identical to `RenderCheck`'s: 144384 frames on two
channels, 0 difference. The second patch has to be a different sound from the first, or its
reference would pin the same samples under another name: `RenderCheck` fails when its modern
render is silent, differs by nothing from the stereo render, or gains latency.

Both halves of the claim fail when they should. With the stereo blob in place of the modern
one, pluginval reads `max abs diff 0.196678 > tolerance 1e-06 (first at channel 0, sample
5071)` and exits 1. With the reverb's level at 0 in the patch and the rest unchanged, a render
of that patch differs from the committed reference by 0.0714953, so the reference holds the
reverb and not only the moving LFO; the comparison is a WAV comparison, since that temporary
patch is not a committed config. The committed blob passes again at 0 difference.

2.5 pins the same Modern patch at 44.1 kHz, the rate most projects run at. The rate is held
separately because a different rate rebuilds every coefficient, delay length and LFO period:
a 44.1 kHz render is a different set of samples, not the 48 kHz render with another label.
pluginval treats it that way. With the 48 kHz reference in the 44.1 kHz config's place it
prints `reference sample rate (48000) doesn't match the render (44100)` and exits 1, so a
single reference cannot cover two rates and each rate needs its own config, input and
reference.

The third config has its own input, `morphfx-render-input-44100.wav` (132608 frames, 3.007 s
in whole blocks), and its own reference, recorded from the same state blob as the 48 kHz one,
so the two Modern references describe one patch at two rates. Its config hash is
`f054f22168fbd781`. The render reads peak 0.140792 (-17.0 dBFS) and rms 0.017669
(-35.1 dBFS), and pluginval's copy is bit-identical to `RenderCheck`'s: 132608 frames on two
channels, 0 difference. With the stereo blob in place of the Modern one, pluginval reads
`max abs diff 0.196277 > tolerance 1e-06 (first at channel 0, sample 4659)` and exits 1, and
the committed blob passes again.

2.6 adds 96 kHz, the third rate the rate rule names, so the reverb and the moving LFO are
pinned at all three. Its input is `morphfx-render-input-96000.wav` (288768 frames, 3.008 s),
its config hashes to `932274a7e79816d7`, and its render reads peak 0.142662 (-16.9 dBFS) and
rms 0.017777 (-35.0 dBFS). pluginval's render of it is bit-identical to `RenderCheck`'s:
288768 frames on two channels, 0 difference. The two other rates come from one code path, so
the check writes both from one loop and its `RESULT` line carries `modern44100=` and
`modern96000=`.

Both failure proofs hold at 96 kHz as at 44.1. With the stereo blob in place of the Modern
one, pluginval reads `max abs diff 0.197264 > tolerance 1e-06 (first at channel 0, sample
10143)` and exits 1. With a reference from another rate in place, it stops with `reference
sample rate (48000) doesn't match the render (96000)` and exits 1. What the three-rate sweep
of 2.1 measures is the level of a steady tone; what these configs pin is the samples, so a
rate-dependent read or a module that ignores the rate fails here.

2.7 makes the gate prove it can fail. A gate that only passes says nothing about a wrong
reference: a config copied with its reference and never re-recorded passes, because each
config is compared with its own file. `adapter/Tests/acceptance/gate-selftest.sh` hashes the
reference each manifest names and exits 1 if two are the same bytes, then builds a probe
config from the render pin's state and input with the Modern patch's reference in place of its
own, and asserts exit 1 with `"outcome": "failed"` - so a missing file or a bad rate cannot
stand in for a comparison failure. `checks.yml` runs it after the gate.

With a copied config and its copied reference in the directory, the gate read `configs run: 5`
and all five passed; the self-test read `two references are the same file:` and exit 1. With
the probe given the right reference instead of a wrong one, it read `a wrong reference exited
0, not 1` and exit 1, so the assertion is not a line that always passes. The committed tree
reads `references: 4 files, all different` and `the acceptance gate can fail`, exit 0.

2.8 makes a stale reference fail. A reference records the hash of the config it was rendered
from, and pluginval compares the two on every run, but a mismatch is only a warning -
`reference was recorded from a different config (stale?)` - and the run still passes. With the
Modern config's tolerance raised from 1e-6 to 1e-5, the gate read four `PASSED` and exited 0
while its reference held another hash (recorded `e8b6d89d13aaaaf4`, current
`6065e3d03822d3e9`): a weaker tolerance would have weakened the gate in silence. The gate step
now keeps each run's log, and a step after it fails when any log holds that warning. The
committed tree reads `references: 4 logs, every config matches its reference`, exit 0; the
edited config reads `a reference does not match its config; re-record it with
--record-missing`, exit 1. The check reads logs the gate already wrote, so it costs no second
render.

2.9 pins a tempo-synced patch in a host. The config applies
`morphfx-render-tempo-state.bin` - the render pin's settings, with the sequencer stepping
Position through eight steps of an 1/8 note and the LFO's division at 1/4 - and hands
pluginval a fixed playhead at 120 bpm in 4/4. The reference reads peak 0.206869 (-13.7
dBFS) and rms 0.022578 (-32.9 dBFS), and its config hash is `c83320dd10da97d6`.

The playhead sat at the fallback tempo (65 bpm) at first, for a measured reason. The tempo
reached the engine a block late: `processBlock()` handed the playhead's figure to the
message thread, which resolved the echoes and published the tempo the engine plays at. A
trace of the engine read 65 on the first block and 120 from the second in one run, and 120
from the first block in another. With a division in the patch, that race moved the LFO's
starting rate, and a recording at another tempo was not reproducible - ten checks of one
recording gave eight passes and two failures, and the two renders parted at sample 6333.

The tempo now reaches the engine before the first block renders. `processBlock()` stores the
playhead's figure in `m_blockBpm` and `publishAutomatedParameters()` hands that figure to the
engine, so the block that is about to render is already at the host's tempo; the message
thread still resolves the echoes and writes `TapTempoBpm` back to the host. A tap or
`setHostTempo()` writes the same figure, because a check has no playhead to hand one over.
At 120 bpm the reference is then stable: ten checks in a row read `max abs diff 0`. The
binary before the change fails nine of ten runs against that same reference, every failure
at `max abs diff 0.233985`, so the first block's tempo is what the samples pin.

The echoes had the same one-block lag, and a rendered repeat could hear it. The delay
milliseconds are host parameters, and only the message thread may write one, so a tempo
change moved a repeat one block after the block that played the new tempo. `HostCheck`
measures the block that reads the change: a 120 bpm playhead over a row resolved at 65,
with no message pumped, gave a repeat at 115.00 ms - the old tempo's 1/8 - where the new
one asks for 62.50 ms. `processBlock()` resolves the row's divided lines itself now, by the
rule the message thread uses, and hands them to the controller before the block renders;
the host's parameter copy still follows on the message thread. The same measurement reads
62.00 ms, stable over three runs. The figure is the tempo the block handed over - a
playhead's change or a tap - so a tap outranks the playhead until the host moves: the tap
case in `HostCheck` still reads 31.00 ms for a 250 ms tap.

All three parts are in the sound. With `Sequencer On` set to 0 for the same state and
playhead, pluginval reads `max abs diff 0.260117 > tolerance 1e-06 (first at channel 0,
sample 5540)` and exits 1. At 100 bpm it reads `max abs diff 0.295496 ... sample 6325`, so
the host tempo is in the render. With `LFO Division` set to Rate, 1/4 reads `max abs diff
0.300096 ... sample 5892`; with it set to 2 bars, `0.259352 ... sample 5869`. Removing the
playhead altogether reads `0.289512 ... sample 6203`: the render leaves the host's tempo
altogether, which is the figure a recording at 65 bpm could not show.

The division only reached the sound after a defect found and fixed in this slice. A host's
choice never changed the render: the value was lost in the morph, not in the adapter's
publish list. `MorphController::publish()` writes every id whose interpolation policy is not
`None`, taking each value from the two ends' configurations, and `LfoDivision` carried
`Stepped`, so every block wrote the pair's default 0 - Rate - over the host's choice. Its
policy is `None` now, like the other controller-owned ids, and
`publishAutomatedParameters()` publishes it instead. `StressTest` pins one fewer driven
parameter (32) and `RandomTest` names the division among the ids the controller owns.

The choice now stays in the session, which showed up in `HostCheck`: its parameter-identity
check set 1/4 and never put it back, so the envelope and name-layer checks that came after
heard a 2 Hz LFO and their comparisons failed (the name layer read 25 of 32 ends
mismatched). The check puts the choice back now, and the goldens are untouched. The defect
itself is item 13 of `docs/Plug-in-Followups.md`.

## Phase 3 progress

3.1 is done for names, not yet for rows of the player's own. The plugin's own rename call
keeps the name: `changeProgramName()` stores it beside the values, `getProgramName()` returns
it, and the state carries it in a `PROGRAMNAMES` element written only when a name differs from
the build's, so an untouched project keeps its size. A rename selects nothing and
moves no value: `ProgramCheck` renames row 1, reads the name back, checks the current program
stayed Init with its 0 ms delay, and saves and reopens the state to find `Night Drive` there.
An empty name gives the row the name the build ships. The window follows the name: its list is
rebuilt when the name count moves, and the check renames a row under an open editor and reads
`Starting Point` in the box. Writing the element under a version the reader does not know
drops only the names, and that fails the save-and-reopen line and nothing else.

The player reaches it from the window too. A second press on the program box opens a name box
laid over it, holding the row's name with the text selected: Return commits, Escape and a lost
focus cancel, and the box takes the name on the next tick. The name box sits on the program
box's own rectangle, so neither strip grows: `ProgramCheck` compares the two bounds and reads
them the same. Expanding the name box by 8 px fails that one line and nothing else. The check
types `Key Row` and presses Return to find the processor's row renamed and the box showing it,
presses Escape on `Thrown Away` to find the name unchanged, and commits an empty name to get
`Init` back.

A VST3 host cannot rename a program. JUCE's host wrapper makes
`AudioPluginInstance::changeProgramName` a no-op and reads the program list once when it loads
the plugin, so a host's rename never reaches the plugin and a reloaded instance lists the
names this build ships. `HostCheck` pins that: a rename through the host leaves the row under
its own name, and the reloaded instance and a fresh one list the same name. The fact is there
so the limit stays known - a wrapper that started forwarding a rename would fail it - and the
window's press is where a player names a row.

The document half is done too, on one rule: a whole document names the row after its file,
and every other way the pair arrives ends it. The rule has one home - `setUserRowName()`, and
`applyPresetJson()` decides which name it gets, from the document's scope and the file name
the caller passes - so a save, a file import, a paste with no file behind it, a two-file pair,
a scramble, a factory program and a state all read the same way. The row sits beside the 18
rather than in place of one: `getNumPrograms()` is still 18 and the window's box carries 19
items. An undone edit keeps the row, because the sound is still the document's. The state
carries the name in a `userRow` attribute, written only when a row exists, so an untouched
project keeps its size.

`ProgramCheck` saves a document named `Kept Row` on Slapback's pair, saves the state, and
reads it into a fresh instance: the row is `Kept Row` and the A delay is the value the pair
had at the save. Dropping the state's read of the attribute fails exactly `the user row
survives save and reopen`. The window's fact is the count: saving a document takes the box
from 18 items to 19 with `My Row` last, and a factory row takes it back to 18.

The row takes its name from its file, and the player can change that name in the window: the
same second press on the program box opens the same name box, filled with the row's current
name, and Return keeps what was typed. One rule decides which row is renamed - the box names
the row the box shows - so `beginProgramRename()` and `commitProgramRename()` ask the same
question. An empty name leaves the player's row as it was, because the document still holds
it; ending the row is a factory program's, a two-file pair's, a scramble's or a one-end
import's job. `ProgramCheck` opens the box on `My Row`, types `Kept Row`, and finds both the
processor's row and the box on the new name with program 0 still `Init`; an empty commit
leaves `Kept Row`. Renaming the program row instead fails three of those lines, including
`renaming the player's row leaves the program rows alone`.

A player ends the row directly too: Delete on the program box calls `endUserRow()`, and the pair
plays on, because the row is a name for the sound and not part of it. With only the 18 factory
rows the branch returns before it ends anything, so `Delete on a factory row is not taken` and
`Delete on a factory row changes nothing` pin the refusal: the state compares equal before and
after, and the box still shows 18 rows. Returning `true` from that branch fails the first of
the two. The check compares the
whole state: it takes the state before a document names the pair, ends the row with Delete, and
finds the same bytes. A pair reset inside `endUserRow()` fails `the pair plays on after its row
goes` (with the box line), and removing the Delete branch fails all three of `Delete ends the
player's row`, `the box names the program again` and `the pair plays on after its row goes`.

The row stays in the window, and the host's program list keeps its 18 rows. A host's list is
`getNumPrograms()` and `getProgramName()`, and both still answer with the factory rows while a
document names the pair: a VST3 host reads that list once, when it loads the plugin, and has
no call that tells it of a row added later, so a list that grew would be right in one instance
and stale in the next - the drift `HostCheck` already measures for a rename. `ProgramCheck`
pins the answer: 18 rows, no name at index 18, and `Fractal` still last while a document names
the pair. Returning the row at index 18 fails that line and nothing else.

The three other ways in are pinned the same way. The check names a row from a document, then
loads a two-file pair, scrambles with a seed, and imports a one-end document: each line reads
`userRowName()` as empty. It also reads the document back through `loadPresetFromFile()` and
finds the row on its file's name again. With the three clears removed, exactly those three
lines fail (`a two-file pair takes the user row away`, `a scramble takes the user row away`,
`a one-end import takes the user row away`) and the rest of the run passes.

3.3 is done, on the processor path and in the window. `PluginProcessor::applyPresetPair()`
reads two `.mfxp` documents, validates both before writing either, and puts the first on A and
the second on B. A file becomes the sound it plays, by the law a capture uses: a pair document
is read at the position it was saved with, so a preset saved at B contributes B's end and not
its A end, and a one-end document is that end. The pair's own axis - Position, Curve, both
durations and the sequencer - stays with the session, so a load moves no blend and stops no
pattern. An accepted load is one undo edit, clears the register pairing and marks both ends
imported, as an import does.

`ProgramCheck` builds two documents, one saved at position 1 and one at 0, and loads them: A
must hold the first file's 240 ms B end and B the second's 480 ms A end, Position must keep
the session's 0.25, and neither end may name a register. A second file whose schema name is
not this build's is refused with `End B: ` and neither end moves, which is why both documents
are read before either is written. A one-end file lands on its end as it stands. The loaded
pair at Position 0.5 then agrees with a pair built by importing one end at a time by
0.000000000, and differs from either end by 0.326 and 0.276. Reading a pair document at its A
end instead - a one-line revert of the shaped position - fails the end line and the middle line
and nothing else.

The window reaches it now. **Two files** on the preset strip, before **Undo**, asks for the
file for A and then the file for B and loads them: two dialogs rather than one, because which
file is which end belongs to the player. The second dialog starts after the first callback has
returned, so the chooser it replaces is not destroyed inside its own callback. The button is
70 px and the strip's name keeps 350 px, both read from the built window.

The program list's rule is a row of its own, named `Two files`: no program names that pair, so
the list says what plays rather than leaving the old row's name over a sound that row does not
describe. The row is the window's, and the host's list is unchanged. A program change, a
document, an undo or a compare swap that puts another pair back, and a scramble all clear it,
and the list names the row again. Where the pair came from travels in the undo and compare
snapshot, so an undo of an edit made to a two-file pair keeps the row: the snapshot holds the
pair and its origin together.

The strip holds its controls at any width the window has, not only the standing 620. A window
narrower than 604 px closes the row's gaps from 4 to 2 px and narrows **Two files** to 58 px
and the edit pair to 44 px, which are the widths their words need at the 20 px height; the name
takes what is left. At 260 px the name is 28 px and every control still sits inside the window.
A 200% display or a host's smaller frame is where that matters.

`ProgramCheck` measures the button - its bounds between the browser's arrow and Undo, its words
against the font, the name's 350 px and the row it sits in - and the list: a two-file load from
the window writes both ends, the list gains one row and shows `Two files`, and selecting a
program row leaves 18 rows and that row's name. Dropping the extra row fails the list line
and nothing else. The origin facts fail three ways on their own: with the snapshot's flag and
the scramble's clear removed, undo after a load, a compare swap back to a program pair and a
scramble each keep `Two files` over a pair that is not the two files, and exactly those three
lines fail while the rest of the run passes. The row is measured at 512 and 260 px as well: the
controls stay inside the window, in order, and the two-file and edit buttons keep the width
their words need. Forcing the standing widths at every width - the one line that picks the tight
row - drops the name to 0 px at 260 and fails that width's fit line and nothing else.

The same block measures the reopen: the state is saved before the pair's first block and read
into a fresh instance, which keeps 240 and 480 ms on its two ends and plays the middle with
0.000000000 difference. The reopened pair is not `pairIsFromFiles()`, because a project carries
the sound and not the two files that built it. A second reopen with one end's wet taken out
differs by 0.150, so the comparison answers to the pair and not only to two renders of one
build. No state code changed: the pair was already in the parameters and the program data, and
this is the measurement that was missing.

3.2 is done. The browser reads the folder's rows and then the words the strip holds, so a
search is a shorter list rather than a jump inside the whole one: `filterPresetEntries()` keeps
a row only when every word matches, `*` is a favourite, `#word` reads the tag, and any other
word matches the name or the tag without regard to case. `PresetCheck` tags `mid` with `space`
and marks `Zeta`, and reads both back from `Preset-Index.txt`: `#space` keeps only `mid`, `*`
only `Zeta`, `#space *` keeps nothing, and `spa` finds `mid` by its tag. The search claim is a
comparison: the whole folder steps from `Alpha` to `mid`, and the word `zet` opens `Zeta`,
the row two steps away.

The tag and the star live beside the folder, not in the document, because a document is the
sound and a tag is what a player calls it: filing a preset leaves the file's bytes alone, and
the check compares them. A row that loses both fields leaves no line, so an empty index is
deleted rather than kept. With the filter's tag branch removed, `a tag filters the list` and
`a tag matches without regard to case` fail and the rest of the run passes.

The window reaches it too: a second press on the preset name lays a box on the name itself, so
the strip keeps its width, and Return hands the arrows the words. `ProgramCheck` measures the
box's bounds against the name, the press that takes the words and leaves no row, the words
kept for the next press, and empty words showing the folder again; a press that opens nothing
fails two of those lines. A filtered strip names its words too: with one document in the folder
and the word `mar`, the name reads `mar: Marked` and the tooltip carries `mar`, so a row a
search found cannot look like the whole folder. Dropping the words from the name fails that
line, and so does dropping them from the tooltip, since the one fact asks both.

The right press is measured the same way, on a folder the check writes, because the machine's
own preset folder may hold nothing: `setPresetFolder()` points the strip at one document, and
`ProgramCheck` sends a right press through the same listener. The name reads `* Marked`, the
folder's index holds one star, a second press reads `Marked` again and leaves no star, and the
strip goes back to the player's folder afterwards. A right press that marks nothing fails
`a right press marks the row and shows a star` and `the mark is kept in the folder's index`;
a press that only ever marks fails `a second right press clears the mark` and `the cleared mark
leaves the index`.

3.4 is done, on the data the compare slot already held. Four slots take a whole pair each -
both ends' values, routing and module sets, and Position, Curve and Curve Type - so four ideas
can be kept and heard in turn. The four travel in the project's state under a `SNAPSHOTS`
element, written only when a slot holds a pair, so a project that never stored one keeps the
size it had, and a reopened project brings its four pairs back; a preset, a program row and a
bank do not carry them. A press on an empty slot stores, a press after that recalls, and a
right press stores over a slot, so a pair that moved can be kept where it was. A recall is
pushed onto the undo stack, so the pair it replaced comes back with one press of Undo.

`ProgramCheck` stores four pairs that differ in delay, Position and one routing cell, moves
the live pair off all four, and presses A to D: each press has to return its own values,
routing and axis included. Dropping the `applyPair()` call from `recallSnapshot()` fails that
line, `a recall is an edit, so undo puts the pair it replaced back` and `a right press stores
the live pair over the slot, and the press recalls it`, and nothing else. The same block saves
the state and reads it into a fresh instance, which must bring back four slots with the
values, routing and axis each held; dropping the write of the element fails
`a saved project brings all four stored pairs back` and nothing else, and the state reads
`snapshot state: 5205 bytes with four pairs, 2963 bytes with none`. Reading a state written
before any store into an instance that holds four pairs leaves four empty slots, so an
untouched project carries nothing here; that is the second line. The window's fact is the
four buttons:
`snapshots: A 40x20 at 74, B 40x20 at 118, C 40x20 at 162, D 40x20 at 206`, under the word
`Snapshots` on the Sequencer page. The contrast check moved from 427 words to 432 with those
five, and its pinned count moved with them.

## Phase 4 progress

4.1 is done. A right press on a control waits for the next CC, and that CC then moves the
control; a second right press takes the CC away. The map lives beside the parameters in a
`MIDILEARN` element, written only when a CC is bound, so an untouched project keeps its size,
and the plugin now advertises a MIDI input bus (`NEEDS_MIDI_INPUT TRUE`). The wrapper adds
2080 MIDI CC parameters of its own when a plugin takes MIDI; those are switched off, so the
88 a host automates stay the list and the plugin keeps its own map.

The block reads the message and records the value; the write lands on the message thread, in
`handleAsyncUpdate()`, because `setValueNotifyingHost()` is not for the audio thread. A CC
that arrives while a learn waits binds that CC instead of moving anything, so the first CC
teaches and the next one plays. `ProgramCheck` arms A's delay, sends CC 21 and finds the
parameter at its top, sends CC 22 and finds B's delay where it was, saves and reopens the
state to find the map, and clears it. The window's press is measured too: a right press on a
dial waits for a CC, and the same press takes a CC away. Dropping the write from the update
fails `the CC moves the parameter it was taught` and nothing else.

`HostCheck` pins the host's side: the wrapper answers `acceptsMidi()`, and the state a host
saves and returns keeps the map, decoded out of the wrapper's own base64 element. The CC's
movement is measured on the processor, through the `processBlock()` call a host drives; a
hosted instance cannot be taught a CC without an editor, so the row above says which check
holds which half.

4.3 is done. The first LFO's rate can be a division of the tempo instead of a frequency in
hertz. A list beside the tap offers Rate and six note values; Rate leaves the Hz control in
charge, so a patch that never picks a division modulates exactly as it did. The division is
one pair control, not one per end, and a preset does not carry it: like the tap tempo, it
says how long a quarter note is rather than what the patch sounds like.

The engine reads the division once per chunk and resolves one cycle against `TapTempoBpm`,
the value the adapter keeps at the tempo in force, so a tempo change moves the modulation the
way it moves the echoes. `ProgramCheck` measures both: 1/4 at 120 bpm is 2 Hz, 1/4 at 90 bpm
is 1.5 Hz, 1/8 at 120 bpm is 4 Hz, and Rate hands the LFO back to its Hz control at 7 Hz. It
then measures the sound: a matrix cell routes the LFO into the wet level, and over two
seconds the output's level rises four times at 1/4 and once at 2 bars, which is the rate a
room hears. Switching the division branch off leaves all four rate facts at 0.5 Hz and the
level rising once, so the check measures the tempo path and not a constant.

`HostCheck` pins the host's side: the wrapper's list holds one LFO Division, its default
reads `Rate`, and a value set from the host reads back as `1/4`. The count the host sees is
89, one more than before, and `ParameterIds.txt` gains the id. LFO 2 keeps its Hz control;
a second box would be a second row.

The new id is not owned by the morph, so the ceiling patch had to decide its end: it keeps
`Rate`, because the top of 20 Hz is the LFO's expensive setting and two bars is the slowest.
`StressTest` now drives 33 parameters, and the core suite passes.

4.2 is done too. A program change that arrives with the host's MIDI input selects the row
it names, on any channel; a number past the last row is ignored rather than folded onto a
neighbour. The block records the number, because selecting a row writes that row's values
into parameters, and the message thread does that writing. The row still arrives over the
morph Duration (3.2), so a change is a glide rather than a step.

`ProgramCheck` sends a program change into a block and finds the row's own delay value, then
sends 100 and finds the selection unmoved. `HostCheck` sends one through the host's input
and compares the hosted A delay with what the host itself gets from row 1: 0.00 -> 120.00
ms, the row's value rather than the one the pair held. Turning the branch off fails both
facts and the host's `prog` token. The host's own program index stays the host's: a VST3
host does not read the plugin's index back, so the row is proved by the values it plays.

## Phase 5 progress

5.2 is done. A host that asks the plug-in to draw bigger gets it: `setScaleFactor()` stops a
request at 100 and 150 percent, and the base class's one transform draws the whole surface at
that factor. The design does not move, because the layout is still the 620 x 768 it is
written in: the tallest page ends inside 768 at every scale, and a cell is its own rectangle
times the factor rather than a re-laid-out one. `ProgramCheck` reads what the window draws -
`scale: 100% 620x768, 125% 775x960, 150% 930x1152; 200% asks 1.50, 25% asks 1.00` - and holds
three cells, a panel dial, the preset name and Undo, to their own rectangles at each scale.
A clamp that let 200 percent through failed exactly the last of those lines and printed `200%
asks 2.00, 25% asks 0.25`, and nothing else in the run changed.

5.1 is done, and the audit it asked for is `docs/Keyboard-Access.md`: the keys were K1 to K9,
and the names, the focus order and the ring landed with them. What this slice adds is the
floor the audit left open - the window's words are read, not only reached.

`ProgramCheck` draws each of the four surfaces offscreen and reads every word it finds: the
colour from the component that carries it, and the surface from the colour that fills most of
that word's own rectangle. The bar is 4.5:1, WCAG's for normal text. The first run read 427
words and found seven below it - the keyboard's line, the matrix page's and the sequencer
page's hints and the pair's module figure - at 4.39:1, all in JUCE's plain grey on the
window's own bed. They are one named shade now, `kSecondaryText`, and the lowest word reads
6.15:1. Putting the grey back fails that one line and nothing else.

The count is pinned as well - 427 when the floor landed, 432 once the four snapshot buttons
and their word were added, 434 with the output trim's - so the row's number cannot drift: a
word that appears or disappears fails the line and has to be looked at, the same as one that
falls below the floor.

5.3 is done, on the meter. A tail is how long an echo line's repeats take to fall 60 dB: its
delay times `ln(0.001)/ln|feedback|`. The pair is heard as the line that rings last, so the
window draws the longest of the four, and a bar of 10 s fills the strip; a feedback of 0
leaves the single echo the line plays and a delay of 0 leaves nothing. The strip is under the
two channel bars - 6 px of the meter's 22, so the title row keeps its 24 px and the channels
keep 5 each - and the reading in seconds is the tooltip's, not a drawn word, so the count of
words above does not move with it.

`ProgramCheck` writes both ends' two lines and reads what the window would draw: `tail: 120 ms
at 0.50 draws 1.20 s (15 px), 240 ms draws 2.39 s (29 px), 0.90 draws 7.87 s (96 px), 0.00
draws 0.12 s (1 px)`. Twice the delay draws twice the tail, and a feedback of 0.9 rings more
than six times as long as 0.5; the bar spans the channels' width, so the difference is a
length and not a number in a line. Returning a line's delay without its feedback fails that
one check, `the drawn tail follows the delay and the feedback`, and `progbox` with it, and
nothing else in the run changes.

5.4 is done, as a list. The sixteen steps were already there; the window had no names for
them. Each push now carries the name of the control or the press that made it - `Delay A` for
a rotary, `Routing A` for a cell, `Module set B` for a toggle, `Copy A to B`, `Swap ends`,
`Capture blend`, `Load preset` for a document, `Scramble`, `Snapshot C` - and the history
reads oldest first: `ProgramCheck` prints `undo: 3 steps - Delay A, Delay B, Curve`.

A press on any line puts that step back, not only the newest, and the step and the ones after
it go: those edits were made to a pair the restored one replaces. The check restores the
middle step of three and finds the 200 ms delay the pair held before it and none of the 600 ms
the step after it wrote, with one line left in the list. A right press on **Undo** opens the
same list over the button, newest first, and a press on a line is the restore. A windowless
check cannot click a line, but it can see the menu: the press goes through the same listener
a mouse uses, and the menu is a temporary component on the desktop. The count reads `undo
menu: 0 desktop components before the press, 5 after`, and back to 0 once the menu is
dismissed. The check also reads the lines the menu is built from - `undo list: Morph
Position` - and takes the first one, which puts the dial back and leaves the list empty. A
restore that took the newest step whatever line was pressed failed exactly the three restore
lines, and removing the press's branch failed exactly `a right press on Undo opens the
history`.

## Phase 6 progress

6.1 is done. The plugin declares a second input bus, named `Sidechain`, and it starts off, so a
host that never plugs a key in sees the surface it had before. A host that switches it on hands
its audio over beside the main input's channels: the key runs the duck's own follower, and the
louder of the key and the plugin's own input is what lowers the wet. The depth is the same
control either way, so a keyed patch ducks where the key plays, and an unkeyed one ducks on its
own input as it always did. The key is read for its level alone, so it never reaches the output.

`HostCheck` loads one instance, finds the bus under its name while it is switched off, switches
it on, and plays the same second and a half three times. The patch is a 200 ms tone at A with
one 1000 ms echo, so the repeat arrives after the input's own duck has let go, and the key's
tone covers that repeat. It prints `key: bus on; wet 2159.984340 with no key, 2159.984340 with
the key and duck 0, 0.000000 with the key and duck 1`. The first two are the same repeat to the
last sample, which is what says the key does not reach the output; the third is gone, and the
only other change in that render is the key's own presence. Turning the key's branch off leaves
the third at the input's own 1912.602423 and fails that line and the `key` token, and nothing
else in the run changes.

The key is a bus a host must fill, and the wrapper reads every enabled bus's channels out of the
one buffer a host passes. A check that passes the main bus alone therefore switches only the
main bus on: `MorphFXChecks::enableMainBuses` is that call, and `ParamCheck`, `RenderCheck` and
`HostCheck`'s own instances take it. Nothing they measure moved - the duck still reads
`0.264660 -> 0.000000 while playing` - and the plugin's own render pin is unchanged at
`39.303238` and `89.134972`.

6.2 is done. `OutputTrim` (57) is the pair's output level, in decibels, and it sits after the
dry/wet rather than inside an end's return: -24 to 24 dB, 0 dB at the default, so an untrimmed
patch is bit-identical and the same knob brings a quiet patch up. The host reaches it as one
id, like the duck, and the window draws it beside the duck on the Modern page, so the row
that holds the two filter choosers now holds the pair's two knobs. Its table entry is None for
interpolation: a morph publishes every interpolated value from its two ends, and a level the
session sets is not a value either end carries - with Linear it read back the ends' 0 dB and
the knob did nothing.

`HostCheck` renders the same patch four times, at 0 dB and at -12 dB with the two ends 9 dB
apart: `output trim: 12.00 dB down at -12, ends 3.36 -> 3.36 dB apart`. Skipping the multiply
fails that one line and the `outtrim` token, and nothing else. `ProgramCheck` reads the knob
on the Modern page and holds the window's word count: `contrast: 434 words`,
up from 432, with the knob's label and its value the two new ones. The parameter list is 92
ids, and `ParameterIds.txt` grew by `1698  Output Trim` beside the duck's line.

That same marker is what the randomizer skips, so a patch it draws leaves the level alone:
the generated patch is a patch, and a level the session set is not part of one.

Effect and monitor levels are the session's rather than the patch's, so a preset does not
carry the output trim: a document still describes what the patch sounds like at unity, and a
project saves the level it was monitored at.

6.3 is done. `Position` is the matrix's ninth destination, and a cell aimed there moves the
morph itself: the engine adds the cell's share of the axis to the target it reads, so an LFO
row sweeps the pair from one end to the other and the follower row can push it while a part
plays. The pair's own Position keeps its value - the move is the modulation's and is not
written back - so a host, a meter and a saved project still read the axis the player set. The
envelope's own chooser names it too, so the panel reaches the destination without the matrix
page.

`HostCheck` builds a processor, plays one patch twice with the cell at 100 and at 0, and puts
one impulse where the LFO is at +1 and one where it is at -1. Path A's delay is 100 ms and path
B's 550 ms, so each end's echo lands in its own window. The cell's run prints `position: cell
100 peak 0.000000/0.027480, trough 0.032640/0.000000; cell 0 peak 0.032640/0.000000, trough
0.032640/0.000000`: the peak window hears only path B and the trough window only path A, and
with the cell at 0 both windows hear path A. Without the engine's move, the cell's run reads
path A in both windows, that line fails, and nothing else in the run changes.

The routing page grew a column by itself, and the contrast pin moves from 434 to 442 words:
the two new labels and the six new cells' values add eight. The preset reader's refusal case
for a cell past the last destination now takes its number from the grid, so it aims past the
ninth column rather than at a remembered eight.

## Phase 7: after this plan

| Slice | Change | Proven by | Size |
| --- | --- | --- | --- |
| 7.1 | The wet return's tone tilt | HostCheck: a steady 1 kHz tone falls 2.81 dB and a steady 8 kHz tone rises 4.22 dB through a fully wet patch with the control at 1, and the same patch at Mix 0 reads 0.000 dB for both; ProgramCheck: the knob sits on the Modern page beside the duck and the trim, writes and shows the parameter, and the contrast check holds 444 words; PresetCheck: the tilt round trips through a document and the version before it loads flat | S |

7.1 is done. `WetTilt` (58) is the wet return's tone tilt: -1 is dark and 1 is bright, and 0 -
the default - is flat, so an untouched patch renders exactly as it did. The control sits after
the end's trim and before the dry/wet mix, so it shapes both ends, the tap and the room, and
never the dry input. One one-pole splits the return at 3 kHz and moves the two bands by 6 dB
in opposite directions at full travel. Its table entry is None like the duck's and the trim's:
the tilt is the pair's, and a morph must not publish an end's copy over it.

`HostCheck` plays a steady tone through one fully wet 60 ms line at 0.4 feedback, at 1 kHz and
at 8 kHz, with the control flat and fully bright: `wet tilt: 1 kHz -2.81 dB, 8 kHz 4.22 dB,
dry 0.000/0.000 dB`. With the engine's branch removed both readings are 0.00 dB and the `tilt`
token fails; nothing else in the run moves. The same patch at Mix 0 reads 0.000 dB for either
tone, because the dry never passes the tilt. `ProgramCheck` reads the knob on the Modern page
beside the duck and the output trim, and the window's word count moves from 442 to 444 - the
knob's label and its value. The parameter list is 93 ids, `ParameterIds.txt` grew by
`1699  Wet Tilt`, and the render pin `cf6591b260cd19ed` is still bit-identical: at 0 the branch
is skipped.

The tilt is the pair's, not the session's. A project saves it, and from preset schema version
16 a document does too, so a saved patch keeps its tone. `PresetCheck` proves it: a pair at
0.6 writes `wetTilt` 0.6, a pair set flat reads it back from the document, a document from the
version before the field loads at 0, one without the field is refused by name, and a one-end
document carries none and leaves the pair's tilt alone. The output trim beside it stays the
session's, because the level a session monitors at is not the sound.

## After this plan

Every slice above is done except 1.3, which waits on the Apple certificate and the six secrets
`docs/Mac-Signing.md` names. The wet tilt was the first slice taken from
`docs/Feature-Brainstorm.md` after this plan closed, and 7.1 is what it became. The next three
are ranked in `docs/Feature-Plan-0.4.md`; that file holds the reasons and the proofs.

The cheapest candidate on that list was measured instead of built. Item 9 asks for a crossfade
on the freeze latch, because a latch read as a switch is expected to click. `HostCheck` renders
a 100 ms line at 0.5 feedback, closes the latch and opens it again, and reads the largest
sample-to-sample step either side of each move: `freeze latch: step 0.000433 -> 0.000216 on,
0.000216 -> 0.000216 off`. The latch moves the output less than the decay it stops, so a
crossfade would add a control that hides nothing, and item 9 is dropped. The line is pinned in
the same check now, so a click added later fails it.

## How a slice lands

1. A measurement that fails today, in an existing check where one fits, or a new console target
   where none does.
2. The change, with the guide and the plan updated in the same commit.
3. The pinned numbers that move: `ParameterIds.txt` for a new id, the preset schema for a new
   field, the goldens for a new reading.
4. `checks.yml` green, with the benchmark's table in the log.
