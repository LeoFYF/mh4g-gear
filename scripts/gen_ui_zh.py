#!/usr/bin/env python3
"""Makes app_native/ui_zh_table.inc: {"English", "中文"}, rows for ui_zh.cpp.
Sources: scripts/gear_settings_zh.tsv (English<TAB>中文, the Android menu's) then app_native/pc/ui_zh_pc.tsv (the PC's own, wins).
A PC key ending in an ellipsis (U+2026) is a prefix of exactly one English text of the PC sources (resolved here).
Both files' text may use \\n for a new line."""
import re, sys, pathlib
root = pathlib.Path(__file__).resolve().parent.parent
app = root / "app_native"

def lits(s): return "".join(re.findall(r'"((?:[^"\\]|\\.)*)"', s))
LIT = r'(?:"(?:[^"\\]|\\.)*"\s*)+'
def english_texts():
    out = set()
    for f in ["pc/pc_launcher.cpp", "pc/pc_files.cpp", "pc/pc_main.cpp", "pc/pc_builder.cpp", "pc/pc_updates.cpp",
              "pc/pc_crash.cpp", "pc/pc_input.cpp", "settings_panel.cpp"]:
        t = (app / f).read_text(encoding="utf8")
        for m in re.finditer(r'\b(?:T|say|L|en_es|tr)\(\s*(' + LIT + r')', t):
            out.add(lits(m.group(1)))
        for m in re.finditer(r'\bui_pick\(\s*[^,"()]+(?:\(\))?\s*,\s*' + LIT + r',\s*(' + LIT + r')', t):
            out.add(lits(m.group(1)))
        for m in re.finditer(r'\bes\s*\?\s*(' + LIT + r'):\s*(' + LIT + r')', t):
            out.add(lits(m.group(2)))
    return sorted(out)

def unesc(s):
    return re.sub(r'\\(.)', lambda m: {'n': '\n', 't': '\t'}.get(m.group(1), m.group(1)), s)

def load(p, texts=None):
    d = {}
    for n, line in enumerate(p.read_text(encoding="utf8").splitlines(), 1):
        if not line.strip() or line.startswith("#"): continue
        parts = line.split("\t")
        if len(parts) != 2: sys.exit(f"{p}:{n}: need English<TAB>Chinese")
        en, zh = parts
        if texts is not None and not en.endswith('\u2026'): en = unesc(en)
        if en.endswith("\u2026"):
            pre = en[:-1]
            hits = [t for t in texts if t.startswith(pre)]
            if len(hits) != 1: sys.exit(f"{p}:{n}: prefix {pre!r} matches {len(hits)}")
            en = unesc(hits[0])
        d[en] = zh
    return d

table = load(root / "scripts" / "gear_settings_zh.tsv")
table.update(load(app / "pc" / "ui_zh_pc.tsv", english_texts()))
def esc(s):
    return s.replace("\\", "\\\\").replace('"', '\\"').replace("\n", "\\n")
rows = "".join('    {"%s", "%s"},\n' % (esc(k), esc(v.replace("\\n", "\n"))) for k, v in sorted(table.items()))
(app / "ui_zh_table.inc").write_text("// Made by scripts/gen_ui_zh.py: do not edit.\n" + rows, encoding="utf8")
print(len(table), "texts")
