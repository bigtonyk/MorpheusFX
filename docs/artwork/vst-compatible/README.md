# VST Compatible logos

The official VST Compatible logotypes, unaltered, fetched on 2026-12-03 from Steinberg's
documentation repository `steinbergmedia/vst3_doc` at commit `8bfca19d`, path `artwork/`.
Every file here matches that commit's blob byte for byte.

Nothing in the build, the installer or the UI uses these files yet. They are here because the
packaging record (`docs/Phase-5-Preflight.md`, section 4) requires them before any surface
names VST3.

## Which file is which

- `VST_Compatible_Logo_Steinberg_with_TM.*` - logo carrying the trademark mark.
  Minimum 20 x 18.7 mm.
- `VST_Compatible_Logo_Steinberg_with_TM_negative.*` - the same for dark backgrounds.
  Minimum 20 x 18.7 mm.
- `VST_Compatible_Logo_Steinberg.*` - logo without the mark. Minimum 15 x 10 mm.
- `VST_Compatible_Logo_Steinberg_negative.*` - the same for dark backgrounds.
  Minimum 15 x 10 mm.

Each design is tracked as `.svg` and `.png`, which covers the installer, the product page, the
documentation and an About box. Steinberg's `.eps` originals - 12.4 MB for the four - are not
kept: they matter only to a print job, and they re-fetch unaltered from the same commit, as
`artwork/<name>.eps` under `raw.githubusercontent.com/steinbergmedia/vst3_doc/8bfca19d/`.
That reproduces them byte for byte; `git hash-object` on a fetched file must equal the blob id
upstream holds, and the four ids are:

- `VST_Compatible_Logo_Steinberg.eps`
  `06ea97daffd6f056af8c98051d32a505d874e325`
- `VST_Compatible_Logo_Steinberg_negative.eps`
  `0137b361d8396fa922e589294fed3e2e4e6b8031`
- `VST_Compatible_Logo_Steinberg_with_TM.eps`
  `4888b743498083ff7454c9df2b9004c5fe6b1317`
- `VST_Compatible_Logo_Steinberg_with_TM_negative.eps`
  `39c8b44a5075ef773b70fb6e23bb361183ac7793`

The history was rewritten so that those blobs are not in it either: a clone carries the code,
the records and the SVG and PNG logos only.

The minimums apply to print and screen alike, and the two sizes are not interchangeable. The
pairing is measured rather than inferred from the page layout: the guidelines' four sample
images are byte-identical to the four pngs here, the 474 x 443 pair standing beside
"20 x 18,7 mm" and the 481 x 309 and 473 x 311 files beside "15 x 10 mm".

## Rules that come with them

- Used unaltered: no recolouring, cropping, redrawing or reflowing. The `.gitattributes` at the
  repository root marks this folder `-text`, so git never rewrites the svg line endings either.
- Once any surface writes "VST", the logo belongs in that same context. Section 4 of
  `docs/Phase-5-Preflight.md` lists the surfaces and the attribution sentence.
- These files are Steinberg trademark material. They are not covered by the AGPLv3 or the SDK's
  BSD notice; using them is what triggers the rules above.

Sizes and rules: Steinberg's VST usage guidelines, the page the SDK licence points at and which
section 4 of the preflight records.
