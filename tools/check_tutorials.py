"""Check that a release download or installed folder holds every tutorial PDF.

The release workflows run this against the Windows and macOS zips, the expanded macOS
package, and the folders the installers leave on disk:

    python tools/check_tutorials.py --zip build/dist/MorphFX-0.4.0-windows-x64.zip
    python tools/check_tutorials.py --dir "/Library/Application Support/MorphFX/Tutorials"

The expected names come from docs/tutorials/*.md, so the check follows the tutorials that
ship in the tree. Every file must exist, be non-empty, and start with the PDF header.
"""

import argparse
import pathlib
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


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--docs", type=pathlib.Path, default=pathlib.Path("docs/tutorials"),
                        help="the directory holding the tutorial Markdown files")
    target = parser.add_mutually_exclusive_group(required=True)
    target.add_argument("--zip", type=pathlib.Path, help="a release zip to check")
    target.add_argument("--dir", type=pathlib.Path, help="an installed Tutorials folder to check")
    args = parser.parse_args()
    expected = expected_names(args.docs)
    if args.zip is not None:
        check_zip(args.zip, expected)
    else:
        check_dir(args.dir, expected)


if __name__ == "__main__":
    main()
