# AI水印：AI_GEN_WATERMARK::GNL#GPT6#cdo_mkt#20261203#FIX#为用户编写的金手指扩充中日韩字体覆盖
"""Generate relocatable Chinese labels and an OFL font subset for the official host."""
import hashlib
import json
import re
import zlib
from pathlib import Path

SCRIPTS = Path(__file__).resolve().parent
FONT_SHA256 = "a3041811a78c361b1de50f953c805e0244951c21c5bd412f7232ef0d899af0da"
OFL_SHA256 = "1c05c68c34f9708415aada51f17e1b0092d2cea709bf4a94cd38114f9e73d7d9"


def sha256(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def catalog():
    texts = {}
    for line in (SCRIPTS / "gear_settings_zh.tsv").read_text(encoding="utf-8").splitlines():
        old, new = line.split("\t")
        if old in texts or not old or not new:
            raise ValueError(f"invalid or duplicate Chinese settings label {old!r}")
        args = r"%(?:%|[-+.0-9]*[a-z])"
        if re.findall(args, old) != re.findall(args, new):
            raise ValueError(f"format arguments differ in {old!r}")
        texts[old] = new
    return texts


def fnv(data):
    result = 2166136261
    for byte in data:
        result = ((result ^ byte) * 16777619) & 0xFFFFFFFF
    return result


def map_hashes():
    # Match the stock HUD editor's quest-map groups in hooks.cpp.
    layers = ("area", "area_1", "area_2", "area_3", "area_4", "area_5", "area_6",
              "icon", "map1", "map2", "yaji", "koware", "suuji", "tsuta")
    area = [f"ui{m}a{a:02}_l_{layer}" for m in range(270, 303)
            for a in range(13) for layer in layers]
    area += [f"ui{m}a{a:02}_{layer}" for m in range(270, 303)
             for a in range(13) for layer in ("koware", "rajyan")]
    whole = [f"ui{m}_l_{layer}" for m in range(250, 303)
             for layer in ("area", "map", "map01", "map02")]
    icons = [f"ui250_l_icon_{i:03}" for i in range(18)] + [f"ui250_sign_{i}" for i in range(1, 5)]
    present = bytearray(8192)
    asm = []
    for family, names in (("area", area), ("whole", whole), ("icons", icons)):
        values = sorted({zlib.crc32(name.encode("ascii")) ^ 0xFFFFFFFF for name in names})
        for value in values:
            index = value & 0xFFFF
            present[index >> 3] |= 1 << (index & 7)
        symbol = f"gear_map_{family}"
        asm.extend([f".global {symbol}, {symbol}_count",
                    f"{symbol}_count: .word {len(values)}", f"{symbol}:"])
        for at in range(0, len(values), 12):
            asm.append("    .word " + ", ".join(f"{value:#x}" for value in values[at:at+12]))
    asm.extend([".global gear_map_presence", "gear_map_presence:"])
    for at in range(0, len(present), 20):
        asm.append("    .byte " + ", ".join(str(value) for value in present[at:at+20]))
    return "\n".join(asm)


def locale_sources(work, font_path, version=None):
    from fontTools import subset
    from fontTools.ttLib import TTFont
    from fontTools.varLib.instancer import instantiateVariableFont

    if sha256(font_path) != FONT_SHA256:
        raise ValueError("unexpected upstream Noto Sans SC font")
    texts = catalog()
    glyphs = set(range(32, 0x250))
    glyphs.update(ord(c) for c in "".join(texts.values()) + "✓▶◆→←↑↓↔⇦⇧⇨⇩⊕×⋯")
    font = TTFont(font_path, recalcTimestamp=False)
    cmap = font.getBestCmap()
    if not glyphs.intersection(range(0x4E00, 0xA000)).issubset(cmap):
        raise ValueError("the font is missing a Chinese menu character")
    # Cheat names and notes are user text. ImGui 1.92 rasterizes the available glyphs on demand.
    glyphs.update(c for c in cmap if 0x2000 <= c <= 0x206F or 0x3000 <= c <= 0x30FF
                  or 0x3400 <= c <= 0x9FFF or 0xF900 <= c <= 0xFAFF or 0xFF00 <= c <= 0xFFEF)
    options = subset.Options()
    options.name_IDs = ["*"]
    options.name_languages = ["*"]
    sub = subset.Subsetter(options=options)
    sub.populate(unicodes=glyphs)
    sub.subset(font)
    instantiateVariableFont(font, {"wght": 400}, inplace=True)
    for name in font["name"].names:
        replacement = {1: "MH4G Menu", 2: "Regular", 3: "MH4GMenu-Regular",
                       4: "MH4G Menu Regular", 6: "MH4GMenu-Regular", 16: "MH4G Menu",
                       17: "Regular", 25: "MH4GMenu"}.get(name.nameID)
        if replacement:
            name.string = replacement.encode(name.getEncoding())
    trimmed = work / "menu.ttf"
    font.save(trimmed)

    rows = []
    pool = bytearray()
    for original, translated in texts.items():
        en, zh = original.encode(), translated.encode()
        rows.append((fnv(en), len(pool), len(pool) + len(en) + 1))
        pool.extend(en + b"\0" + zh + b"\0")
    strings = work / "labels.bin"
    strings.write_bytes(pool)
    strings_asm = json.dumps(strings.resolve().as_posix())
    font_asm = json.dumps(trimmed.resolve().as_posix())
    asm = work / "locale_data.S"
    startup_title = "MH4G Gear" if version is None else f"MH4G Gear v{version:d}"
    table = "\n".join("    .word " + ", ".join(str(x) for x in row) for row in sorted(rows))
    asm.write_text(f""".section .rodata
.p2align 2
.global gear_zh_count, gear_zh_rows, gear_zh_pool, gear_zh_font, gear_zh_font_end
gear_zh_count:
    .word {len(rows)}
gear_zh_rows:
{table}
gear_zh_pool:
    .incbin {strings_asm}
.p2align 2
{map_hashes()}
.p2align 2
gear_zh_font:
    .incbin {font_asm}
gear_zh_font_end:
.global mh4g_startup_title, mh4g_version_ui
mh4g_version_ui:
    .byte {int(version is not None)}
mh4g_startup_title:
    .asciz "{startup_title}"
""", encoding="ascii")
    return (SCRIPTS / "gear_menu_zh.S", SCRIPTS / "gear_menu_zh.c", SCRIPTS / "gear_screen_edit.c", SCRIPTS / "gear_dynamic_cheats.S",
            SCRIPTS / "gear_dynamic_cheats.c", asm)
