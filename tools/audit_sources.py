"""
Faro -- audits the source tree before it is published.
Copyright (C) 2026 Gabriel Castiglia. Licensed under the GNU GPL, version 2 only.
Date: December 14, 2026
SPDX-License-Identifier: GPL-2.0-only

    python3 tools/audit_sources.py [root]

  1. every source file carries the copyright and licence header (GPL-2.0-only, SPDX);
  2. comments are in English: outside the translated files (ui_strings.h, make_guide.py, the
     READMEs, the changelogs, the desktop entry and the AppStream data), no Japanese
     characters and no Spanish accented letters;
  3. line endings: LF only;
  4. no word of the Windows build (faro.exe, %APPDATA%, the setup program...);
  5. the version is written only in src/version.h, and its numbers and string agree (the
     self-test's example data is exempt);
  6. every string id of the enum has a text in all three languages;
  7. its printf conversions (%s, %d...) are the same, in the same order, in all three: the text is
     a format string the compiler does not see;
  8. no dead code: every function defined in src/ is used somewhere else (called, or handed
     over as a callback), every function declared in src/faro.h is defined, and every global
     it declares is used. The check calibrates itself first on two made-up files, one with a
     used function and one with an unused one.
Exit 0 = clean.
"""

import re
import sys
from pathlib import Path

ROOT = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).resolve().parent.parent
TEXT = {".c", ".h", ".py", ".sh", ".xml", ".in", ".desktop", ".svg", ".md", ""}
NEEDS_AUTHOR = {".c", ".h", ".py", ".sh", ".in", ".desktop", ".svg"}   # and Makefile, .gitignore
WINDOWS = re.compile(r"[Ff]aro\.exe|%APPDATA%|%LOCALAPPDATA%|Faro-Setup|Inno Setup|File Explorer|SmartScreen")
SKIP = {"probes.h"}                       # made by tools/embed_probes.py
TRANSLATED = {"ui_strings.h", "make_guide.py", "README.md", "README.es.md", "README.ja.md",
              "CHANGELOG.md", "CHANGELOG.es.md", "CHANGELOG.ja.md",
              "io.github.gabriel_castiglia.Faro.desktop",
              "io.github.gabriel_castiglia.Faro.metainfo.xml.in"}   # text in three languages
VERSION_EXEMPT = {"version.h", "selftest.c"}

JAPANESE = "[" + chr(0x3040) + "-" + chr(0x30FF) + chr(0x4E00) + "-" + chr(0x9FFF) + "]"
SPANISH = "[" + "".join(chr(c) for c in (0xE1, 0xE9, 0xED, 0xF3, 0xFA, 0xF1, 0xC1, 0xC9, 0xCD, 0xD3, 0xDA, 0xD1, 0xBF, 0xA1)) + "]"

problems = []


def fail(msg):
    problems.append(msg)


files = [p for p in ROOT.rglob("*") if p.is_file() and p.suffix.lower() in TEXT
         and not {"build", "out", ".git", "vendor"} & set(p.parts)
         and (p.suffix or p.name in {"Makefile", ".gitignore"})]
for p in files:
    rel = p.relative_to(ROOT)
    raw = p.read_bytes()
    text = raw.decode("utf-8")

    if p.name not in SKIP and (p.suffix.lower() in NEEDS_AUTHOR or p.name in {"Makefile", ".gitignore"}):
        # the AppStream data is CC0, as AppStream asks; everything else GPL-2.0-only
        spdx = "SPDX-License-Identifier: CC0-1.0" if p.name.endswith(".metainfo.xml.in") else "SPDX-License-Identifier: GPL-2.0-only"
        if not ("Copyright (C) 2026 Gabriel Castiglia" in text and spdx in text):
            fail(f"{rel}: no copyright and licence header")

    if p.name not in SKIP and p.name != "audit_sources.py":
        for n, line in enumerate(text.splitlines(), 1):
            if WINDOWS.search(line):
                fail(f"{rel}:{n}: a word of the Windows build: {WINDOWS.search(line).group(0)}")

    if b"\r" in raw:
        fail(f"{rel}: CR in a text file")

    if p.name not in TRANSLATED | SKIP and p.suffix.lower() != ".xml":
        for n, line in enumerate(text.splitlines(), 1):
            if re.search(JAPANESE, line):
                fail(f"{rel}:{n}: Japanese text outside the translated files")
            if re.search(SPANISH, line):
                fail(f"{rel}:{n}: Spanish text outside the translated files")

# versions
src = ROOT / "src"
vh = (src / "version.h").read_text(encoding="utf-8")
num = lambda k: re.search(rf"#define {k}\s+(\d+)", vh).group(1)
v_num = ".".join(num(k) for k in ("FARO_VER_MAJOR", "FARO_VER_MINOR", "FARO_VER_PATCH"))
v_str = re.search(r'#define FARO_VERSION_STR\s+"([\d.]+)"', vh).group(1)
if v_num != v_str:
    fail(f"version.h disagrees with itself: numbers {v_num}, string {v_str}")
# the AppStream release history names the earlier versions, each with its date: those are history,
# not the current version (which is @VERSION@ there)
_PAST_RELEASE = re.compile(r'<release version="\d+\.\d+\.\d+" date="\d{4}-\d\d-\d\d">')
for f in [p for p in files if p.name not in VERSION_EXEMPT and p.suffix in {".c", ".h", ".in", ".desktop", ".sh"}]:
    if re.search(r'\b\d+\.\d+\.\d+\b', _PAST_RELEASE.sub("", f.read_text(encoding="utf-8"))):
        fail(f"{f.relative_to(ROOT)}: a version written by hand (it belongs in src/version.h)")

# string table completeness
ui = (src / "ui_strings.h").read_text(encoding="utf-8")
enum_body = re.search(r"enum \{\s*(S_[A-Z0-9_]+) = 0,(.*?)S_COUNT", ui, re.S)
ids = [enum_body.group(1)] + re.findall(r"S_[A-Z0-9_]+", enum_body.group(2))
columns = ui.split("/* ------------------------------------------------------------------ ")[1:]
if len(columns) != 3:
    fail(f"string table: {len(columns)} language columns, expected 3")
for col in columns:
    name = col.split()[0]
    have = set(re.findall(r"\[(S_[A-Z0-9_]+)\]\s*=", col))
    missing = [i for i in ids if i not in have]
    extra = sorted(have - set(ids))
    if missing:
        fail(f"string table {name}: missing {missing}")
    if extra:
        fail(f"string table {name}: not in the enum {extra}")

# the conversions of each text: they are read by printf in the order of the arguments
CONVERSION = re.compile(r"%[-+ #0]*\d*(?:\.\d+)?(?:hh|h|ll|l)?[a-zA-Z%]")


def conversions(column: str) -> dict:
    """id -> the conversions of its text, from one language of the table."""
    entries = re.findall(r'\[(S_[A-Z0-9_]+)\]\s*=((?:\s*L?"(?:[^"\\]|\\.)*")+)', column)
    return {i: CONVERSION.findall("".join(re.findall(r'"((?:[^"\\]|\\.)*)"', text))) for i, text in entries}


by_column = [(col.split()[0], conversions(col)) for col in columns]
if not any(by_column[0][1].values()):
    fail("string table: no conversion found at all: the check does not read the table")
for name, conv in by_column[1:]:
    for i, want in by_column[0][1].items():
        if conv.get(i, want) != want:
            fail(f"string table {name}: {i} has {conv[i]}, English has {want}")

# dead code


def code_only(text: str) -> str:
    """C source without comments, string literals and character literals, which may name a
    function without using it."""
    out, i, n = [], 0, len(text)
    while i < n:
        c = text[i]
        if text.startswith("/*", i):
            i = text.index("*/", i + 2) + 2
        elif text.startswith("//", i):
            i = text.find("\n", i)
            i = n if i < 0 else i
        elif c in "\"'":
            j = i + 1
            while text[j] != c:
                j += 2 if text[j] == "\\" else 1
            out.append(c + c)
            i = j + 1
        else:
            out.append(c)
            i += 1
    return "".join(out)


DEFINITION = re.compile(r"^[A-Za-z_][\w \t\*]*?\b([A-Za-z_]\w*)\s*\(([^;{}]*)\)\s*\{", re.M)
PROTOTYPE = re.compile(r"^(?!extern)(?!#)[A-Za-z_][^;{}\n]*\([^;{}]*\);", re.M)


def unused(sources: dict) -> list:
    """Functions defined in "sources" (name -> C text) that nothing else names. A header's
    prototypes are not uses; its macros are (TR calls trv)."""
    code = {k: PROTOTYPE.sub("", code_only(v)) if k.endswith(".h") else code_only(v) for k, v in sources.items()}
    everything = "\n".join(code.values())
    defined = [m.group(1) for c in code.values() for m in DEFINITION.finditer(c)]
    return [d for d in defined if d != "main" and len(re.findall(rf"\b{d}\b", everything)) < 2]


# calibration: a known answer first, or the check proves nothing
_probe = {"a.c": 'int used(void) { return 1; }\nint idle(void)\n{\n\treturn "used()"[0];\n}\n'
                 'int viaMacro(int x)\n{\n\treturn x;\n}\nint main(void)\n{\n\treturn USE(); /* idle() */\n}\n',
          "a.h": "int used(void);\nint idle(void);\nint viaMacro(int x);\n#define USE() viaMacro(used())\n"}
if unused(_probe) != ["idle"]:
    fail(f"dead-code check is not calibrated: {unused(_probe)} instead of ['idle']")
else:
    c_files = {p.name: p.read_text(encoding="utf-8") for p in sorted(src.glob("*.c"))}
    header_text = (src / "faro.h").read_text(encoding="utf-8")
    # the header's macros count as uses (TR calls trv); it defines no function itself
    for name in unused({**c_files, "faro.h": header_text}):
        fail(f"src: function {name} is defined but never used")
    header = code_only(header_text)
    body = "\n".join(code_only(t) for t in c_files.values())
    defined = {m.group(1) for t in c_files.values() for m in DEFINITION.finditer(code_only(t))}
    for name in re.findall(r"^(?!extern)[A-Za-z_][\w \t\*]*?\b([A-Za-z_]\w*)\s*\([^;{}()]*\);", header, re.M):
        if name not in defined:
            fail(f"src/faro.h: {name} is declared but not defined")
    globals_ = re.findall(r"^extern [^;(]*?\b(\w+)\s*(?:\[[^\]]*\])?;", header, re.M)
    globals_ += re.findall(r"^extern [^;(]*\(\s*\*\s*(\w+)\s*\)", header, re.M)     # pointers to functions
    for name in globals_:
        if len(re.findall(rf"\b{name}\b", body)) < 2:
            fail(f"src/faro.h: global {name} is not used")

print(f"audited {len(files)} files under {ROOT}")
for p in problems:
    print("  FAIL", p)
print("  CLEAN" if not problems else f"  {len(problems)} problem(s)")
sys.exit(1 if problems else 0)
