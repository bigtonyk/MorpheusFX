# Lexicon Vortex preset data — agent handoff

## Files
- `vortex-factory-presets-provisional.json` — 32 entries (16 A/B pairs), 16 parameter values
  each.
- This document explains how the agent must treat and integrate the data.

## Critical accuracy warning
The numeric values in the JSON are **speculative prototype seeds**. They are not read from the
Vortex, not extracted from ROM, and not verified factory settings. They exist to let DSP and
preset-loading work proceed while hardware capture is pending.

Do not label these as "original factory values", "factory dump", or "authentic Lexicon
settings". Keep `dataStatus`, `confidence`, and `factoryAuthenticity` metadata intact in the
application or build pipeline.

## Confirmed structure
The Vortex has 16 named factory preset positions, each with A and B versions: 32 permanent
factory effects total. Each effect exposes the same 16 front-panel parameters. The displayed
parameter range is 1–64.

Preset order and names:
1. Reflexion
2. Atmosphere
3. Orbits
4. Centrifuge
5. Aerosol
6. Mosaic
7. Maze
8. Duo
9. Deja Vu
10. Choir
11. Shimmer
12. Sweep
13. Shadow
14. Cycloid
15. Bleen
16. Fractal

Parameter order:
1. Echo 1
2. Echo 2
3. Envelope
4. Morph A/B
5. Echo FX Level
6. Mod FX Level
7. Output
8. Mix
9. Feedback 1
10. Feedback 2
11. Rate 1
12. Depth 1
13. Resonance 1
14. Rate 2
15. Depth 2
16. Resonance 2

## Implementation requirements
1. Load all 32 entries as the initial VST factory-preset bank.
2. Preserve preset number, A/B bank, name, parameter order, and description.
3. Keep A/B as two distinct parameter snapshots. The plugin should morph between the two
   snapshots using the DSP architecture; do not assume the `Morph A/B` parameter is itself the
   global morph control unless the DSP design and manual establish that.
4. Treat each parameter value as an integer in the inclusive range 1–64.
5. Do not assume the numeric midpoint (32 or 33) means 50% or that all parameters scale
   linearly. Parameter-specific scaling/units must be implemented separately and verified.
6. Do not infer delay time in milliseconds directly from `Echo 1`/`Echo 2`. The Vortex
   synchronizes echo rhythms to tap tempo; determine the exact mapping from the operation
   manual and/or hardware.
7. Make the preset data replaceable without recompiling DSP code. Prefer a versioned JSON
   resource parsed at startup.
8. Keep data provenance per preset. When hardware values are captured, change that preset's
   `dataStatus` to `hardware_verified`, set `confidence` to `high`, and document capture
   date/unit/firmware if known.
9. Provide a debug/export facility so a developer can inspect the 16 raw values for the
   selected preset.
10. Avoid silently normalizing, clamping, or remapping values beyond enforcing the documented
    1–64 storage range.

## Hardware verification workflow
The Vortex has no MIDI interface documented in the service manual; its rear panel lists A/B
relay, footswitches, footpedal, power, outputs and inputs. Therefore plan for manual capture
unless later hardware investigation finds another supported data path.

For each preset:
- Select preset number 1–16.
- Select A or B.
- For each of the 16 parameters, turn/select the PARAMETER control and record the VALUE display.
- Capture all 16 values exactly as displayed.
- Compare with this JSON and replace provisional values.
- Verify audio at consistent input level, output level, sample rate, and wet/dry routing.

The physical unit's permanent presets are the source of truth. The user-register bank is not
required for this dataset.

## Known manual facts useful to DSP/preset handling
- MIX is stored with each effect.
- The service manual says some effects are intended to be 100% wet, explicitly including
  Orbits, Centrifuge, and Mosaic.
- The service manual's processing-path table shows different A/B routing for some presets
  (notably Mosaic, Maze, Duo, Choir, Shadow, and Bleen). Do not force every preset pair to
  share one topology.
- The available documentation describes Bleen A as envelope detune and Bleen B as
  ring-modulated echo feedback; treat this as a useful qualitative distinction, not a complete
  parameter recipe.

## Sources
- Lexicon Vortex Service Manual: https://www.polynominal.com/sample-packs/lexicon-vortex/lexicon-vortex-service-manual.pdf
- Lexicon Vortex Basic Operation / Quick Start Guide: https://www.scribd.com/document/260517591/Lexicon-Vortex-Basic-Operation-Quick-Start-Guide
- Lexicon official Vortex downloads: https://lexiconpro.com/en-US/support_downloads/products/vortex

## Agent task
Integrate this JSON as a provisional factory preset bank. Do not invent additional preset
values or claim authenticity. Keep the data schema extensible so that measured values can
replace estimates later without changing the DSP implementation. If any parameter mapping or
A/B behavior is ambiguous, inspect the existing project code and document the assumption
rather than silently guessing.
