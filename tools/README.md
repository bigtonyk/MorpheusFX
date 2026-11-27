# tools

## `make_preset_candidates.py`

Rewrites `docs/Phase-3-Preset-Candidates.csv` from
`docs/vortex-preset-agent-handoff/vortex-factory-presets-provisional.json`. Standard library only,
no install step.

```
python tools/make_preset_candidates.py
```

It writes the sheet's rows and columns in the sheet's order plus a `source` column, and stops
before writing if a sheet column is missing from the JSON, a value falls outside 1-64, a row's
field count disagrees with the header, the sheet does not hold 1A-16A and 1B-16B exactly once,
or a row's label disagrees with its side or pair column. The output is deterministic: running it
twice changes nothing.
