"""Check the Japanese single-screen address table against two locally supplied updates."""
import argparse
import hashlib
import json
import struct
import sys
from collections import Counter
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
CONFIG = ROOT / "mh4n/config"
sys.path.insert(0, str(ROOT / "mh4n/tools"))
import version_map


def require(condition, message):
    if not condition:
        raise ValueError(message)


def image(code, version):
    require(hashlib.sha1(code).hexdigest() == version["code_sha1"], "update code does not match " + version["name"])
    segments = {k: tuple(int(a, 0) for a in v) for k, v in version["segments"].items()}
    text, rodata, bss = (segments[name] for name in ("text", "rodata", "bss"))
    return version_map.Image(text[0], code, sum(text), (rodata[0], sum(bss)))


def pointers(code, value, start, stop):
    """Aligned occurrences of a pointer, returned as guest addresses."""
    needle = struct.pack("<I", value)
    offset = start - code.base
    while (offset := code.code.find(needle, offset, stop - code.base)) >= 0:
        if offset % 4 == 0:
            yield code.base + offset
        offset += 1


def verify_fields(jpn):
    # Decode ARM immediate-offset transfers at the original game's access sites.
    # (pc, base register, value register, offset, load, byte)
    accesses = (
        (0x002879E4, 0, 0, 0, True, False),
        (0x002879EC, 0, 7, 0x100, True, False),    # sMhLayout -> uLayout
        (0x00AECB20, 0, 0, 0x160, True, False),    # group count and list
        (0x00AECB34, 4, 1, 0x154, True, False),
        (0x00AED39C, 12, 12, 0, True, False),      # group name hash
        (0x00ACE244, 0, 4, 0x44, True, False),     # visibility and target flags
        (0x00AECD1C, 4, 0, 0x44, False, False),
        (0x00ACF25C, 0, 1, 0x18, False, False),    # draw priority
        (0x00ACF414, 0, 1, 0x42, False, True),     # dirty byte
        (0x00ACFA64, 1, 2, 0x0C, False, False),   # pane -> node
        (0x00ACFA78, 1, 3, 0x08, True, False),
        (0x00ACFA80, 1, 3, 0x10, True, False),
        (0x00ACFA98, 2, 4, 0x12, False, True),
        (0x00ACF4BC, 5, 3, 0x83C, False, False),  # cDraw object constants
        (0x00ADCEB8, 5, 0, 8, True, False),        # shader and viewport constants
        (0x00ADCEC0, 0, 0, 0x614, True, False),
        (0x00ADCEC4, 0, 0, 0x14, True, False),
        (0x00ADCED4, 5, 0, 0x18, True, False),     # allocation end and cursor
        (0x00ADCEF4, 5, 3, 0x14, True, False),
        (0x00ADCEFC, 5, 1, 0x14, False, False),
        (0x00ADCF00, 5, 3, 0x824, False, False),  # viewport constant buffer
        (0x00ADCF04, 5, 0, 0x188, True, False),   # dirty flag
        (0x00ADCF10, 5, 1, 0x188, False, False),
        (0x0019EF94, 5, 0, 0, True, False),        # sGameControl and mode
        (0x0019EF98, 0, 0, 0x2B, True, True),
        (0x0028F44C, 5, 0, 0x1F8, False, True),   # prompt kinds
        (0x0028F478, 5, 0, 0x1FA, False, True),
    )
    for pc, base, reg, offset, load, byte in accesses:
        w = jpn.word(pc)
        require((w & 0x0F800000) == 0x05800000, f"unexpected memory instruction at {pc:#x}")
        actual = ((w >> 16) & 15, (w >> 12) & 15, w & 0xfff, bool(w & (1 << 20)), bool(w & (1 << 22)))
        require(actual == (base, reg, offset, load, byte), f"unexpected field access at {pc:#x}: {actual}")
    for pc, reg, value in ((0x002879D4, 0, 0x01037EA0), (0x0019EF90, 5, 0x00F976B8),
                           (0x0028F43C, 5, 0x0107BFB8)):
        w = jpn.word(pc)
        require((w & 0x0fff0000) == 0x059f0000 and (w >> 12) & 15 == reg
                and jpn.word(pc + 8 + (w & 0xfff)) == value, f"wrong singleton literal at {pc:#x}")
    print(f"Japanese field accesses: {len(accesses)} ARM loads/stores and three singleton literals")


def verify_images(usa_code, jpn_code):
    catalog = json.loads((CONFIG / "versions.json").read_text(encoding="utf-8"))["versions"]
    usa = image(usa_code, next(v for v in catalog if v.get("target")))
    jap_catalog = json.loads((CONFIG / "mh4g-jpn-zh-onescreen-versions.json").read_text(encoding="utf-8"))
    jpn = image(jpn_code, jap_catalog["versions"][0])
    shifts = version_map.Shifts.load(CONFIG / "shifts/mh4g-jpn-zh-onescreen.txt")
    funcs = {f.addr: f for f in version_map.load_functions(CONFIG / "functions.tsv")}

    # Each complete drawing function has the same instructions, after relocation,
    # and independent call sites must lead to that exact mapped entry.
    targets = {0x00ae65a4, 0x00ae655c, 0x00ae6b78, 0x005deb68, 0x00bfcfd8}
    branches = {t: Counter() for t in targets}
    for start, end, delta in shifts.intervals:
        for pc in range((start + 3) & ~3, end - 3, 4):
            insn = usa.word(pc)
            if not version_map._arm_branch(insn):
                continue
            dest = version_map._arm_target(insn, pc)
            if dest not in targets:
                continue
            other = jpn.word(pc + delta)
            require(version_map._arm_branch(other), f"branch type differs at {pc:#x}")
            branches[dest][version_map._arm_target(other, pc + delta)] += 1
    for target in sorted(targets):
        destination = shifts.translate(target)
        f = funcs[target]
        require(destination is not None and version_map.compare(
            usa, jpn, target, destination, f.size, f.thumb) is not None, f"function mismatch at {target:#x}")
        refs = branches[target]
        require(set(refs) == {destination} and refs[destination] >= 2, f"ambiguous callers of {target:#x}")
        print(f"{target:08x} -> {destination:08x}: {f.size} function bytes, {refs[destination]} mapped branches")

    for target in (0x01057534, 0x0109cdc8, 0x00fb6b7c, 0x010571d4, 0x00fb83e8):
        refs = Counter(jpn.word(other) for loc in pointers(usa, target, usa.base, usa.text_end)
                       if (other := shifts.translate(loc)) is not None)
        destination = shifts.translate(target)
        require(destination and set(refs) == {destination} and refs[destination] >= 2,
                f"inconsistent data pointers for {target:#x}: {refs}")
        print(f"{target:08x} -> {destination:08x}: {refs[destination]} matching mapped literal slots")

    # sMhMain::frame differs internally. Match its virtual slot using four
    # independently mapped neighbors rather than extrapolating function shifts.
    frame = 0x00af5250
    slots = list(pointers(usa, frame, usa.data[0], usa.base + len(usa.code)))
    require(len(slots) == 1, "ambiguous USA frame slot")
    corresponding = None
    for relative in (-0x3c, -0x30, 0x10, 0x38):
        known = shifts.translate(usa.word(slots[0] + relative))
        require(known is not None, f"unknown frame neighbor at {relative:+x}")
        candidates = {slot - relative for slot in pointers(jpn, known, jpn.data[0], jpn.base + len(jpn.code))}
        corresponding = candidates if corresponding is None else corresponding & candidates
    require(len(corresponding) == 1, "ambiguous Japanese frame slot")
    slot = corresponding.pop()
    require(jpn.word(slot) == shifts.translate(frame), "Japanese frame entry differs")
    print(f"{frame:08x} -> {jpn.word(slot):08x}: four virtual table neighbors at slot {slot:08x}")
    verify_fields(jpn)


if __name__ == "__main__":
    from build_mh4g_library import read_update
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--mh4u-update", type=Path, required=True)
    parser.add_argument("--mh4g-update", type=Path, required=True)
    args = parser.parse_args()
    verify_images(read_update(args.mh4u_update)[3], read_update(args.mh4g_update)[3])
