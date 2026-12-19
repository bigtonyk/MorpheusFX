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

## `make_tutorial_pdf.py`

Converts the tutorial Markdown files to PDF with the Python standard library only. No install
step is needed; the generated PDFs use the standard fonts every reader has.

```
python tools/make_tutorial_pdf.py --src docs/tutorials --out build/dist/tutorials
```

`README.md` becomes `Tutorials.pdf`; each numbered tutorial keeps its name and changes `.md`
to `.pdf`. `--combined PATH` also writes one PDF with the index and all nine lessons, plus a
contents page with links and PDF bookmarks for each tutorial; `tools/make_release.py` writes
this as `MorphFX-<version>-tutorials.pdf`, uploads it as a direct release asset and names its
SHA-256 in the notes.

`tools/make_release.py` also runs the individual conversion when it builds a package, and the
PDFs travel in the `Tutorials` folder of the Windows zip, the Windows installer, the macOS zip
and the macOS package. Tags that predate `docs/tutorials` skip the generation, so an older-tag
rebuild still works.

## `check_tutorials.py`

Checks that a release download or installed folder holds every tutorial PDF. The release
workflows run it against both zips, the expanded macOS package and the folders left by the
Windows and macOS installers.

```
python tools/check_tutorials.py --zip build/dist/MorphFX-0.4.0-windows-x64.zip
python tools/check_tutorials.py --dir build/dist/tutorials
python tools/check_tutorials.py --combined build/dist/MorphFX-0.4.0-tutorials.pdf
```

The expected names come from `docs/tutorials/*.md`. Each file must exist, be non-empty and
start with the PDF header. Missing, extra or damaged files fail the check. The `--combined`
check also verifies the xref table, page count and bookmarks of the combined tutorial PDF.

## `check_windows_deps.py`

Checks that Windows binaries import only Windows system DLLs, so the setup and the zip need no
VC++ Redistributable. The MSVC runtime is linked statically by `adapter/CMakeLists.txt`; this
reads each file's PE import table and fails when a file imports `MSVCP140`, `VCRUNTIME140`,
`CONCRT140`, `ucrtbase` or an `api-ms-win-crt-*` API set. Standard library only, no install
step.

```
python tools/check_windows_deps.py build/adapter/MorphFX_artefacts/Release/Standalone/MorphFX.exe
```

The Windows CI workflow runs it on the Debug VST3 and CLAP binaries, and the release workflow
runs it on the Release VST3, CLAP and standalone before packaging.

## `make_release.py`

Builds everything a release publishes from one tag: the source archive, the Windows zip with
the VST3 and CLAP plug-ins and the standalone, the tutorial PDFs and combined tutorial PDF,
the source offer, the summary README and the notes with the checksums. `.github/workflows/release.yml` runs it
after the Release build, so the published files cannot name different commits. The notes
name the Windows zip and installer, the macOS zip and package, the source archive and
`README.MD`.

The summary comes from `docs/release-page/README.MD`. It is written to
`build/dist/README.MD` and uploaded as a release asset, and its Markdown is also placed at
the top of `RELEASE-NOTES.md`, so the release page shows the summary and offers the file
itself. Documentation links in the summary that point to `/blob/master/` are rewritten to
point to the release tag, so an older release page opens its own user guide and tutorials.
Tags that predate `docs/release-page/README.MD` use a short built-in summary, and
`--from-assets` omits the `README.MD` row when the release has no `README.MD` asset.

```
python tools/make_release.py --tag v0.1.0 \
    --artefacts build/adapter/MorphFX_artefacts/Release --out build/dist
```

It reads the commit from the tag and stops if the checkout is anything else, so the binaries
it packages have to be the tag's. The archive is `git archive` of the tag, the offer names
that commit and the archive's digest, and the zip's metadata is fixed from the tag's date:
the same tag and binaries give the same bytes, and the notes' hashes are the assets' own.

To write the notes after every platform has uploaded its files, without building anything:

```
python tools/make_release.py --tag v0.3.0 --from-assets build/release-assets --out build/dist
```

`build/release-assets` must hold the Windows zip and installer, the macOS zip and package,
and the source archive. Add `--signed` when the macOS download is signed and notarised. The
Mac workflow runs this after it attaches the macOS files, then edits the release notes.

To make the source offer in a fresh zip name an already released source archive, pass
`--source-archive PATH`. The Mac workflow downloads the release's `MorphFX-<v>-source.tar.gz`
and uses this for the zip and package, so their `Source-Offer.txt` names the same bytes as
the release.
