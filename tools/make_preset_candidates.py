#!/usr/bin/env python3
"""Write docs/Phase-3-Preset-Candidates.csv from the handoff JSON.

The candidates are provisional seeds, not readings: the file exists so a hardware capture can be
compared against an estimate, and nothing here is ever transcribed into kPresetDump.

Usage, from the repository root (standard library only, no dependencies):

    python tools/make_preset_candidates.py

Rows and columns follow docs/Phase-3-Preset-Sheet.csv: preset, side, pair, the sixteen controls
in the sheet's order, then a source column naming the JSON. The JSON numbers its parameters from
Echo 1 and lists A and B interleaved, so values are matched by control name and by (preset
number, bank) rather than by position.

The script refuses to write anything it cannot vouch for: a sheet column the JSON does not name,
a value outside 1-64, a row whose field count disagrees with the header, a sheet that does not
hold the 32 preset labels exactly once, or a row whose label disagrees with its side or pair
column stops it. The field count matters because a row one cell short still parses, and the last
control's value would then have no column to land in; a missing or duplicated row still parses
too, and would produce a short candidates file or double a preset.
"""

import csv
import json
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SHEET = ROOT / "docs" / "Phase-3-Preset-Sheet.csv"
HANDOFF = ROOT / "docs" / "vortex-preset-agent-handoff" / "vortex-factory-presets-provisional.json"
OUTPUT = ROOT / "docs" / "Phase-3-Preset-Candidates.csv"

SOURCE = "provisional-json"


def key(name):
    """Compare control names across the two files: 'Mod FX Level' and 'MOD FX LVL' are one."""
    return name.lower().replace(" ", "").replace("/", "").replace("level", "lvl")


def main():
    with SHEET.open(encoding="utf-8", newline="") as f:
        sheet = list(csv.reader(f))
    with HANDOFF.open(encoding="utf-8") as f:
        handoff = json.load(f)

    header, rows = sheet[0], sheet[1:]
    controls = header[3:]
    json_names = {key(name): name for name in handoff["parameterOrder"]}

    unknown = [c for c in controls if key(c) not in json_names]
    if unknown:
        raise SystemExit("sheet columns the JSON does not name: %s" % ", ".join(unknown))

    # A short row still parses - the missing cell is simply absent - so the last control's
    # value would have no column and a later transcription would land under the wrong header.
    # Compare against the header rather than assuming nineteen columns.
    for row_number, row in enumerate(rows, start=2):
        if len(row) != len(header):
            raise SystemExit(
                f"row {row_number} ({row[0] if row else 'empty'}) has {len(row)} fields, "
                f"header has {len(header)}"
            )

    # A deleted or duplicated row also parses, and still names presets the JSON can fill, so
    # the file would come out a row short or with one preset twice and nothing would notice.
    # The sheet is the sixteen A rows and sixteen B rows, each exactly once.
    expected = {f"{number}{bank}" for number in range(1, 17) for bank in ("A", "B")}
    labels = [row[0] for row in rows]
    repeated = sorted({label for label in labels if labels.count(label) > 1})
    missing = sorted(expected - set(labels))
    unexpected = sorted(set(labels) - expected)
    if repeated or missing or unexpected:
        problems = []
        if missing:
            problems.append("missing " + ", ".join(missing))
        if repeated:
            problems.append("duplicate " + ", ".join(repeated))
        if unexpected:
            problems.append("unexpected " + ", ".join(unexpected))
        raise SystemExit("sheet labels are not the 32 presets: " + "; ".join(problems))

    presets = {(p["presetNumber"], p["bank"]): p for p in handoff["presets"]}

    out = []
    for label, side, pair, *_ in rows:
        number, bank = int(label[:-1]), label[-1]
        if number != int(pair) or bank != side:
            raise SystemExit(f"row {label} disagrees with its side or pair column")

        preset = presets[(number, bank)]
        values = [preset["parameters"][json_names[key(c)]] for c in controls]
        outside = [v for v in values if not 1 <= v <= 64]
        if outside:
            raise SystemExit(f"{label} has {outside[0]} outside 1-64")

        out.append([label, side, pair] + [str(v) for v in values] + [SOURCE])

    with OUTPUT.open("w", encoding="utf-8", newline="\n") as f:
        writer = csv.writer(f, lineterminator="\n")
        writer.writerow(header + ["source"])
        writer.writerows(out)

    print(f"wrote {OUTPUT.relative_to(ROOT)}: {len(out)} rows, {len(header) + 1} columns")


if __name__ == "__main__":
    main()
