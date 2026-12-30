"""
Faro -- writes the user guide in English, Spanish and Japanese (docs/faro_guide_<lang>.docx)
and turns each one into PDF with LibreOffice.
Copyright (C) 2026 Gabriel Castiglia. Licensed under the GNU GPL, version 2 only.
Date: December 14, 2026
SPDX-License-Identifier: GPL-2.0-only

    python3 tools/make_guide.py        (or: make guides)

The text of each guide is the user part of the README in that language (README.md,
README.es.md, README.ja.md): from the line after the version up to the line
"<!-- end of the user guide -->". There is one text per language, so the guide and the README
cannot say different things. The pictures in docs/images are drawn by the program itself with
invented computers (faro --picture and --demo), so no
real computer, account or number ever appears in them. The version and its date are read from
src/version.h; the colours are those of the widget's light theme (Paper) and of the default
icon tile, so the guide looks like the program.

Each guide is a cover, a table of contents and numbered sections. The contents list the page
of each section through PAGEREF fields pointing at bookmarks on the headings, so LibreOffice and
Word fill in the numbers themselves; the headings use the Heading 1 and Heading 2 styles (## and
### in the README), so the PDF carries them as bookmarks. Every construct of the README's user
part is carried over: bullets and numbered lists with the paragraphs and code indented under an
item, tables, notes, each picture as a numbered figure, links as their words (and their address
when it is not the words already); only the README's own HTML layout lines are left out.
"""

import re
import shutil
import subprocess
from datetime import datetime
from pathlib import Path

from docx import Document
from docx.enum.table import WD_TABLE_ALIGNMENT
from docx.enum.text import WD_ALIGN_PARAGRAPH, WD_BREAK, WD_TAB_ALIGNMENT, WD_TAB_LEADER
from docx.oxml import OxmlElement
from docx.oxml.ns import qn
from docx.shared import Cm, Pt, RGBColor

ROOT = Path(__file__).resolve().parent.parent
DOCS = ROOT / "docs"
IMAGES = DOCS / "images"
ICON = ROOT / "assets" / "icons" / "faro-blue.png"
_VERSION_H = (ROOT / "src" / "version.h").read_text(encoding="utf-8")
VERSION = re.search(r'#define FARO_VERSION_STR\s+"([\d.]+)"', _VERSION_H).group(1)
DATE = re.search(r'#define FARO_DATE_STR\s+"([\d-]+)"', _VERSION_H).group(1)
REPO = re.search(r'#define FARO_REPO_STR\s+"([^"]+)"', _VERSION_H).group(1)
AUTHOR = "Gabriel Castiglia"
END = "<!-- end of the user guide -->"


def _theme_palette() -> dict:
    """The colours of the Paper theme of the widget (src/draw.c) and of the default icon tile."""
    pal = {"page": (0xFA, 0xFA, 0xF7), "card": (0xFF, 0xFF, 0xFF), "border": (0xDA, 0xDD, 0xE2),
           "text": (0x1F, 0x23, 0x28), "hint": (0x5F, 0x66, 0x70), "accent": (0x2A, 0x86, 0xC4)}
    pal["field"] = pal["card"]
    mix = lambda a, b, f: tuple(int(x + (y - x) * f + 0.5) for x, y in zip(a, b))
    pal["band"] = mix(pal["accent"], (0, 0, 0), 0.35)              # a deeper tone of the accent, for the cover band
    pal["bandSub"] = mix((0xFF, 0xFF, 0xFF), pal["band"], 0.25)
    pal["accentSoft"] = mix(pal["card"], pal["accent"], 0.10)
    return {k: "%02X%02X%02X" % v for k, v in pal.items()}


PAL = _theme_palette()
COLOR = {k: RGBColor.from_string(v) for k, v in PAL.items()}
ACCENT = COLOR["accent"]                  # headings and bullets: the default accent
TEXT = COLOR["text"]                      # body text
GREY = COLOR["hint"]                      # subtitle, captions and footer: the hint colour
WHITE = RGBColor(0xFF, 0xFF, 0xFF)
WIDTH = 16.6                              # text width in cm: A4 less two margins of 2.2 cm
MONO = "DejaVu Sans Mono"

_d = datetime.strptime(DATE, "%Y-%m-%d")
_MONTHS_EN = "January February March April May June July August September October November December".split()
_MONTHS_ES = "enero febrero marzo abril mayo junio julio agosto septiembre octubre noviembre diciembre".split()

# ---------------------------------------------------------------------------------------- texts
# What is not in the README: the cover, the contents, the captions and the first section's title.

GUIDES = {
    "en": {"readme": "README.md", "font": "Noto Sans", "east": "Noto Sans CJK JP", "size": 10.5,
           "title": "Faro", "kind": "User guide · Linux", "intro": "What Faro is",
           "tagline": "How much of your Claude plan is left, on every computer you use",
           "meta": f"Version {VERSION}  ·  {_d.day} {_MONTHS_EN[_d.month - 1]} {_d.year}",
           "licence": "Free software under the GNU General Public License, version 2 only. No warranty.",
           "contents": "Contents", "figure": "Figure"},
    "es": {"readme": "README.es.md", "font": "Noto Sans", "east": "Noto Sans CJK JP", "size": 10.5,
           "title": "Faro", "kind": "Guía de usuario · Linux", "intro": "Qué es Faro",
           "tagline": "Cuánto te queda de tu plan de Claude, en cada equipo que usas",
           "meta": f"Versión {VERSION}  ·  {_d.day} de {_MONTHS_ES[_d.month - 1]} de {_d.year}",
           "licence": "Software libre bajo la GNU General Public License, versión 2 únicamente. Sin garantía.",
           "contents": "Contenido", "figure": "Figura"},
    "ja": {"readme": "README.ja.md", "font": "Noto Sans CJK JP", "east": "Noto Sans CJK JP", "size": 10,
           "title": "Faro", "kind": "ユーザーガイド · Linux", "intro": "Faro とは",
           "tagline": "使っているすべてのコンピューターで、Claude プランの残りを表示",
           "meta": f"バージョン {VERSION}  ·  {_d.year} 年 {_d.month} 月 {_d.day} 日",
           "licence": "GNU General Public License バージョン 2 のみのフリーソフトウェアです。無保証です。",
           "contents": "目次", "figure": "図"},
}

# ---------------------------------------------------------------------------------------- the README

_IMG = re.compile(r'<img src="docs/images/([^"]+)" width="(\d+)" alt="([^"]*)">')
_LINK = re.compile(r"\[([^\]]+)\]\(([^)]+)\)")
_AUTO = re.compile(r"<(https?://[^>]+)>")
_ITALIC = re.compile(r"(?<![*\w])\*([^*\s][^*]*?)\*(?![*\w])")
_CODE = re.compile(r"(``.+?``|`[^`]+`)")
_HTML = re.compile(r"\s*(<p\b|<h\d|<img\b|<!--|</|<div\b|<br\b|<a\b|<b>|<table\b)")
_ITEM = re.compile(r"(- |(\d+)\. )")
_JA_PUNCT = set("。、，．！？：；」』）】〕〉》")


def inline(text: str) -> str:
    """Markdown links as plain text (an address stays visible, once: a link whose words are
    already its address keeps only the words; a link inside the README (#...) or to a file of the
    repository keeps only its words), <https://...> as its address, and *italics* as plain words.
    Code in backticks is left as it is written."""
    def link(m):
        words, target = m.group(1), m.group(2)
        bare = re.sub(r"^https?://", "", target).rstrip("/")
        if target.startswith("http") and words.rstrip("/") not in (target, bare) and not words.startswith("http"):
            return f"{words} ({target})"
        return words
    parts = _CODE.split(text)
    return "".join(p if i % 2 else _ITALIC.sub(r"\1", _AUTO.sub(r"\1", _LINK.sub(link, p)))
                   for i, p in enumerate(parts))


def join_lines(lines: list) -> str:
    """The lines of a wrapped paragraph as one: with a space, except between two Japanese
    characters and after Japanese punctuation, which are written without one."""
    out = ""
    for line in lines:
        if out and not (out[-1] in _JA_PUNCT or (ord(out[-1]) > 0x2E7F and ord(line[0]) > 0x2E7F)):
            out += " "
        out += line
    return out


def table_widths(cols: int) -> list:
    return {2: [4.6, WIDTH - 4.6], 3: [4.4, 6.1, WIDTH - 10.5]}.get(cols, [WIDTH / cols] * cols)


def readme_blocks(g: dict) -> list:
    """The user part of a README as blocks: ("h1", text), ("h2", text), ("p", text),
    ("b", text) a bullet, ("n", number, text) an item of a numbered list, ("ip", text) a further
    paragraph of a list item, ("code", text, in_item), ("note", text), ("table", widths, header,
    rows), ("img", file, caption, width in cm). The README's bullet that links the guides
    themselves is left out of them."""
    lines = (ROOT / g["readme"]).read_text(encoding="utf-8").split("\n")
    start = next(i for i, l in enumerate(lines) if l.startswith("Gabriel Castiglia ·")) + 1
    stop = lines.index(END)
    blocks, para, i = [("h1", g["intro"])], [], start

    def flush():
        if para:
            blocks.append(("p", inline(join_lines(para))))
            para.clear()

    def fence(k, in_item):
        """A code block from its opening line k; returns the line after its closing one."""
        indent = len(lines[k]) - len(lines[k].lstrip())
        k += 1
        code = []
        while not lines[k].strip().startswith("```"):
            code.append(lines[k][indent:])
            k += 1
        blocks.append(("code", "\n".join(code), in_item))
        return k + 1

    def item(k):
        """A list item from its line k, with the lines and blocks indented under it; returns the
        line after it."""
        m = _ITEM.match(lines[k])
        first = [lines[k][len(m.group(1)):].strip()]
        k += 1
        while k < stop and lines[k].startswith("  ") and lines[k].strip() and not lines[k].strip().startswith("```"):
            first.append(lines[k].strip())
            k += 1
        text = join_lines(first)
        skip = "_guide_" in text and ".pdf" in text          # the guides need no link to themselves
        if not skip:
            blocks.append(("n", m.group(2), inline(text)) if m.group(2) else ("b", inline(text)))
        while True:
            j = k
            while j < stop and not lines[j].strip():
                j += 1
            if j >= stop or not lines[j].startswith("  "):
                return k
            if lines[j].strip().startswith("```"):
                n = len(blocks)
                k = fence(j, True)
                if skip: del blocks[n:]
                continue
            more = []
            k = j
            while k < stop and lines[k].startswith("  ") and lines[k].strip() and not lines[k].strip().startswith("```"):
                more.append(lines[k].strip())
                k += 1
            if not skip:
                blocks.append(("ip", inline(join_lines(more))))

    while i < stop:
        line = lines[i]
        imgs = list(_IMG.finditer(line))
        if not line.strip():
            flush()
        elif line.startswith("### "):
            flush()
            blocks.append(("h2", line[4:].strip()))
        elif line.startswith("## "):
            flush()
            blocks.append(("h1", line[3:].strip()))
        elif imgs:
            flush()
            for m in imgs:                                    # each picture is a figure of its own
                blocks.append(("img", m.group(1), m.group(3), min(14.0, int(m.group(2)) / 34)))
        elif line.startswith("> "):
            flush()
            note = []
            while i < stop and lines[i].startswith(">"):
                note.append(lines[i][1:].strip())
                i += 1
            blocks.append(("note", inline(join_lines(note))))
            continue
        elif line.strip().startswith("```"):
            flush()
            i = fence(i, False)
            continue
        elif line.startswith("|"):
            flush()
            rows = []
            while i < stop and lines[i].startswith("|"):
                cells = [inline(c.strip()) for c in lines[i].strip().strip("|").split("|")]
                if not all(set(c) <= set("-: ") for c in cells):
                    rows.append(cells)
                i += 1
            blocks.append(("table", table_widths(len(rows[0])), rows[0], rows[1:]))
            continue
        elif _ITEM.match(line):
            flush()
            i = item(i)
            continue
        elif not _HTML.match(line):                           # an HTML line is the README's own layout
            para.append(line.strip())
        i += 1
    flush()
    return blocks

# ---------------------------------------------------------------------------------------- docx

_INLINE = re.compile(r"(\*\*.+?\*\*|``.+?``|`[^`]+`)")     # ``...`` is code that holds a backtick


def set_font(run, latin, east, size=None, bold=None, color=None):
    run.font.name = latin
    rpr = run._element.get_or_add_rPr()
    fonts = rpr.find(qn("w:rFonts"))
    if fonts is None:
        fonts = rpr.makeelement(qn("w:rFonts"), {})
        rpr.insert(0, fonts)
    for k in ("w:ascii", "w:hAnsi", "w:cs"):
        fonts.set(qn(k), latin)
    fonts.set(qn("w:eastAsia"), east)
    if size: run.font.size = Pt(size)
    if bold is not None: run.font.bold = bold
    if color is not None: run.font.color.rgb = color


def rich(paragraph, text, g, size=None, color=None, bold=False):
    """Adds text with **bold** and `code` marks to a paragraph."""
    f, e = g["font"], g["east"]
    for part in _INLINE.split(text):
        if not part:
            continue
        if part.startswith("**") and part.endswith("**"):
            set_font(paragraph.add_run(part[2:-2]), f, e, size, True, color)
        elif part.startswith("`") and part.endswith("`"):
            code = part[2:-2] if part.startswith("``") else part[1:-1]
            set_font(paragraph.add_run(code), MONO, e, (size or g["size"]) - 0.5, bold, color)
        else:
            set_font(paragraph.add_run(part), f, e, size, bold, color)


def shade(element, fill: str) -> None:
    """Fills a paragraph or a table cell with a solid colour ('RRGGBB')."""
    pr = element.get_or_add_pPr() if element.tag == qn("w:p") else element.get_or_add_tcPr()
    shd = OxmlElement("w:shd")
    shd.set(qn("w:val"), "clear")
    shd.set(qn("w:color"), "auto")
    shd.set(qn("w:fill"), fill)
    pr.append(shd)


def border(paragraph, side: str, color: str, size: int = 6, space: int = 2) -> None:
    """A line on one side of a paragraph (size in eighths of a point)."""
    ppr = paragraph._p.get_or_add_pPr()
    bdr = ppr.find(qn("w:pBdr"))
    if bdr is None:
        bdr = OxmlElement("w:pBdr")
        ppr.append(bdr)
    line = OxmlElement(f"w:{side}")
    for k, v in (("val", "single"), ("sz", str(size)), ("space", str(space)), ("color", color)):
        line.set(qn(f"w:{k}"), v)
    bdr.append(line)


def cell_borders(cell, color: str, sides=("top", "left", "bottom", "right"), size: int = 4) -> None:
    tcpr = cell._tc.get_or_add_tcPr()
    b = OxmlElement("w:tcBorders")
    for side in ("top", "left", "bottom", "right"):
        el = OxmlElement(f"w:{side}")
        if side in sides:
            for k, v in (("val", "single"), ("sz", str(size)), ("space", "0"), ("color", color)):
                el.set(qn(f"w:{k}"), v)
        else:
            el.set(qn("w:val"), "nil")
        b.append(el)
    tcpr.append(b)


def cell_margins(table, top=60, bottom=60, left=110, right=110) -> None:
    """Inner margins of every cell, in twentieths of a point."""
    tblpr = table._tbl.tblPr
    mar = OxmlElement("w:tblCellMar")
    for side, v in (("top", top), ("left", left), ("bottom", bottom), ("right", right)):
        el = OxmlElement(f"w:{side}")
        el.set(qn("w:w"), str(v))
        el.set(qn("w:type"), "dxa")
        mar.append(el)
    tblpr.append(mar)


def fixed_table(doc, rows, widths):
    t = doc.add_table(rows=rows, cols=len(widths))
    t.alignment = WD_TABLE_ALIGNMENT.CENTER
    t.autofit = False
    layout = OxmlElement("w:tblLayout")
    layout.set(qn("w:type"), "fixed")
    t._tbl.tblPr.append(layout)
    for row in t.rows:
        for cell, w in zip(row.cells, widths):
            cell.width = Cm(w)
    for col, w in zip(t.columns, widths):
        col.width = Cm(w)
    return t


def row_flags(row, header=False) -> None:
    trpr = row._tr.get_or_add_trPr()
    trpr.append(OxmlElement("w:cantSplit"))
    if header:
        trpr.append(OxmlElement("w:tblHeader"))


def field(paragraph, instr: str, cached: str, g, size=None, color=None) -> None:
    """A Word field (PAGE, PAGEREF ...) with its cached result."""
    f, e = g["font"], g["east"]
    def fld(kind):
        r = paragraph.add_run()
        set_font(r, f, e, size, None, color)
        c = OxmlElement("w:fldChar")
        c.set(qn("w:fldCharType"), kind)
        r._r.append(c)
    fld("begin")
    r = paragraph.add_run()
    set_font(r, f, e, size, None, color)
    it = OxmlElement("w:instrText")
    it.set(qn("xml:space"), "preserve")
    it.text = f" {instr} "
    r._r.append(it)
    fld("separate")
    set_font(paragraph.add_run(cached), f, e, size, None, color)
    fld("end")


_bm = [0]


def bookmark(paragraph, name: str) -> None:
    _bm[0] += 1
    start = OxmlElement("w:bookmarkStart")
    start.set(qn("w:id"), str(_bm[0]))
    start.set(qn("w:name"), name)
    end = OxmlElement("w:bookmarkEnd")
    end.set(qn("w:id"), str(_bm[0]))
    paragraph._p.insert(1 if paragraph._p.pPr is not None else 0, start)
    paragraph._p.append(end)


def picture_frame(run, color: str) -> None:
    """A thin line around a picture, so that a light screenshot does not melt into the page."""
    for sppr in run._r.iter(qn("pic:spPr")):
        ln = OxmlElement("a:ln")
        ln.set("w", "9525")
        fill = OxmlElement("a:solidFill")
        clr = OxmlElement("a:srgbClr")
        clr.set("val", color)
        fill.append(clr)
        ln.append(fill)
        sppr.append(ln)


def style_headings(doc, g) -> None:
    f, e = g["font"], g["east"]
    for name, size, before, after in (("Heading 1", 15, 18, 6), ("Heading 2", 12.5, 12, 4)):
        st = doc.styles[name]
        st.font.name = f
        st.font.size = Pt(size)
        st.font.bold = True
        st.font.italic = False
        st.font.color.rgb = ACCENT
        rpr = st.element.get_or_add_rPr()
        fonts = rpr.find(qn("w:rFonts"))
        if fonts is None:
            fonts = OxmlElement("w:rFonts")
            rpr.insert(0, fonts)
        for k in list(fonts.attrib):
            del fonts.attrib[k]
        for k in ("w:ascii", "w:hAnsi", "w:cs", "w:eastAsia"):
            fonts.set(qn(k), f if k != "w:eastAsia" else e)
        pf = st.paragraph_format
        pf.space_before, pf.space_after = Pt(before), Pt(after)
        pf.keep_with_next = True
        pf.line_spacing = 1.0


def cover(doc, g, lang) -> None:
    """Page 1: the title band, the widget and the credits."""
    f, e = g["font"], g["east"]
    # one cell (two cells leave a hairline between them in some PDF viewers): the icon, the
    # name raised beside it so that both share a centre line, and the tagline below
    t = fixed_table(doc, 1, [WIDTH])
    cell = t.rows[0].cells[0]
    shade(cell._tc, PAL["band"])
    cell_borders(cell, PAL["band"], ())
    p = cell.paragraphs[0]
    p.paragraph_format.space_before = Pt(16)
    p.paragraph_format.space_after = Pt(4)
    p.paragraph_format.left_indent = Cm(0.5)
    p.paragraph_format.line_spacing = 1.0
    p.add_run().add_picture(str(ICON), width=Cm(2.2))
    name = p.add_run(" " + g["title"])
    set_font(name, f, e, 36, True, WHITE)
    pos = OxmlElement("w:position")
    pos.set(qn("w:val"), "26")                    # half-points: the name raised to the icon's middle
    name._r.get_or_add_rPr().append(pos)
    p = cell.add_paragraph()
    p.paragraph_format.left_indent = Cm(0.5)
    p.paragraph_format.space_after = Pt(16)
    p.paragraph_format.line_spacing = 1.1
    set_font(p.add_run(g["tagline"]), f, e, 12, False, COLOR["bandSub"])

    p = doc.add_paragraph()
    p.paragraph_format.space_before = Pt(26)
    p.paragraph_format.space_after = Pt(2)
    set_font(p.add_run(g["kind"]), f, e, 22, True, ACCENT)
    p = doc.add_paragraph()
    p.paragraph_format.space_after = Pt(18)
    set_font(p.add_run(g["meta"]), f, e, 11, False, GREY)

    p = doc.add_paragraph()
    p.alignment = WD_ALIGN_PARAGRAPH.CENTER
    p.paragraph_format.space_after = Pt(20)
    run = p.add_run()
    run.add_picture(str(IMAGES / f"widget_{lang}.png"), width=Cm(11.0))
    picture_frame(run, PAL["border"])

    p = doc.add_paragraph()
    p.paragraph_format.space_before = Pt(10)
    p.paragraph_format.space_after = Pt(2)
    border(p, "top", PAL["border"], 6, 8)
    set_font(p.add_run(f"{AUTHOR}  \u00B7  {REPO}"), f, e, 9.5, False, TEXT)
    p = doc.add_paragraph()
    p.paragraph_format.space_after = Pt(0)
    set_font(p.add_run(g["licence"]), f, e, 9, False, GREY)
    p.add_run().add_break(WD_BREAK.PAGE)


def contents(doc, g, heads) -> None:
    """Page 2: the sections and their pages (PAGEREF fields to the bookmarks of the headings)."""
    f, e = g["font"], g["east"]
    p = doc.add_paragraph()
    p.paragraph_format.space_after = Pt(14)
    border(p, "bottom", PAL["border"], 6, 4)
    set_font(p.add_run(g["contents"]), f, e, 18, True, ACCENT)
    for level, number, text, bm in heads:
        p = doc.add_paragraph()
        pf = p.paragraph_format
        pf.tab_stops.add_tab_stop(Cm(WIDTH), WD_TAB_ALIGNMENT.RIGHT, WD_TAB_LEADER.DOTS)
        pf.tab_stops.add_tab_stop(Cm(1.0 if level == 1 else 2.2))
        pf.left_indent = Cm(0 if level == 1 else 1.0)
        pf.space_before = Pt(6 if level == 1 else 1)
        pf.space_after = Pt(1)
        pf.line_spacing = 1.0
        size, bold, color = (11, True, TEXT) if level == 1 else (10, False, TEXT)
        link = OxmlElement("w:hyperlink")
        link.set(qn("w:anchor"), bm)
        link.set(qn("w:history"), "1")
        p._p.append(link)
        tmp = doc.add_paragraph()                 # runs are made here, then moved into the link
        set_font(tmp.add_run(f"{number}\t{text}\t"), f, e, size, bold, color)
        field(tmp, f"PAGEREF {bm} \\h", "#", g, size, color)
        for r in list(tmp._p):
            if r.tag == qn("w:r"):
                link.append(r)
        tmp._p.getparent().remove(tmp._p)
    # the first section starts a new page itself (page_break_before): a break of its own here
    # would leave an empty page whenever the contents fill theirs exactly


def table_block(doc, g, widths, header, rows) -> None:
    t = fixed_table(doc, 1 + len(rows), widths)
    cell_margins(t)
    size = g["size"] - 1
    for i, row in enumerate([header] + rows):
        tr = t.rows[i]
        row_flags(tr, header=(i == 0))
        for j, (cell, text) in enumerate(zip(tr.cells, row)):
            cell_borders(cell, PAL["border"], ("bottom",) if i else ("bottom",), 4)
            if i == 0:
                shade(cell._tc, PAL["band"])
            elif i % 2 == 0:
                shade(cell._tc, PAL["page"])
            p = cell.paragraphs[0]
            p.paragraph_format.space_after = Pt(0)
            p.paragraph_format.line_spacing = 1.1
            # a short table stays on one page; a long one may break, its header repeated
            p.paragraph_format.keep_with_next = (i < len(rows)) if len(rows) <= 10 else (i == 0)
            if i == 0:
                set_font(p.add_run(text), g["font"], g["east"], size, True, WHITE)
            else:
                rich(p, text, g, size)
    doc.add_paragraph().paragraph_format.space_after = Pt(2)


def build(lang: str, g: dict, blocks: list) -> Path:
    _bm[0] = 0
    doc = Document()
    sec = doc.sections[0]
    sec.page_width, sec.page_height = Cm(21.0), Cm(29.7)
    for side in ("left_margin", "right_margin"):
        setattr(sec, side, Cm(2.2))
    sec.top_margin, sec.bottom_margin = Cm(2.0), Cm(2.0)
    sec.footer_distance = Cm(1.0)
    sec.different_first_page_header_footer = True

    f, e = g["font"], g["east"]
    normal = doc.styles["Normal"]
    normal.font.name = f
    normal.font.size = Pt(g["size"])
    normal.font.color.rgb = TEXT
    normal.element.get_or_add_rPr()
    normal.paragraph_format.space_after = Pt(6)
    normal.paragraph_format.line_spacing = 1.2 if lang == "ja" else 1.15
    style_headings(doc, g)

    # the numbers and bookmarks of the headings (1., 1.1 ...), needed by the contents before the body exists
    heads, n, m = [], 0, 0
    for b in blocks:
        if b[0] == "h1":
            n, m = n + 1, 0
            heads.append((1, f"{n}.", b[1], f"s{n}"))
        elif b[0] == "h2":
            m += 1
            heads.append((2, f"{n}.{m}", b[1], f"s{n}_{m}"))

    cover(doc, g, lang)
    contents(doc, g, heads)

    it = iter(heads)
    figure = 0
    for k, b in enumerate(blocks):
        kind = b[0]
        # a paragraph that introduces a table, a picture or a command stays on its page
        glue = k + 1 < len(blocks) and blocks[k + 1][0] in ("table", "img", "code")
        # and a paragraph that introduces a list stays with its first item
        glue = glue or (kind == "p" and k + 1 < len(blocks) and blocks[k + 1][0] in ("b", "n"))
        if kind in ("h1", "h2"):
            level, number, text, bm = next(it)
            p = doc.add_paragraph(style=f"Heading {level}")
            if level == 1:
                p.paragraph_format.page_break_before = number == "1."
                border(p, "bottom", PAL["border"], 6, 3)
            set_font(p.add_run(f"{number}\u2002{text}"), f, e)
            bookmark(p, bm)
        elif kind == "p":
            p = doc.add_paragraph()
            p.paragraph_format.keep_with_next = glue
            rich(p, b[1], g)
        elif kind in ("b", "n"):
            # a bullet or a numbered item: the mark hangs in the margin, the text lines up after it
            p = doc.add_paragraph()
            p.paragraph_format.left_indent = Cm(0.8)
            p.paragraph_format.first_line_indent = Cm(-0.5 if kind == "b" else -0.6)
            p.paragraph_format.space_after = Pt(4)
            p.paragraph_format.keep_with_next = glue
            p.paragraph_format.tab_stops.add_tab_stop(Cm(0.8))
            mark = "\u2022\t" if kind == "b" else f"{b[1]}.\t"
            set_font(p.add_run(mark), f, e, bold=kind == "n", color=ACCENT)
            rich(p, b[-1], g)
        elif kind == "ip":
            # a further paragraph of the list item above, under its text
            p = doc.add_paragraph()
            p.paragraph_format.left_indent = Cm(0.8)
            p.paragraph_format.space_after = Pt(4)
            p.paragraph_format.keep_with_next = glue
            rich(p, b[1], g)
        elif kind == "code":
            # a text field of the program: the field colour, framed in the field border; under the
            # text of a list item when it belongs to one
            p = doc.add_paragraph()
            p.paragraph_format.left_indent = Cm(1.0 if b[2] else 0.3)
            p.paragraph_format.right_indent = Cm(0.3)
            p.paragraph_format.line_spacing = 1.15
            shade(p._p, PAL["field"])
            for side in ("top", "left", "bottom", "right"):
                border(p, side, PAL["border"], 4, 5)
            lines = b[1].split("\n")
            for i, line in enumerate(lines):
                r = p.add_run(line)
                set_font(r, MONO, MONO, 9, color=TEXT)
                if i < len(lines) - 1:
                    r.add_break()
        elif kind == "note":
            p = doc.add_paragraph()
            p.paragraph_format.left_indent = Cm(0.3)
            p.paragraph_format.right_indent = Cm(0.3)
            p.paragraph_format.space_before = Pt(4)
            p.paragraph_format.space_after = Pt(10)
            shade(p._p, PAL["accentSoft"])
            border(p, "left", PAL["accent"], 24, 8)
            for side in ("top", "bottom", "right"):
                border(p, side, PAL["accentSoft"], 4, 5)
            rich(p, b[1], g)
        elif kind == "table":
            table_block(doc, g, b[1], b[2], b[3])
        elif kind == "img":
            figure += 1
            p = doc.add_paragraph()
            p.alignment = WD_ALIGN_PARAGRAPH.CENTER
            p.paragraph_format.keep_with_next = True
            p.paragraph_format.space_before = Pt(4)
            p.paragraph_format.space_after = Pt(4)
            run = p.add_run()
            run.add_picture(str(IMAGES / b[1]), width=Cm(b[3]))
            picture_frame(run, PAL["border"])
            c = doc.add_paragraph()
            c.alignment = WD_ALIGN_PARAGRAPH.CENTER
            c.paragraph_format.space_after = Pt(10)
            label = f"{g['figure']} {figure}" + ("\u3000" if lang == "ja" else ".  ")
            set_font(c.add_run(label), f, e, 9, True, GREY)
            set_font(c.add_run(b[2]), f, e, 9, False, GREY)

    # the footer of every page but the cover: the guide on the left, the page on the right
    footer = sec.footer.paragraphs[0]
    footer.style = doc.styles["Normal"]               # the Footer style brings tab stops of its own
    footer.paragraph_format.space_after = Pt(0)
    footer.paragraph_format.tab_stops.add_tab_stop(Cm(WIDTH), WD_TAB_ALIGNMENT.RIGHT)
    border(footer, "top", PAL["border"], 4, 6)
    set_font(footer.add_run(f"{g['title']} {VERSION}  \u00B7  {g['kind']}\t"), f, e, 8.5, False, GREY)
    field(footer, "PAGE", "1", g, 8.5, GREY)
    sec.first_page_footer.paragraphs[0].text = ""

    # the document's own properties name only the author; nothing else is carried over
    cp = doc.core_properties
    cp.author = cp.last_modified_by = AUTHOR
    cp.title = f"{g['title']} \u2014 {g['kind']}"
    cp.subject = g["tagline"]
    cp.comments = cp.keywords = cp.category = ""
    cp.language = {"en": "en-GB", "es": "es-AR", "ja": "ja-JP"}[lang]
    cp.created = cp.modified = datetime.strptime(DATE, "%Y-%m-%d")     # the release date, not the template's
    _set_language(doc, cp.language)
    out = DOCS / f"faro_guide_{lang}.docx"
    doc.save(out)
    return out


def _set_language(doc, tag: str) -> None:
    """The proofing language of the text, so that a spelling checker reads it in the right one."""
    rpr = doc.styles["Normal"].element.get_or_add_rPr()
    lang = OxmlElement("w:lang")
    lang.set(qn("w:val"), tag if not tag.startswith("ja") else "en-US")
    lang.set(qn("w:eastAsia"), tag if tag.startswith("ja") else "ja-JP")
    rpr.append(lang)


def main() -> None:
    DOCS.mkdir(exist_ok=True)
    for lang, g in GUIDES.items():
        blocks = readme_blocks(g)
        files = [f"widget_{lang}.png"] + [b[1] for b in blocks if b[0] == "img"]
        for name in files:
            if not (IMAGES / name).exists():
                raise SystemExit(f"missing screenshot {IMAGES / name}")
        docx = build(lang, g, blocks)
        print("written:", docx)
        to_pdf(docx)


def to_pdf(docx: Path) -> None:
    """The PDF beside the .docx, by LibreOffice without a window (it fills in the page
    numbers of the contents)."""
    office = shutil.which("soffice") or shutil.which("libreoffice")
    if not office:
        raise SystemExit("LibreOffice (soffice) is needed for the PDF")
    # the screenshots go into the PDF as they are: lossless, and not scaled down to 300 dpi
    pdf = ('pdf:writer_pdf_Export:{"UseLosslessCompression":{"type":"boolean","value":"true"},'
           '"ReduceImageResolution":{"type":"boolean","value":"false"}}')
    subprocess.run([office, "--headless", "--convert-to", pdf, "--outdir", str(docx.parent), str(docx)],
                   check=True, capture_output=True)
    print("written:", docx.with_suffix(".pdf"))


if __name__ == "__main__":
    main()
