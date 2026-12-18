"""Check that a release download or installed folder holds every tutorial PDF.

The release workflows run this against the Windows and macOS zips, the expanded macOS
package, and the folders the installers leave on disk:

    python tools/check_tutorials.py --zip build/dist/MorphFX-0.4.0-windows-x64.zip
    python tools/check_tutorials.py --dir "/Library/Application Support/MorphFX/Tutorials"
    python tools/check_tutorials.py --combined build/dist/MorphFX-0.4.0-tutorials.pdf

The expected names come from docs/tutorials/*.md, so the check follows the tutorials that
ship in the tree. Every file must exist, be non-empty, and start with the PDF header. The
combined PDF must also have a complete xref table, enough pages and one bookmark for every
tutorial source.
"""

import argparse
import pathlib
import re
import sys
import zipfile

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import make_tutorial_pdf


def expected_names(docs):
    sources = make_tutorial_pdf.tutorial_sources(docs)
    if not sources:
        sys.exit(f"{docs} holds no tutorial Markdown files")
    return sorted(make_tutorial_pdf.pdf_name(source) for source in sources)


def check_names(found, expected, label):
    expected_set = set(expected)
    found_set = set(found)
    missing = sorted(expected_set - found_set)
    extra = sorted(found_set - expected_set)
    if missing or extra:
        if missing:
            print(f"{label}: missing tutorial PDFs: {', '.join(missing)}", file=sys.stderr)
        if extra:
            print(f"{label}: unexpected tutorial PDFs: {', '.join(extra)}", file=sys.stderr)
        sys.exit(1)


def check_pdf(label, size, header):
    if size < 5 or header != b"%PDF-":
        sys.exit(f"{label} is empty or not a PDF")


def check_zip(path, expected):
    if not path.is_file():
        sys.exit(f"{path} is missing")
    with zipfile.ZipFile(path) as archive:
        broken = archive.testzip()
        if broken is not None:
            sys.exit(f"{path}: {broken} is damaged")
        entries = {}
        for info in archive.infolist():
            parts = [part for part in info.filename.replace("\\", "/").split("/") if part]
            if "Tutorials" not in parts:
                continue
            index = parts.index("Tutorials")
            relative = "/".join(parts[index + 1:])
            if relative and not info.is_dir():
                entries[relative] = info
        check_names(entries, expected, str(path))
        for relative, info in entries.items():
            with archive.open(info) as stream:
                header = stream.read(5)
            check_pdf(f"{path}: Tutorials/{relative}", info.file_size, header)
    print(f"{path}: {len(expected)} tutorial PDFs ok")


def check_dir(path, expected):
    if not path.is_dir():
        sys.exit(f"{path} is not a directory")
    found = {}
    for entry in path.iterdir():
        if entry.is_file() and entry.name.lower().endswith(".pdf"):
            found[entry.name] = entry
    check_names(found, expected, str(path))
    for relative, entry in found.items():
        with entry.open("rb") as stream:
            header = stream.read(5)
        check_pdf(f"{path}/{relative}", entry.stat().st_size, header)
    print(f"{path}: {len(expected)} tutorial PDFs ok")


def pdf_count(data, kind):
    match = re.search(rb"/Type\s*/" + kind + rb"\b[^>]*?/Count\s+(\d+)", data)
    return int(match.group(1)) if match else None


def check_combined(path, docs):
    sources = make_tutorial_pdf.tutorial_sources(docs)
    if not sources:
        sys.exit(f"{docs} holds no tutorial Markdown files")
    if not path.is_file():
        sys.exit(f"{path} is missing")
    data = path.read_bytes()
    check_pdf(str(path), len(data), data[:5])
    tail = data.rstrip()
    if not tail.endswith(b"%%EOF"):
        sys.exit(f"{path} is truncated: no %%EOF")
    marker = tail.rfind(b"startxref")
    if marker == -1:
        sys.exit(f"{path} has no startxref")
    try:
        offset = int(tail[marker:].splitlines()[1])
    except (IndexError, ValueError):
        sys.exit(f"{path} has an invalid startxref")
    if data[offset:offset + 4] != b"xref":
        sys.exit(f"{path} has an invalid xref offset")
    xref = data[offset:].splitlines()
    try:
        first, count = (int(part) for part in xref[1].split())
    except (IndexError, ValueError):
        sys.exit(f"{path} has an invalid xref table")
    for index in range(count):
        if 2 + index >= len(xref):
            sys.exit(f"{path} has an incomplete xref table")
        parts = xref[2 + index].split()
        if len(parts) != 3:
            sys.exit(f"{path} has an invalid xref entry")
        try:
            start = int(parts[0])
            generation = int(parts[1])
        except ValueError:
            sys.exit(f"{path} has an invalid xref entry")
        if parts[2] == b"n":
            expected = f"{first + index} {generation} obj".encode("ascii")
            if data[start:start + len(expected)] != expected:
                sys.exit(f"{path} has a damaged object {first + index}")
    pages = pdf_count(data, b"Pages")
    if pages is None or pages < len(sources) + 1:
        sys.exit(f"{path} has too few pages")
    outlines = pdf_count(data, b"Outlines")
    if outlines != len(sources) + 1:
        sys.exit(f"{path} has {outlines} bookmarks, expected {len(sources) + 1}")
    print(f"{path}: combined tutorial PDF ok")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--docs", type=pathlib.Path, default=pathlib.Path("docs/tutorials"),
                        help="the directory holding the tutorial Markdown files")
    target = parser.add_mutually_exclusive_group(required=True)
    target.add_argument("--zip", type=pathlib.Path, help="a release zip to check")
    target.add_argument("--dir", type=pathlib.Path, help="an installed Tutorials folder to check")
    target.add_argument("--combined", type=pathlib.Path,
                        help="the combined tutorial PDF to check")
    args = parser.parse_args()
    if args.combined is not None:
        check_combined(args.combined, args.docs)
        return
    expected = expected_names(args.docs)
    if args.zip is not None:
        check_zip(args.zip, expected)
    else:
        check_dir(args.dir, expected)


if __name__ == "__main__":
    main()
