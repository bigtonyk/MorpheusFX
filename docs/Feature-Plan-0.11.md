# Feature plan 0.11: tone curve display (item 36)

Written 2026-12-17, after `docs/Feature-Plan-0.10.md` closed. `docs/Feature-Brainstorm.md`
row 36 is the one item this plan takes; rows 30, 32 and 35 stay `new`, and row 38 stays
`deferred`. Row 36 is the smallest open item: a drawing rather than a sound or a host
surface, with no new parameter id and no change to the render pin.

## Where the plugin is

The plugin holds 106 host parameters, 32 register slots, 18 factory programs, a 21-version
preset document and a `.mfxb` bank file, with both a VST3 and a standalone. The Modern page
already holds each end's filter type, cutoff and resonance, and the pair's wet tilt. The
render pin is `cf6591b260cd19ed`.

## The idea, stated as a display

The **tone curve** is a strip at the foot of the Modern page that shows the tone the two ends
shape. It draws two curves over the same plot:

- end A's filter response with the pair's wet tilt added, in blue;
- end B's filter response with the same tilt added, in orange.

The plot runs from 20 Hz to 20 kHz across, on a logarithmic frequency axis, and from -24 dB
to +24 dB up and down. A line marks 0 dB and one marks each 12 dB step. The strip draws curves
and grid lines only; it paints no words and has no control inside it.

The curve reads the same host parameters the Modern controls write: each end's `FilterCutoffHz`,
`FilterResonance` and `FilterType`, and the pair's `WetTilt`. The editor's 10 Hz poll redraws
it, so a hand edit, a host automation lane, a program load, a preset load, a copy, a swap and
an undo all move the drawing.

## The response law

The drawing uses the engine's own laws, not a sketch of them:

- **Filter.** `MorphFX::filterMagnitudeDb(cutoff, resonance, type, frequency, sampleRate)`
  evaluates the same RBJ biquad coefficients the engine runs and returns the magnitude in
  decibels. `Filter::magnitudeDbAt()` calls the same helper through `Filter`'s current
  coefficients, so the member and the free function agree.
- **Wet tilt.** The engine splits the wet return with a one-pole low-pass at
  `CoreEngine::kWetTiltPivotHz` (3 kHz) and moves the low band by `-tilt * 6 dB` and the high
  band by `+tilt * 6 dB`. `MorphFX::wetTiltMagnitudeDb(tilt, frequency, sampleRate)` evaluates
  that complex response in decibels; 0 is exactly flat. The two constants moved to
  `CoreEngine.h` so the engine and the display share them.
- **Combined.** The drawn gain at a frequency is the filter's dB plus the tilt's dB. The
  display lays the responses out at the rate the processor reports, or 44.1 kHz before the
  first prepare.

## The panel

The Modern page had 4 px spare below the pair figure. The two ends' memory figures now share
one 16 px line - A on the left half, B on the right half, each starting with its end's letter
- which reclaims 22 px without shortening either figure to a size its text does not fit (each
reads 220 px of its 294 px half). The **tone curve** is an 18 px strip 2 px below the pair
figure. The spare below the pair figure moves from 4 px to 26 px, and the curve's bottom at
746 leaves 4 px above the keyboard's line.

No new control is focusable, so the Modern tab walk stays at 47 of 47 controls. No new label
or button is drawn, so the contrast run's pinned word count stays at 500. The window stays
620x768.

## Storage and downstream facts

- **Parameters:** unchanged at 106 host parameters. No id is added and no range moves.
- **Preset and bank:** unchanged. No schema version or bank change.
- **Programs, matrix, module sets:** unchanged.
- **Engine memory and render:** unchanged. The display reads parameters and allocates no
  engine memory; the reference render stays `cf6591b260cd19ed`.
- **New core helpers:** the filter magnitude and wet tilt magnitude functions are pure
  arithmetic with no allocation and no state.

## Slice

| Slice | Change | Proven by | Size |
| --- | --- | --- | --- |
| 15.1 | Tone curve display on the Modern page, with shared filter and tilt response laws | DelayTest: the response helpers follow the filter type, cutoff and tilt; ProgramCheck: the strip sits inside the Modern page, the curves follow cutoff, type and tilt, A draws below B when A is darker, and the strip paints no words; RenderCheck: golden unchanged | S |

### 15.1 checks

- `DelayTest`: `filterMagnitudeDb` keeps 200 Hz over 8 kHz for a 1 kHz low-pass, reverses it
  for a high-pass, peaks at the centre of a band-pass, and agrees with `Filter::magnitudeDbAt`;
  `wetTiltMagnitudeDb` is exactly 0/0 dB at flat, lifts 8 kHz over 1 kHz at +1 and mirrors it
  at -1. The parameter count stays 68 and every existing DelayTest line is unchanged.
- `ProgramCheck`: the Modern page carries a `toneCurve` component with no child controls and no
  keyboard focus. Writing cutoff, resonance and filter type through the host parameters moves
  the curve's dB reading at 200 Hz and 8 kHz; changing A's type to high-pass swaps A's sides;
  an open filter at tilt 0 reads flat, tilt +1 lifts 8 kHz over 1 kHz, and tilt -1 mirrors it.
  An offscreen paint of the strip puts A's blue curve below B's orange curve at about 3.6 kHz
  when A is the darker filter, and the drawing has no bright neutral word pixels. The curve
  is an 18 px strip 2 px under the pair figure inside the page. The two end figures share one
  line, each names its end and fits its half (220 px of 294 px), and the existing layout facts
  stay: 500 drawn words, 47 of 47 Modern controls in the tab walk, 4 px between the curve and
  the key line.
- `RenderCheck`, `PresetCheck`, `RegisterCheck`, `StandaloneCheck`, `VersionCheck`,
  `HostCheck` and `ParamCheck`: unchanged results, including the `cf6591b260cd19ed`
  reference and 106 host parameters.

## Doc updates

- `docs/Feature-Brainstorm.md`: row 36 becomes `done 15.1`, with rows 30, 32 and 35 still
  `new` and row 38 `deferred`; update the 2026-12-17 note and the closing paragraph.
- `docs/User-Guide.md`: describe the tone curve in the Modern page section and mention it in
  the wet tilt text; the two ends' memory figures now share one line.
- `docs/Feature-Plan.md`: name the tone curve display in the current-tree paragraph.
- `docs/Feature-Plan-0.10.md`: note that row 36 is done as 15.1.
- `docs/Feature-Plan-0.11.md`: this plan and its progress section.

## Risks and refusals

- **No new sound or parameter:** the display shows existing filter and tilt laws; it does not
  add a filter or change either end's sound.
- **Nyquist and sample rate:** the biquad response depends on the sample rate, so the drawing
  uses the rate the processor reports; before the first prepare it uses 44.1 kHz.
- **No text:** the strip has no labels and draws no words, so the window's pinned word count
  and contrast floor are untouched. The guide states the colour and axis conventions.
- **Display only:** the strip takes no press and no key, so keyboard reachability and focus
  order do not change.

## Not in this plan

Rows 30 and 35 of `docs/Feature-Brainstorm.md` stay `new` and unbuilt; row 32 (echo rhythm
pattern) is done as 16.1 in `docs/Feature-Plan-0.12.md`. Row 38 (CLAP build) stays deferred,
and signing and the DAW render follow-up keep their existing status.

## Progress

### 15.1 - tone curve display

Done on 2026-12-17.

- **Core:** `Filter` gains `magnitudeDbAt()` and its coefficient code is shared with the new
  `MorphFX::filterMagnitudeDb()`. `CoreEngine` exposes `kWetTiltPivotHz`,
  `kWetTiltRangeDb` and the new `MorphFX::wetTiltMagnitudeDb()`.
- **Adapter:** `PluginEditor::ToneCurve` draws both ends' combined filter and tilt response
  with no words and no controls. The Modern page's two module figures share one line, freeing
  22 px for an 18 px strip 2 px under the pair figure. No host parameter, preset schema, bank
  or bank slot changed.
- **Measured:** `DelayTest` reads `filter response: low-pass 200 Hz 0.169546 dB against
  8 kHz -37.7408 dB; high-pass -27.813 against 0.0556038 dB; member and free law agree
  (1.39827 dB)` and `tilt response: flat 0.00/0.00 dB, bright -2.80804/4.21571 dB at 1 kHz
  and 8 kHz, dark 5.60726/-0.152769 dB`. `ProgramCheck` reads `tone curve: A 200 Hz 0.90 dB,
  A 8 kHz -54.07 dB, B 8 kHz -4.68 dB; tilt +1 1 kHz -2.87 dB, 8 kHz 4.11 dB`,
  `tone curve pixels: A row 79.0, B row 39.0 at x 299, neutral 1`,
  `modern page: 26 px below the pair figure, content 562 px tall`,
  `module figures: A 220.0/294 px, B 220.0/294 px`,
  `key line: top 750, lowest control toneCurve at 746, daylight 4`,
  `contrast: 500 words on four surfaces, lowest 5.92:1 (Classic effectOn "Effect")` and
  `tab walk on Modern: 47 of 47 controls`. `HostCheck` reads `parameters: 106 (expected 106)`
  and `RESULT ... tapeStop=ok ... echo=ok echochange=ok`. `ParamCheck` reads
  `ids 106 compared with ParameterIds.txt`. `RenderCheck` reads `reference:
  cf6591b260cd19ed bit-identical`. `PresetCheck` reads `preset=ok`, `RegisterCheck` reads
  `RESULT registers=ok audio=ok bank=ok`, `StandaloneCheck` reads `RESULT state=ok
  processed=ok latency=ok compare=ok setup=ok wiring=ok recorder=ok`, and `VersionCheck`
  reads `RESULT golden=ok projects=ok bundle=ok tag=skipped`.
