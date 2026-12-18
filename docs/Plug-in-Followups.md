# Plug-in follow-ups

Written 2026-12-03, after `v0.1.0` was published and the release moved to CI. This is the work
the plugin itself needs, ranked by what a player notices first. Each entry says what is wrong
now, what the change is, and what it costs. Status is honest: only what a check or a build
confirmed counts as done.

Re-read 2026-12-08, before `v0.2.0`: items 7 and 8 shipped after this was written, item 5's
per-end preview shipped without the row being told, item 11's B end needed a second repair,
and item 10 was closed by decision rather than by a build. All four are recorded below, so
the ranking points only at what is still open.

Re-read 2026-12-15: item 9 is done as K1-K9 of `docs/Keyboard-Access.md`, and item 10's gate is
closed while a DAW project render and the editor inside a host stay open.

Re-read 2026-12-18, after `v0.4.1`: item 10 is done as slice 7.2, with the DAW project render
and the hosted-editor check in both CI workflows. Item 1 is the only open item: its rows are
seeded, and what remains is a listening check of each pair against the reference, recorded in
the sheet; it is not a code change.

## Ranking

| # | Item | Value | Effort | Status |
| --- | --- | --- | --- | --- |
| 1 | Fill the sixteen pair programs | high | data | open: listening check remains |
| 2 | Tracked parameter-driven check | high | small | done |
| 3 | Parameter identity in a host | high | small | done |
| 4 | Output meter and clip indicator | medium | small | done |
| 5 | Edit an end without moving Position | medium | medium | done |
| 6 | Fit a 1366x768 laptop | medium | small | done (6.2) |
| 7 | Preset browsing | medium | medium | done |
| 8 | Undo and A/B compare | medium | medium | done |
| 9 | Accessibility and keyboard control | medium | audit first | done (K1-K9) |
| 10 | A DAW render in the release gate | medium | licence/beta | done (slice 7.2) |
| 12 | Cover 44.1 and 96 kHz | high | medium | done |
| 13 | The LFO division never reaches the engine | high | small | done |

## 1. Fill the sixteen pair programs

The release notes said the provisional pairs "still carry neutral values, so they sound like
Init". Seventeen of eighteen programs were therefore near-identical in a host's program list,
which is the first thing anyone opening the plugin sees. The rows come from
`docs/vortex-preset-agent-handoff/vortex-factory-presets-provisional.json` through
`tools/make_preset_candidates.py`, and the sheet they produce is already 1A-16A and 1B-16B.

Done, in the only way the current data allows: each row is now named for its Vortex preset
(Reflexion to Fractal) and holds that preset's A and B versions, filled through the same
`presetEffect()` transfer the register bank uses. The numbers are the sheet's name-derived
seeds, not readings, and `docs/User-Guide.md` says so. 1A's verified dry MIX stays with the
register slot: a program row made from it would pass the input unchanged at Position 0, so
`presetEffect()` gives a row the sheet's mix where a verified cell would silence that end.

Four settings per row are set from the name instead of the sheet (`kNamedSettings`): the two
echo times, the feedback pair through `feedbackGains()`, the LFO depth and the cutoff, with a
separate set for each end so the two versions of a preset differ and the morph has somewhere
to travel. That is where the sheet has nothing to give - its ECHO columns are unread, and its
feedback and cutoff cells are empty for most rows - so without it the sixteen were one broad
setting with sixteen names. They are interpretation: "Maze" and "Fractal" argue for long
self-similar tails and "Shadow" for a dark filter, while "Bleen" and "Cycloid" argue nothing
and their entries are middling on purpose. Pair 1's echo times are the values its divisions
resolve to at 65 bpm, because that row carries the tempo path and overwrites anything the
table says.

Open for accuracy: the dumps the values would come from have not been verified, so inventing
a finer setting would put fiction behind a name that claims to be a specific producer's sound.
The only remaining step is a listening check of each pair against the reference, recorded in
the sheet; this is not a code change.

### Why the bank's slots are not the program rows

A slot and a row can carry the same preset name and still differ, and that is deliberate. A
bank slot is the unit's own content: the sixteen panel cells the sheet states for that preset,
with a verified reading winning where one exists (1A's MIX 1 and ECHO 1 32, 10B's MIX 17), and
nothing invented on top. `registerIsProvisional` marks the seeded cells and the panel heading
says `provisional`. A program row is this build's working preset: the sheet's values, then the
four name-chosen settings, and 1A's dry MIX deliberately ignored because a row that passes the
input unchanged reads as a fault.

Unifying them would cost the bank its meaning and the rules its checks pin. 1A's ECHO 1 is a
reading of 32, which plays 28.8 ms at 65 bpm where the name layer says 115.38; 2A's seeded
echo must not reach a slot at all; and the three sides whose source names a filter - Shadow B,
Cycloid A and B - play their RESONANCE cell as the cutoff, 386 Hz, which is the only place
D3's role is audible and would be replaced by a name value. `RegisterCheck` pins all three,
plus 1B's seeded feedback pair (20/6) and depths (22/32).

So the split stays: the bank is the data, the rows are the presets to play. The guide says so
where a player meets both.

## 2. Tracked parameter-driven check

`MorphFXHostCheck` loads the bundle and plays through it, but nothing in the tree asserts that
the host-facing controls reach the audio: Morph Position sweeping between its two ends, the
program list changing the pair, one end's filter or reverb changing the render. That evidence
existed only as an untracked harness in `build/paramcheck/`, so it died with the build folder
and the release notes rested on a run nobody could repeat.

The change is `adapter/Tests/ParamCheck.cpp` plus a `MorphFXParamCheck` target, using the
shared helpers in `CheckSupport.h`. It renders a fresh instance per case, so no setting leaks
between cases, and it reports each measurement it compares against.

Done, and in the release workflow: against the Release bundle the check passes all five
conditions and prints `RESULT morph=ok programs=ok fills=ok reverb=ok audible=ok`, having
rendered all 18 programs with none silent. `-list` remains for reading what a host can
address, which is the evidence item 3 needs.

## 3. Parameter identity in a host

`MorphFXParamCheck -list` printed `id=-` for all 66 parameters, which reads as a plugin
publishing no ids. It does not: that line asked whether each parameter is a
`juce::AudioProcessorParameterWithID` - the type a plugin's own parameters are - and a hosted
plugin's parameters are `juce::HostedAudioProcessorParameter` instead
(`juce_VST3PluginFormat.cpp`), so that cast fails for all 66 whatever the plugin publishes. The
ids are there, on `HostedAudioProcessorParameter::getParameterID()`. The `-list` diagnostic was
the only thing wrong.

What a host actually receives is a number, and that part is JUCE's doing and VST3's, not a
defect to fix: VST3's `ParamID` is a 32-bit integer, so JUCE maps each JUCE parameter id through
`VST3ClientExtensions::convertJuceParameterId`, which is `String::hashCode()` masked to 31 bits
(`juce_VST3ClientExtensions.cpp`, the plugin side selects it in
`juce_audio_plugin_client_VST3.cpp` unless `JUCE_FORCE_USE_LEGACY_PARAM_IDS` is set). The
project's ids are already numeric strings - `parameterId()` returns `"0"` to `"63"`,
`programParameterId()` returns `"a0"` to `"b63"` - so a host sees the hash of `"17"` rather
than `"17"`, which is opaque but stable.

Stable is the property that matters, and it holds only while those id strings never change.
They are positional: the number is the `MorphFX::ParameterId` enum value and the side letter, so
inserting a parameter in the middle of the enum renumbers everything after it, silently
breaking every host automation lane. `docs/Preset-Schema.md` already treats the same strings as
a published contract (`<side><id>` keys, "ids are stable, names are not"), so the freeze is
already load-bearing in two places.

So there is nothing here worth changing before 1.0. Making the ids semantic (`"delay.a.time"`)
would cost a schema version, a migration for every existing `.mfxp` and saved session, and a
rewrite of the tests that address parameters by id - far more risk than the opacity is worth.
Both cheap pieces are in: `-list` prints the id the wrapper reports, and
`adapter/Tests/ParameterIds.txt` is a committed list of the 66 ids that every run of the check
compares against, so a renumber fails a build instead of a user's session. The list is compared,
not regenerated; its names are commentary, since a rename changes nothing a host recalls.

## 4. Output meter and clip indicator

The guide's first troubleshooting entry is "no sound", and the editor has no meter to tell a
player whether silence is the plugin or the routing. A peak meter with a clip hold answers it
in the window and makes gain staging possible without guesswork - which matters here, because
feedback-heavy delays are where overs build up unseen.

Built. The meter is a strip at the title row's right end, in `adapter/Source/PluginEditor.*`:
one bar per channel over -60 to 0 dBFS, the louder channel as a dBFS figure, and a CLIP lamp
that holds for two seconds after a sample reaches full scale (a click clears it). It reads the
peak `processBlock()` wrote, taken from the buffer the host is handed, so a refused prepare or
an empty path shows as an empty meter rather than a plausible one. Each bar keeps a running
maximum until the editor reads it, so a window between polls cannot lose an over, and the
reading is a display with nothing in the audio path depending on it.

## 5. Edit an end without moving Position

The morph row is the instrument, and it also made editing awkward: to shape the A end you set
Position to 0, edit, then set it to 1 for B. A per-end preview (hear this end while editing)
removed the step without adding a second control surface, and it shipped: **Hear A** and
**Hear B** latch one end into the audio path while Position keeps its value, pressing the
held one again returns to the pair, and starting a glide releases the latch so the two
cannot fight over what sounds. The latch is the host's **Preview** parameter (Off, A, B), so
automation and a restored project reach it, and `MorphFXHostCheck` reads it back as
`preview=ok`. The program list still writes both ends at once, which is what the preview was
careful about: it changes what sounds, not what is stored.

## 6. Fit a 1366x768 laptop

The window was 622x946 points at 1.5x on a 1500x1000 screen; 946 does not fit 768, and the
difference between "runs" and "usable" on a laptop is where a delay plugin often gets opened
first. Done in 6.2, and neither the collapsible morph row nor a zoom factor was needed: the
height came out of the cell every surface is built from, so every page kept its rows - the
figures and the two mutations are in `docs/Feature-Plan.md`'s Phase 6.

## 7. Preset browsing

Presets existed only as `.mfxp` files behind Import and Export, so every recall was a file
dialog. The strip under the program row is now a browser: the presets in `MorpheusFX Presets`
in the documents folder, the current name between two arrows that wrap at either end, and a
press on the name loads what it shows. A file it cannot read is not listed, a one-end preset
asks which end to write it to when it loads, as Import does, and Export starts in that folder,
so a preset written with its default name becomes a row.

Done, and measured: `MorphFXPresetCheck` lists the folder the browser opens and checks that
every row names the file the browser opens, with the one-end pairing pinned beside it. The
strip cost a row the window did not have until 6.2's 64 px cell, which is what paid for it.
Nothing here calls the folder a library yet: there is one folder, no search or tags, and a
preset saved outside it still opens with Import.

## 8. Undo and A/B compare

Neither existed: nothing undid a parameter move, and there was no way to compare an edit with
what you had, which for an instrument shaped by many small moves is the difference between
exploring and being careful. Undo now puts the pair back as it was before the last edit - both
ends' values, their routing and module sets, and Position, Curve and Curve Type with them -
one edit per turn of a rotary, drag on a cell, list choice or module switch, and per copy,
swap, capture, import, scramble and A/B swap, sixteen edits deep. A value a host wrote through
automation is not undone, because the plug-in never saw that edit start, and loading a project
clears the history. A/B stores the pair on the first press and swaps your edit against it on
the next, carrying Position and Curve with the pair so the stored sound returns where it was
stored; a swap can be undone like any other edit. `ProgramCheck` pins both paths, and the
history belongs to the instance rather than to the project or a preset.

## 9. Accessibility and keyboard control

Done as K1-K9 of `docs/Keyboard-Access.md`: every control takes keyboard focus, Tab and
Shift-Tab walk the surface in reading order, a 2 px ring shows the focused control, the arrows,
Shift+arrow, Page Up, Page Down, Home and End move a value, Alt+1 to Alt+5 show the five pages,
Return and space press a focused button, a digit opens a rotary's value box, and every control
answers a screen reader with a title and a description. The keys avoid the ones a host owns, and
the guide has a Keyboard section.

Pull request #6 merged the plan as `ef59e4d`. The Windows job passed in 11m 28s; the macOS job
passed in 13m 59s with 294 facts, 0 failures and `RESULT progbox=ok`. What these runs do not
prove: no hand has pressed Option with a digit on a Mac, no screen reader has read the window,
and the signing path still has no run with the secrets.

## 10. A DAW render in the release gate

The release notes' host evidence is a harness plus a manual REAPER session. The third-party
half of that gap closed without a DAW: `pluginval validate` runs in `checks.yml` on every push
and pull request (v1.0.4, pinned tag, level 5, `--skip-gui-tests`), so state restoration,
parameter automation, bus layouts and block sizes are now checked by a host this project does
not own. It downloads 2.4 MB and compiles nothing. What it cannot do is render a project and
compare the audio, which was the remaining half - and the half `v0.2.0` ships without.

The engine route was tried and dropped, and the measurements are here so nobody re-walks it.
Tracktion Engine was pinned at a commit (`a0d03c5`: the newest tag, `v3.2.0`, predates the
JUCE 8.0.9 audio-format-writer API and does not compile), patched in eight files and 183 lines
to build at all, and linked into a `MorphFXDawCheck` target that hosted the VST3 in an `Edit`
and rendered the render check's fixture offline at 48 kHz in 512-frame blocks through a hosted
stereo device. Its cost: 123 MB of engine source, 29 objects and 400 MB for that one target,
and about four more minutes on every CI run. What it proved: two renders were bit-identical,
so the engine's path is deterministic. What it did not: the engine's render never carried the
fixture. With 88 parameters set on the engine's plugin it measured peak 0.101461 and rms
0.016201 - equal to six decimals to a direct render of the untouched plugin, so the default
patch - while against this project's own harness it measured peak 0.151459 and rms 0.022472,
uncorrelated. Nothing in that said the plugin was right; it said Tracktion's graph and this
harness do not put the same audio through a plugin, which is not a statement a gate should
make. Even with the state reaching the graph it would have pinned Tracktion's render path, at
the price of a patch re-ported at every JUCE bump. It was removed on 2026-12-08: the fetch,
the patch and the target are gone, and the cache no longer knows the engine.

So the slot is now a decision about a render, not about an engine. REAPER's
`-renderproject project.rpp` renders a committed project and exits; the project format is text,
so the fixture travels with the repository, and the comparison is the WAV and level code
`CheckSupport.h` already has. The licence is $60 discounted while yearly gross revenue stays
under $20k and $225 above it, with a 60-day evaluation first, so the cost is a decision rather
than a build. The alternative is pluginval's acceptance testing, which renders a config's
state and input against a checked-in reference WAV and exits 1 on a mismatch: v2.0.0 carries
it, and 2.0.0 is still a beta. Slice 2.3 of the 0.3 plan took that route anyway on 2026-12-11
(`v2.0.0-beta3`), so the render half of this item is now closed: a host this project does not
own renders the render pin's own state and input and matches it bit for bit, and a mismatch
fails the gate. The beta is the known cost, and the plan records the lifted gate. A second
config (2.4) adds a Modern page with the reverb on and the second LFO moving, so the host's
evidence covers a sound the first config leaves out. A third (2.5) pins that patch at 44.1 kHz,
the rate most projects run at, and a fourth (2.6) at 96 kHz, since a reference from one rate
cannot check another. At that point a DAW rendering a project and the editor inside a host
were still open, since the gate skipped GUI tests; slice 7.2 closed both below.

**Decision, 2026-12-08: no DAW render in the `v0.2.0` gate.** The release ships on
pluginval's evidence: a host this project does not own loads the bundle, walks its programs
and state, automates its parameters, and exercises bus layouts and block sizes, while the
render check pins this build's own audio against a committed WAV. What was unproven at that
decision was a third-party graph rendering a project, and the editor inside a host, since the
gate skipped GUI tests; slice 7.2 closed both below. The REAPER-licence and pluginval-2.0.0
routes above stay recorded for whoever wants that proof; neither is needed to publish this
tag.

**Done, 2026-12-18 (slice 7.2).** Both remaining halves are now measured in
`checks.yml` (Debug, every push) and `release.yml` (Release). `adapter/Tests/daw/` holds a
REAPER 7.48 project with full MorphFX state and an item, its input, a REAPER reference WAV
and the portable `reaper.ini`. `RenderProject.ps1` downloads the pinned x64 installer (SHA-256
`a0f25382ba47f97f8de1159c0caf62cdc2ccf7265082172d32618428c510928e`), makes a fresh portable
install, scans the built VST3 and runs `reaper.exe -nosplash -newinst -renderproject`;
`MorphFXProjectCheck` checks the project names MorphFX, the shape, that the output differs
from the dry input, and that the samples match the reference within the render tolerance
(peak 1e-5, RMS 1e-6). On this tree the REAPER render is 144384 frames at 48 kHz stereo, peak
0.104849, rms 0.015768, with peak and RMS difference 0 against the reference; the dry input
as the render fails `processed` and `compare`. REAPER runs from the official installer in
60-day evaluation mode; no licence key is committed. That is a licensing choice if the
project later needs licensed use beyond evaluation, not an open code item.

`MorphFXHostedEditorCheck` loads the built VST3 through JUCE's host code and calls
`createEditor()` on the hosted instance; it reads the hosted name and 620x768 size. The
hosted VST3 view's controls live in the plugin's native window, not in the host's component
tree, so the control path is measured on a linked `PluginProcessor` and its `PluginEditor` -
the same code the bundle wraps - through the processor's host-facing parameter objects: a
host write moves the Morph Position slider, a slider write reaches the host parameter, and
selecting Slapback in the program box moves the host's A delay. It reads `hosted=ok editor=ok
controls=ok sync=ok program=ok`; malformed sizes or controls fail the corresponding tokens.

## 11. Orbits' B end was silent

Program 4 (Orbits) played nothing at its B end: `MorphFXHostCheck` measured that end's response
energy as exactly 0 while its A end measured 2.013 against the name-layer metric. The sheet
stated `Echo FX Level: 1` for 03B, the level law takes panel 1 to 0.0, and the end's mix is
fully wet, so the engine's morph (`output = levelA + (levelB - levelA) * morph`, with
`levelB = outB * echoLevel`) multiplied the whole echo path by zero. Nothing else was needed to
explain the silence, and no source stated a different level: the whole sheet is a provisional
estimate.

One value was not enough to repair the end. Writing a level back left it 300 times quieter than
its A end, because the same row's `Depth 2` panel value of 56 was a 568.7 ms modulation against
a 260 ms delay: the read pointer was pushed past the write position, clamped to one sample and
the echo collapsed into a comb. Measured at the B end, echo level by LFO 2 depth:

| echo level | 568.7 ms | 20 ms |
| --- | --- | --- |
| 1.0 | 0.000218 | 0.104253 |
| 0.111 | 0.000003 | 0.001287 |
| 0.0 | 0.000000 | 0.000000 |

`MorphFXHostCheck` failed such an end by name rather than letting it pass as "unchanged", since
`waveformDifference()` divides by its reference's energy and returns 0 for a silent one. It
printed `program ends silent: 1 end - Orbits B (mix 1.00, echo 0.00)` and `ends=FAILED`, and an
end zeroed in the harness was caught the same way. The first repair was in the sheet: `03B`'s
`Echo FX Level` moved from 1 to 8 and its `Depth 2` from 56 to 48, the two cells its own A end
states, and two more starved ends moved with it - Reflexion B at 18 and Choir B at 48.

That repair made the end non-zero, not audible. It measured 0.000109 rms: 18 dB below its own A
end, and lower than every other end in the bank, the quietest being Centrifuge B at 0.000259.
The difference metric cannot see that, because the sheet-only render it is compared with is
nearly dead too and the two therefore agree, and `sumSquares == 0` cannot either. `03B`'s
`Echo FX Level` is therefore 24 (0.365), and its `Depth 2` is 40 - a 46.0 ms modulation inside
the end's 260 ms line, where 48 was 161.7 ms - and the end now measures 0.000400 rms, above the
quietest end the factory has.

The check now holds every end to an absolute floor as well as to the difference bar: each of
the thirty-two ends must measure at least 0.0002 rms (-74 dBFS) of the impulse response, and
`program ends rms:` prints all thirty-two readings, so a quiet end is a named failure with a
reviewable number rather than only an exact zero. `BankValues.txt`, `Programs.txt` and
`NameLayer.txt` record the two changed cells and the moved layer metric; compared, never
regenerated, so this retune is a diff.

## 12. Cover 44.1 and 96 kHz

Every audio check measured at 48 kHz, and the engine sizes its delay lines, module memory and
LFO periods from the rate a host prepares it with, so 48 kHz alone said nothing about the two
rates most projects run at. `MorphFXHostCheck` now plays each of the 32 factory ends at three
rates - 48 kHz as the control, then 44.1 and 96 - in the same 512-frame blocks and the same
length in seconds, and holds each end to its own 48 kHz reading within a band of 0.30x to
1.60x. The band is that wide because the level one patch leaves per sample is not the same at
another rate: 0.97x to 1.33x at 44.1 kHz, 0.45x to 0.70x at 96. The control has to reproduce
the readings printed above it to 2%, or the sweep is measuring its own setup; the quietest end
has to stay Centrifuge B at every rate; and no end may read zero. Today the run prints control
1.000x, 44.1 0.97x to 1.33x, 96 0.45x to 0.70x, 0 silent, and `rates=ok`.

Level cannot say whether a delay line was sized for the rate: prepared at 48 kHz while the
host asks for 96, the ends read 0.71x to 0.73x, inside any band that accepts 0.45x to 0.70x.
Time can. A probe sets one end by hand - a 120 ms echo, no feedback or modulation, fully wet,
Position at A, through the same `prepareWetPatch()` the mix and tempo checks use - and times
the first echo at all three rates. It reads 120.00 ms at each. Prepared at the wrong rate the
same probe reads 60.00 ms at 96 kHz and 130.61 ms at 44.1, and `rates=FAILED`.

`MorphFXRenderCheck` renders its state and input at 44.1 and 96 kHz as well: each rate has to
process, two loads have to agree, latency has to be 0, and peak and rms have to stay within
25% of the 48 kHz render's (measured 0.88x to 1.05x). Its reference hash stays the 48 kHz one,
`cf6591b2`, so nothing about the published pin moves.

The per-sample level difference is recorded, not explained. Nothing here says a 96 kHz project
should be quieter per sample than a 48 kHz one; that is the next thing to measure.

## 13. The LFO division never reaches the engine

4.3's division is a host parameter, it names its choice (`Rate`, `1/4`, `2 bars`) and it reads
back, and the core resolves it against the tempo: `ProgramCheck` measures 2 Hz for 1/4 at 120
bpm on a bare engine. In the plugin the value never reached the engine. The acceptance config
of 2.9 measured it on 2026-12-11: with `LFO Division` set to Rate or to 2 bars, the tempo
patch's render and the render pin's own patch were both bit-identical to their references,
while setting the LFO depth to 0 moved the pin's render by 0.144092. So the modulation path
worked and the choice alone was lost.

The value was lost in the morph, not in the adapter's publish list.
`MorphController::publish()` writes every id whose interpolation policy is not `None`,
taking each value from the two ends' configurations. `LfoDivision` carried `Stepped`, so
every block wrote the pair's default 0 - Rate - over the host's choice, after
`publishAutomatedParameters()` had run. Its policy is `None` now, like the other
controller-owned ids, and the processor publishes it every block instead. A stderr trace of
the engine, run after the fix, reads `division=3 bpm=120 rate=2` for the 2.9 patch: 1/4 at
120 bpm is 2 Hz.

The fix landed on 2026-12-11 with the re-recorded 2.9 reference: 1/4 against Rate reads
`max abs diff 0.30803 ... sample 5892`, and 1/4 against 2 bars reads `max abs diff 0.290786
... sample 5819`. `StressTest` pins 32 driven parameters now, and `RandomTest` names the
division among the ids the controller owns.

The 2.9 playhead moved from 65 bpm to 120 bpm once the adapter knew the host tempo before
the first block. The tempo used to reach the engine a block late - the block handed it to
the message thread, which resolved the echoes and published the figure the engine plays at -
so with a division in the patch the first block ran at the fallback and the LFO started
there. A trace read 65 then 120 in one run and 120 from the first block in another, and ten
checks of one 120 bpm recording gave eight passes and two failures. `processBlock()` now
stores the playhead's figure in `m_blockBpm`, which `publishAutomatedParameters()` hands to
the engine, so the block about to render is already at the host's tempo. Ten checks in a row
at 120 bpm then read `max abs diff 0`; the binary before the change fails nine of ten runs
against the same reference at `max abs diff 0.233985`.

The echoes lagged one block too, and a repeat could hear it: a delay time is a host
parameter, and only the message thread may write one. `HostCheck` now renders the block
that reads a change, with no message pumped: a 120 bpm playhead over a row resolved at 65
put the repeat at 115.00 ms, the old tempo's 1/8, against the new tempo's 62.50 ms.
`processBlock()` resolves the row's divided lines in the block that hands the tempo over,
by the message thread's rule, and the host's parameter copy follows as before. The same
measurement reads 62.00 ms now, the same over three runs. A tap keeps its own tempo: the
figure resolved is the one the block handed over, not the playhead's.
