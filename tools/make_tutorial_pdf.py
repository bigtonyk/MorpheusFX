"""Convert the tutorial Markdown files to PDF.

Run before packaging, or let `tools/make_release.py` run it:

    python tools/make_tutorial_pdf.py --src docs/tutorials --out build/dist/tutorials

Uses only the Python standard library. The PDF writer uses the Type 1 fonts every PDF reader
has, so there is no install step and the same Markdown gives the same PDF bytes. README.md
becomes Tutorials.pdf; every other file keeps its stem and changes .md to .pdf. Add
`--combined PATH` to also write one PDF holding the index and every lesson, with a contents
page and PDF bookmarks for each tutorial.
"""

import argparse
import pathlib
import re
import sys

PAGE_W = 595.28
PAGE_H = 841.89
MARGIN = 46.0
CONTENT_W = PAGE_W - 2 * MARGIN
BOTTOM_MARGIN = 46.0

BODY_SIZE = 10.5
BODY_LEADING = 14.0
TABLE_SIZE = 9.2
TABLE_LEADING = 11.5

FONT_NAMES = {
    "F1": "Helvetica",
    "F2": "Helvetica-Bold",
    "F4": "Courier",
}
STYLE_FONT = {
    "body": "F1",
    "bold": "F2",
    "code": "F4",
}

# Character widths from the standard Helvetica and Helvetica-Bold metrics, for code points
# 32 through 126. Courier is fixed at 600 for every character.
HELVETICA = (
    "278 278 355 556 556 889 667 191 333 333 389 584 278 333 278 278 "
    "556 556 556 556 556 556 556 556 556 556 278 278 584 584 584 556 "
    "1015 667 667 722 722 667 611 778 722 278 500 667 556 833 722 778 "
    "667 778 722 667 611 722 667 944 667 667 611 278 278 278 469 556 "
    "333 556 556 500 556 556 278 556 556 222 222 500 222 833 556 556 "
    "556 556 333 500 278 556 500 722 500 500 500 334 260 334 584"
)
HELVETICA_BOLD = (
    "278 333 474 556 556 889 722 238 333 333 389 584 278 333 278 278 "
    "556 556 556 556 556 556 556 556 556 556 333 333 584 584 584 611 "
    "975 722 722 722 722 667 611 778 722 278 556 722 611 833 722 778 "
    "667 778 722 667 611 722 667 944 667 667 611 333 278 333 584 556 "
    "333 556 611 556 611 556 333 611 611 278 278 556 278 889 611 611 "
    "611 611 389 556 333 611 556 778 556 556 500 389 280 389 584"
)
HELVETICA_WIDTHS = [int(v) for v in HELVETICA.split()]
HELVETICA_BOLD_WIDTHS = [int(v) for v in HELVETICA_BOLD.split()]
if len(HELVETICA_WIDTHS) != 95 or len(HELVETICA_BOLD_WIDTHS) != 95:
    raise RuntimeError("font width table has the wrong length")

HEADING_RE = re.compile(r"^(#{1,6})\s+(.*)$")
LIST_RE = re.compile(r"^(\s*)([-*]|\d+\.)\s+(.*)$")
INLINE_RE = re.compile(
    r"\*\*(.+?)\*\*|`([^`]+)`|\[([^\]]+)\]\(([^)]+)\)|<(https?://[^>]+)>", re.S)
SEPARATOR_RE = re.compile(r"^:?-{1,}:?$")


def measure(text, font, size):
    total = 0
    for ch in text:
        if font == "F4":
            width = 600
        elif ch == "\u2022":
            width = 350
        else:
            code = ord(ch)
            if 32 <= code <= 126:
                table = HELVETICA_BOLD_WIDTHS if font == "F2" else HELVETICA_WIDTHS
                width = table[code - 32]
            else:
                width = 556
        total += width
    return total * size / 1000.0


def pdf_string(text):
    data = text.encode("cp1252", "replace")
    out = []
    for byte in data:
        if byte in (40, 41, 92):
            out.append("\\" + chr(byte))
        elif 32 <= byte <= 126:
            out.append(chr(byte))
        else:
            out.append("\\%03o" % byte)
    return "".join(out)


def merge_runs(runs):
    merged = []
    for text, style in runs:
        if not text:
            continue
        if merged and merged[-1][1] == style:
            merged[-1] = (merged[-1][0] + text, style)
        else:
            merged.append((text, style))
    return merged


def parse_inline(text, bold=False):
    runs = []
    pos = 0
    plain_style = "bold" if bold else "body"
    for match in INLINE_RE.finditer(text):
        if match.start() > pos:
            runs.append((text[pos:match.start()], plain_style))
        if match.group(1) is not None:
            runs.extend(parse_inline(match.group(1), bold=True))
        elif match.group(2) is not None:
            runs.append((match.group(2), "code"))
        elif match.group(3) is not None:
            runs.extend(parse_inline(match.group(3), bold=bold))
        elif match.group(4) is not None:
            runs.append((match.group(4), plain_style))
        pos = match.end()
    if pos < len(text):
        runs.append((text[pos:], plain_style))
    return merge_runs(runs)


def heading_runs(text):
    runs = []
    for value, style in parse_inline(text):
        runs.append((value, "code" if style == "code" else "bold"))
    return merge_runs(runs)


def tokenize(runs):
    """Split inline runs into words, each a list of styled fragments.

    A word keeps fragments together when styles meet without a space, so `Init` followed by
    a full stop stays `Init.`, and a link followed by a comma has no gap.
    """
    words = []
    pending_space = True
    for text, style in runs:
        i = 0
        while i < len(text):
            if text[i].isspace():
                pending_space = True
                i += 1
                continue
            j = i
            while j < len(text) and not text[j].isspace():
                j += 1
            piece = text[i:j]
            if words and not pending_space:
                words[-1].append((piece, style))
            else:
                words.append([(piece, style)])
            pending_space = False
            i = j
    return words


def word_width(word, base_size):
    total = 0.0
    for text, style in word:
        size = base_size * (0.9 if style == "code" else 1.0)
        total += measure(text, STYLE_FONT[style], size)
    return total


def wrap_tokens(words, width, base_size):
    if not words:
        return []
    space_w = measure(" ", "F1", base_size)
    lines = []
    line = []
    used = 0.0
    for word in words:
        word_w = word_width(word, base_size)
        if line and used + space_w + word_w > width:
            lines.append(line)
            line = []
            used = 0.0
        if line:
            used += space_w
        line.append(word)
        used += word_w
    if line:
        lines.append(line)
    return lines


def parse_blocks(text):
    lines = text.splitlines()
    i = 0
    while i < len(lines):
        line = lines[i]
        if not line.strip():
            i += 1
            continue
        heading = HEADING_RE.match(line)
        if heading:
            yield ("heading", len(heading.group(1)), heading.group(2).strip())
            i += 1
            continue
        if line.lstrip().startswith("|"):
            raw = []
            while i < len(lines) and lines[i].strip().startswith("|"):
                raw.append(lines[i].strip())
                i += 1
            rows = []
            for row in raw:
                cells = [cell.strip() for cell in row.strip("|").split("|")]
                if cells and all(SEPARATOR_RE.match(cell) for cell in cells):
                    continue
                rows.append(cells)
            if rows:
                cols = max(len(row) for row in rows)
                rows = [row + [""] * (cols - len(row)) for row in rows]
                yield ("table", rows[0], rows[1:])
            continue
        item = LIST_RE.match(line)
        if item:
            items = []
            while i < len(lines):
                item = LIST_RE.match(lines[i])
                if not item:
                    break
                indent = len(item.group(1))
                marker = item.group(2)
                item_text = item.group(3).strip()
                i += 1
                while i < len(lines):
                    nxt = lines[i]
                    if not nxt.strip() or LIST_RE.match(nxt):
                        break
                    if nxt.startswith((" ", "\t")):
                        item_text += " " + nxt.strip()
                        i += 1
                    else:
                        break
                kind = "bullet" if marker in ("-", "*") else "ordered"
                items.append((indent, kind, marker, item_text))
            yield ("list", items)
            continue
        paragraph = [line.strip()]
        i += 1
        while i < len(lines):
            nxt = lines[i]
            if (not nxt.strip() or HEADING_RE.match(nxt) or LIST_RE.match(nxt)
                    or nxt.lstrip().startswith("|")):
                break
            paragraph.append(nxt.strip())
            i += 1
        yield ("paragraph", " ".join(paragraph))


class Writer:
    def __init__(self):
        self.pages = []
        self.links = []
        self.y = 0.0
        self.new_page()

    def new_page(self):
        self.pages.append([])
        self.y = PAGE_H - MARGIN

    def emit(self, command):
        self.pages[-1].append(command)

    def ensure(self, height):
        if self.y - height < BOTTOM_MARGIN:
            self.new_page()
            return True
        return False

    def gap(self, height):
        if self.y < PAGE_H - MARGIN - 0.01:
            self.y = max(BOTTOM_MARGIN, self.y - height)

    def draw_line(self, tokens, x, top, base_size):
        baseline = top - base_size * 0.92
        space_w = measure(" ", "F1", base_size)
        commands = ["BT", "0.08 0.08 0.08 rg"]
        cursor = x
        first = True
        for word in tokens:
            if not first:
                cursor += space_w
            for text, style in word:
                font = STYLE_FONT[style]
                size = base_size * (0.9 if style == "code" else 1.0)
                commands.append(
                    f"/{font} {size:.2f} Tf "
                    f"1 0 0 1 {cursor:.2f} {baseline:.2f} Tm "
                    f"({pdf_string(text)}) Tj")
                cursor += measure(text, font, size)
            first = False
        commands.append("ET")
        self.emit("\n".join(commands))

    def paragraph(self, text, x=MARGIN, width=CONTENT_W, base_size=BODY_SIZE,
                  leading=BODY_LEADING, heading=False, space_before=4, space_after=5):
        runs = heading_runs(text) if heading else parse_inline(text)
        lines = wrap_tokens(tokenize(runs), width, base_size)
        if not lines:
            return
        self.ensure(leading)
        self.gap(space_before)
        for line in lines:
            self.ensure(leading)
            self.draw_line(line, x, self.y, base_size)
            self.y -= leading
        self.gap(space_after)

    def heading(self, level, text):
        sizes = {1: 20.0, 2: 13.5, 3: 11.5}
        leadings = {1: 24.0, 2: 17.0, 3: 15.0}
        base_size = sizes.get(level, 11.0)
        leading = leadings.get(level, 14.5)
        before = {1: 0, 2: 10, 3: 7}.get(level, 6)
        self.ensure(leading + 28)
        self.gap(before)
        self.paragraph(text, base_size=base_size, leading=leading, heading=True,
                       space_before=0, space_after=2)
        if level == 1:
            self.ensure(10)
            self.emit(
                f"0.72 0.76 0.80 RG 0.8 w "
                f"{MARGIN:.2f} {self.y - 1:.2f} m {MARGIN + CONTENT_W:.2f} {self.y - 1:.2f} l S")
            self.y -= 10
        elif level == 2:
            self.gap(2)

    def list_items(self, items):
        self.ensure(BODY_LEADING + 4)
        self.gap(3)
        page_height = PAGE_H - 2 * BOTTOM_MARGIN
        for indent, kind, marker, text in items:
            level = 0 if indent < 2 else min(2, indent // 3)
            left = MARGIN + level * 18
            if kind == "bullet":
                mark = "\u2022"
                hanging = 12.0
            else:
                mark = marker
                hanging = max(14.0, measure(mark + " ", "F1", BODY_SIZE) + 2.0)
            text_x = left + hanging
            width = CONTENT_W - (text_x - MARGIN)
            lines = wrap_tokens(tokenize(parse_inline(text)), width, BODY_SIZE)
            if not lines:
                continue
            needed = len(lines) * BODY_LEADING
            keep_together = needed <= page_height
            if keep_together:
                self.ensure(needed)
            else:
                self.ensure(BODY_LEADING)
            self.draw_line([[(mark, "body")]], left, self.y, BODY_SIZE)
            for line in lines:
                if not keep_together:
                    self.ensure(BODY_LEADING)
                self.draw_line(line, text_x, self.y, BODY_SIZE)
                self.y -= BODY_LEADING
            self.gap(1)
        self.gap(3)

    def table_layout(self, rows):
        cols = len(rows[0])
        if cols == 3 and max(len(row[0]) for row in rows) <= 3:
            first = 28.0
            rest = CONTENT_W - first
            middle = max(90.0, min(175.0, rest * max(len(r[1]) for r in rows)
                                    / max(1, max(len(r[1]) for r in rows)
                                          + max(len(r[2]) for r in rows))))
            widths = [first, middle, rest - middle]
        else:
            weights = [max(1, min(50, max(len(r[c]) for r in rows))) for c in range(cols)]
            total = sum(weights)
            widths = [CONTENT_W * w / total for w in weights]
        pad = 4.0
        layout = []
        for index, row in enumerate(rows):
            cells = []
            for c, text in enumerate(row):
                runs = parse_inline(text, bold=(index == 0))
                lines = wrap_tokens(tokenize(runs), widths[c] - 2 * pad, TABLE_SIZE)
                cells.append(lines)
            height = max(1, max(len(lines) for lines in cells)) * TABLE_LEADING + 2 * pad
            layout.append((cells, height))
        return widths, pad, layout

    def draw_table_row(self, cells, height, widths, pad, header=False):
        top = self.y
        bottom = top - height
        if header:
            self.emit(
                f"0.93 0.95 0.98 rg {MARGIN:.2f} {bottom:.2f} "
                f"{CONTENT_W:.2f} {height:.2f} re f")
        self.emit(
            f"0.78 0.81 0.84 RG 0.5 w "
            f"{MARGIN:.2f} {bottom:.2f} m {MARGIN + CONTENT_W:.2f} {bottom:.2f} l S")
        x = MARGIN
        for c, lines in enumerate(cells):
            self.emit(
                f"0.78 0.81 0.84 RG 0.5 w "
                f"{x:.2f} {bottom:.2f} m {x:.2f} {top:.2f} l S")
            cell_top = top - pad
            for line in lines:
                self.draw_line(line, x + pad, cell_top, TABLE_SIZE)
                cell_top -= TABLE_LEADING
            x += widths[c]
        self.emit(
            f"0.78 0.81 0.84 RG 0.5 w "
            f"{MARGIN + CONTENT_W:.2f} {bottom:.2f} m "
            f"{MARGIN + CONTENT_W:.2f} {top:.2f} l S")
        self.y = bottom

    def table(self, header, rows):
        all_rows = [header] + rows
        widths, pad, layout = self.table_layout(all_rows)
        header_cells, header_h = layout[0]
        self.ensure(header_h + TABLE_LEADING * 2)
        self.gap(5)
        self.draw_table_row(header_cells, header_h, widths, pad, header=True)
        for cells, height in layout[1:]:
            if self.y - height < BOTTOM_MARGIN:
                self.new_page()
                self.draw_table_row(header_cells, header_h, widths, pad, header=True)
            self.draw_table_row(cells, height, widths, pad)
        self.gap(6)

    def add_footers(self):
        total = len(self.pages)
        left = "MorphFX tutorials"
        for index, commands in enumerate(self.pages):
            right = f"Page {index + 1} of {total}"
            right_x = PAGE_W - MARGIN - measure(right, "F1", 8.0)
            commands.append(
                "BT 0.45 0.47 0.50 rg /F1 8.00 Tf "
                f"1 0 0 1 {MARGIN:.2f} 30.00 Tm ({pdf_string(left)}) Tj "
                f"1 0 0 1 {right_x:.2f} 30.00 Tm ({pdf_string(right)}) Tj ET")

    def build(self, title, outline=None):
        outline = outline or []
        self.add_footers()
        objects = []

        def add(data):
            if isinstance(data, str):
                data = data.encode("latin-1")
            objects.append(data)
            return len(objects)

        catalog = add("")
        pages = add("")
        font_ids = {}
        for key, name in FONT_NAMES.items():
            font_ids[key] = add(
                f"<< /Type /Font /Subtype /Type1 /BaseFont /{name} "
                f"/Encoding /WinAnsiEncoding >>")
        font_res = " ".join(f"/{key} {fid} 0 R" for key, fid in font_ids.items())
        page_ids = []
        content_ids = []
        for commands in self.pages:
            stream = "\n".join(commands).encode("latin-1")
            content_ids.append(add(
                b"<< /Length %d >>\nstream\n" % len(stream)
                + stream + b"\nendstream"))
            page_ids.append(add(""))
        links_by_page = {}
        for from_page, rect, target_page in self.links:
            x0, y0, x1, y1 = rect
            annot_id = add(
                f"<< /Type /Annot /Subtype /Link "
                f"/Rect [{x0:.2f} {y0:.2f} {x1:.2f} {y1:.2f}] /Border [0 0 0] "
                f"/Dest [{page_ids[target_page]} 0 R /XYZ 0 {PAGE_H:.2f} null] >>")
            links_by_page.setdefault(from_page, []).append(annot_id)
        for index, (content_id, page_id) in enumerate(zip(content_ids, page_ids)):
            annots = links_by_page.get(index)
            annot_refs = (" /Annots [" + " ".join(f"{a} 0 R" for a in annots) + "]"
                          if annots else "")
            objects[page_id - 1] = (
                f"<< /Type /Page /Parent {pages} 0 R "
                f"/MediaBox [0 0 {PAGE_W:.2f} {PAGE_H:.2f}] "
                f"/Resources << /Font << {font_res} >> >> "
                f"/Contents {content_id} 0 R{annot_refs} >>").encode("latin-1")
        outlines_id = None
        if outline:
            outlines_id = add("")
            item_ids = [add("") for _ in outline]
            for index, ((label, page_index), item_id) in enumerate(zip(outline, item_ids)):
                parts = [
                    f"/Title ({pdf_string(label)})",
                    f"/Parent {outlines_id} 0 R",
                    f"/Dest [{page_ids[page_index]} 0 R /XYZ 0 {PAGE_H:.2f} null]",
                ]
                if index > 0:
                    parts.append(f"/Prev {item_ids[index - 1]} 0 R")
                if index + 1 < len(outline):
                    parts.append(f"/Next {item_ids[index + 1]} 0 R")
                objects[item_id - 1] = ("<< " + " ".join(parts) + " >>").encode("latin-1")
            objects[outlines_id - 1] = (
                f"<< /Type /Outlines /First {item_ids[0]} 0 R /Last {item_ids[-1]} 0 R "
                f"/Count {len(item_ids)} >>").encode("latin-1")
        catalog_text = f"<< /Type /Catalog /Pages {pages} 0 R"
        if outlines_id is not None:
            catalog_text += f" /Outlines {outlines_id} 0 R /PageMode /UseOutlines"
        catalog_text += " >>"
        objects[catalog - 1] = catalog_text.encode("latin-1")
        objects[pages - 1] = (
            f"<< /Type /Pages /Kids [{' '.join(f'{p} 0 R' for p in page_ids)}] "
            f"/Count {len(page_ids)} >>").encode("latin-1")
        info_id = add(
            f"<< /Title ({pdf_string(title)}) "
            f"/Producer (MorphFX tools/make_tutorial_pdf.py) >>")
        out = bytearray(b"%PDF-1.4\n%\xe2\xe3\xcf\xd3\n")
        offsets = [0]
        for number, obj in enumerate(objects, start=1):
            offsets.append(len(out))
            out += f"{number} 0 obj\n".encode("latin-1")
            out += obj
            out += b"\nendobj\n"
        xref = len(out)
        out += f"xref\n0 {len(objects) + 1}\n0000000000 65535 f \n".encode("latin-1")
        for offset in offsets[1:]:
            out += f"{offset:010d} 00000 n \n".encode("latin-1")
        out += (
            f"trailer\n<< /Size {len(objects) + 1} /Root {catalog} 0 R "
            f"/Info {info_id} 0 R >>\nstartxref\n{xref}\n%%EOF\n").encode("latin-1")
        return bytes(out)


def document_title(text):
    for line in text.splitlines():
        match = HEADING_RE.match(line)
        if match and len(match.group(1)) == 1:
            title = "".join(text for text, _ in parse_inline(match.group(2).strip())).strip()
            if title:
                return title
    return "MorphFX tutorials"


def render_markdown(writer, text):
    for block in parse_blocks(text):
        kind = block[0]
        if kind == "heading":
            writer.heading(block[1], block[2])
        elif kind == "paragraph":
            writer.paragraph(block[1])
        elif kind == "list":
            writer.list_items(block[1])
        elif kind == "table":
            writer.table(block[1], block[2])


def markdown_to_pdf(text):
    writer = Writer()
    render_markdown(writer, text)
    return writer.build(document_title(text))


def pdf_name(source):
    if source.name.lower() == "readme.md":
        return "Tutorials.pdf"
    return source.stem + ".pdf"


def tutorial_sources(source_dir):
    sources = sorted(pathlib.Path(source_dir).glob("*.md"))
    readmes = [source for source in sources if source.name.lower() == "readme.md"]
    return readmes + [source for source in sources if source.name.lower() != "readme.md"]


def convert_all(source_dir, out_dir):
    source_dir = pathlib.Path(source_dir)
    out_dir = pathlib.Path(out_dir)
    sources = tutorial_sources(source_dir)
    if not sources:
        return []
    out_dir.mkdir(parents=True, exist_ok=True)
    written = []
    for source in sources:
        text = source.read_text(encoding="utf-8")
        target = out_dir / pdf_name(source)
        target.write_bytes(markdown_to_pdf(text))
        written.append(target)
    return written


def contents_writer(sections, offset):
    writer = Writer()
    writer.heading(1, "Contents")
    writer.gap(8)
    row_height = 17.0
    for title, body_page in sections:
        writer.ensure(row_height)
        top = writer.y
        writer.draw_line(tokenize([(title, "body")]), MARGIN, top, BODY_SIZE)
        number = str(offset + body_page + 1)
        number_x = PAGE_W - MARGIN - measure(number, "F1", BODY_SIZE)
        writer.draw_line(tokenize([(number, "body")]), number_x, top, BODY_SIZE)
        writer.links.append((
            len(writer.pages) - 1,
            (MARGIN, top - 14.0, PAGE_W - MARGIN, top + 2.0),
            offset + body_page,
        ))
        writer.emit(
            f"0.86 0.88 0.91 RG 0.4 w {MARGIN:.2f} {top - 14.0:.2f} m "
            f"{MARGIN + CONTENT_W:.2f} {top - 14.0:.2f} l S")
        writer.y -= row_height
    return writer


def combine(source_dir, target):
    sources = tutorial_sources(source_dir)
    if not sources:
        return None
    body = Writer()
    sections = []
    for index, source in enumerate(sources):
        if index:
            body.new_page()
        text = source.read_text(encoding="utf-8")
        sections.append((document_title(text), len(body.pages) - 1))
        render_markdown(body, text)
    offset = 1
    while True:
        contents = contents_writer(sections, offset)
        if len(contents.pages) == offset:
            break
        offset = len(contents.pages)
    contents.pages.extend(body.pages)
    outline = [("Contents", 0)]
    outline.extend((title, offset + page) for title, page in sections)
    target = pathlib.Path(target)
    target.parent.mkdir(parents=True, exist_ok=True)
    target.write_bytes(contents.build("MorphFX tutorials", outline=outline))
    return target


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--src", type=pathlib.Path, default=pathlib.Path("docs/tutorials"),
                        help="the directory holding the tutorial Markdown files")
    parser.add_argument("--out", required=True, type=pathlib.Path,
                        help="the directory to write the PDF files into")
    parser.add_argument("--combined", type=pathlib.Path,
                        help="also write one combined PDF with the index and every lesson")
    args = parser.parse_args()
    if not args.src.is_dir():
        sys.exit(f"{args.src} is not a directory")
    pdfs = convert_all(args.src, args.out)
    if not pdfs:
        sys.exit(f"{args.src} holds no Markdown files")
    for pdf in pdfs:
        print(f"{pdf.name}  {pdf.stat().st_size}")
    if args.combined is not None:
        combined = combine(args.src, args.combined)
        print(f"{combined.name}  {combined.stat().st_size}")


if __name__ == "__main__":
    main()
