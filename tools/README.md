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

## `make_release.py`

Builds everything a release publishes from one tag: the source archive, the Windows zip, the
source offer and the notes with both checksums. `.github/workflows/release.yml` runs it after
the Release build, so the published files cannot name different commits.

```
python tools/make_release.py --tag v0.1.0 \
    --artefacts build/adapter/MorphFX_artefacts/Release --out build/dist
```

It reads the commit from the tag and stops if the checkout is anything else, so the binaries
it packages have to be the tag's. The archive is `git archive` of the tag, the offer names
that commit and the archive's digest, and the zip's metadata is fixed from the tag's date:
the same tag and binaries give the same bytes, and the notes' hashes are the assets' own.
