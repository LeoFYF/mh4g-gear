"""Host profile for khorne-hub's official Android 1.0.2 release.

This variant uses the official GPL runtime and the same adaptation callbacks as
the local Gear build. Offsets are validated against the pinned official ELF.
"""
import hashlib
import re
import struct
import tempfile
from pathlib import Path

from gear_jpn_layout_table import INSTRUCTIONS
from gear_jpn_menu import SCRIPTS, linked_callbacks
from gear_native_brand import _code, _immediate, patch_runtime_messages
from gear_public_locale import locale_sources

OFFICIAL_HOST_SHA256 = "34535a88ddb0da92727577b500a80103896ec8b752594ae0e087e5d7d2195849"
PAGE = 0x4000
STATE = 0xD57FA0
SEGMENT = 0xD5C000
CODE = SEGMENT + 0x400
LAYOUT = CODE + 0x1000
PORT_DELTA = 0x171C8
RUNTIME_DATA_DELTA = 0x1D3E0
RUNTIME_BSS_DELTA = 0x1D3C0

# Fixed targets outside the identically laid-out port / C++ runtime ranges.
TARGETS = {
    "gear_content_title": 0xC46C30,
    "gear_town_touch": 0xC475C0,
    "gear_touch_event": 0xC48010,
    "gear_ticks_ns": 0xC46EC0,
    "gear_touch_bottom_wanted": 0x535AE0,
    "gear_find_finger": 0x547740,
    "gear_verify_short_id_ok": 0x651498,
    "gear_verify_long_id_ok": 0x651514,
    "gear_verify_id_error": 0x651524,
    # ADRP denotes the page here. The stock continuation loads its own offset.
    "gear_layout_notes_page": 0xD40000,
}

HOOKS = (
    (0x8ADA58, 0xD63F0100, "register_menu_hook", True),
    (0x514B30, 0x941CC840, "menu_ui_title", True),
    (0x514B88, 0x941CC82A, "menu_ui_title", True),
    (0x5DFA70, 0x94199C70, "menu_ui_title", True),
    (0x8B9744, 0x7100011F, "camera_scope", False),
    (0x8C3C50, 0x14000001, "jpn_menu_projection", False),
    (0x52E09C, 0x141C67DD, "jpn_touch_event", False),
    (0x51E69C, 0x941CA3C9, "jpn_town_touch", True),
    (0x651520, 0x394C03E8, "verify_compatible_library", False),
    (0x516C7C, 0x941CC101, "lobby_overlay_wanted", True),
    (0x5928B8, 0x9419963C, "append_about_site", True),
    (0x5975E4, 0x941982F1, "append_credits_site", True),
    (0x8C1E10, 0xF00023E8, "keep_lobby_player_panel", False),
    (0x8CF3BC, 0x529E46CC, "gather_save_before", False),
    (0x8CF998, 0x529E46CB, "gather_save_after", False),
    (0x8CFDA0, 0x529E46C9, "gather_save_more", False),
    (0x8CFDB8, 0x529E46EB, "gather_rare_more", False),
    (0x8D07E0, 0x529E46C8, "gather_save_restore", False),
    (0x8D083C, 0x529E46EB, "gather_rare_restore", False),
    (0x8D0978, 0x529C440A, "gather_note_1", False),
    (0x8D0A88, 0x529C440A, "gather_note_2", False),
    (0x8D0B8C, 0x529C440A, "gather_note_3", False),
    (0x8D0BB8, 0x5295AA0A, "gather_quest_id", False),
    (0x8D0C14, 0x529C440A, "gather_note_4", False),
    (0x8D0D34, 0x529C4408, "gather_note_5", False),
)


def runtime_address(name: str, address: int) -> int:
    if name in TARGETS:
        return TARGETS[name]
    if 0x8C4B74 <= address <= 0x8E7F00:
        return address - PORT_DELTA
    if 0xC0C2B4 <= address <= 0xC1214C:
        return address - 0x171BC
    if 0xD75360 <= address <= 0xD7540A:
        return STATE + address - 0xD75360
    if 0xCB0840 <= address < 0xD75360:
        return address - RUNTIME_BSS_DELTA
    if 0xCAC500 <= address < 0xCB0840:
        return address - RUNTIME_DATA_DELTA
    raise ValueError(f"unmapped official callback symbol {name} = {address:#x}")


def official_linker_script(with_locale=False) -> str:
    base = (SCRIPTS / "gear_jpn_menu.ld").read_text(encoding="ascii")

    def relocate(match):
        name, address = match.groups()
        return f"{name} = {runtime_address(name, int(address, 16)):#x};"

    relocated = (re.sub(r"(?m)^(\w+) = (0x[0-9a-f]+);", relocate, base)
            .replace(". = 0xc623c0;", f". = {CODE:#x};")
            .replace(". = 0xc63600;", f". = {CODE+0x1240:#x};"))
    if not with_locale:
        return relocated
    symbols = """menu_language = 0xc9d994;
    menu_tr_continue = 0x5ab8c0;
    menu_touch_text_continue = 0x54b2f8;
    imgui_alloc = 0x6b7b28;
    imgui_font_file = 0x6e7c88;
    imgui_font_memory = 0x6e7e58;
    """
    return symbols + relocated.replace(
        "    /DISCARD/", f"    . = {CODE+0x2000:#x};\n"
        "    .locale : { *locale*.o(.text .rodata .rodata.*) }\n    /DISCARD/")


def branch(pc: int, destination: int, link: bool = False) -> int:
    delta = destination - pc
    if delta % 4 or not -(1 << 27) <= delta < (1 << 27):
        raise ValueError("official callback branch is out of range")
    return (0x94000000 if link else 0x14000000) | ((delta // 4) & 0x3FFFFFF)


def _adrp(pc: int, target: int, register: int) -> int:
    pages = ((target >> 12) - (pc >> 12)) & 0x1FFFFF
    return 0x90000000 | ((pages & 3) << 29) | ((pages >> 2) << 5) | register


def _patch_branch(data: bytearray, pc: int, expected: int, target: int, link: bool = False) -> None:
    if struct.unpack_from("<I", data, pc)[0] != expected:
        raise ValueError(f"unexpected official AArch64 instruction at {pc:#x}")
    struct.pack_into("<I", data, pc, branch(pc, target, link))


def _layout(data: bytearray) -> bytes:
    table_start = 0x29041C + 49 * 24
    table = bytearray(data[table_start:table_start + 16 * 24])
    if struct.unpack_from("<H", table)[0] != 257:
        raise ValueError("unexpected official weapon-guide table")
    for block, x, y in ((268, -86.7, -38.), (270, -86., -39.4), (271, -87.4, -38.)):
        offset = (block - 257) * 24
        if (struct.unpack_from("<H", table, offset)[0] != block or
                struct.unpack_from("<3f", table, offset + 12) != (-86., -86., -38.)):
            raise ValueError(f"unexpected official weapon-guide row {block}")
        struct.pack_into("<3f", table, offset + 12, x, x, y)

    instructions = list(INSTRUCTIONS)
    address = runtime_address("layout_manager_address", 0xD5E050)
    low = address & 0xFFF
    instructions[4] = _adrp(LAYOUT+16, address, 10)
    instructions[5] = 0xB940014A | ((low // 4) << 10)
    instructions[13] = branch(LAYOUT+52, 0x8C13E8)
    instructions[16] = _adrp(LAYOUT+64, address, 14)
    instructions[17] = 0xB94001CE | ((low // 4) << 10)
    instructions[23] = branch(LAYOUT+92, 0x8C1D84)
    instructions[25] = branch(LAYOUT+100, 0x8C1D84)
    _patch_branch(data, 0x8C13E4, 0xAA1103EA, LAYOUT)
    _patch_branch(data, 0x8C1D80, 0x9BBC0D8C, LAYOUT+56)
    return struct.pack(f"<{len(instructions)}I", *instructions) + table


def _append_executable_segment(data: bytearray, payload: bytes) -> None:
    """Keep the original VMAs. Map the new headers together with the RX adapter."""
    phoff, = struct.unpack_from("<Q", data, 32)
    entsize, count = struct.unpack_from("<HH", data, 54)
    if phoff != 64 or entsize != 56 or count != 9:
        raise ValueError("unexpected official ELF program headers")
    headers = [list(struct.unpack_from("<II6Q", data, phoff+i*entsize)) for i in range(count)]
    if headers[0][0] != 6 or headers[3][0:2] != [1, 6] or headers[3][3]+headers[3][6] != STATE:
        raise ValueError("unexpected official ELF writable segment")
    headers[3][6] += 0x100
    offset = (len(data)+PAGE-1) & -PAGE
    table_size = (count+1)*entsize
    headers[0][2:7] = [offset, SEGMENT, SEGMENT, table_size, table_size]
    if table_size > CODE-SEGMENT:
        raise ValueError("official callback headers overlap code")
    length = (CODE-SEGMENT+len(payload)+PAGE-1) & -PAGE
    headers.append([1, 5, offset, SEGMENT, SEGMENT, length, length, PAGE])
    struct.pack_into("<Q", data, 32, offset)
    struct.pack_into("<H", data, 56, count+1)
    data.extend(bytes(offset-len(data) + length))
    for i, header in enumerate(headers):
        struct.pack_into("<II6Q", data, offset+i*entsize, *header)
    start = offset+CODE-SEGMENT
    data[start:start+len(payload)] = payload


def patch_official_host(original: bytes, llvm_bin=None, menu_font=None) -> bytes:
    if hashlib.sha256(original).hexdigest() != OFFICIAL_HOST_SHA256:
        raise ValueError("unexpected official 1.0.2 libmain.so")
    data = bytearray(original)
    patch_runtime_messages(data, 0xF9980, 0x424FBC)
    _code(data, 0x64BC34,
          "37000269 35000248 b94133e8 0a180108 7100051f 54001581 6b1c02df 54001540",
          "6b1c02df 54000081 35000228 37000209 140000ad b94133e8 6a18011f 54001540")
    _code(data, 0x64BD68, "940021a3", "94002485")
    _code(data, 0x64C7F4, "1a9f17e8", "52800028")
    _code(data, 0x64C804, "1a891173", "1a8912d3")
    _immediate(data, 0x567438, 0x7534, 0x6734)

    with tempfile.TemporaryDirectory() as temp:
        sources = locale_sources(Path(temp), menu_font) if menu_font else ()
        code, symbols = linked_callbacks(llvm_bin, official_linker_script(bool(sources)), sources)
    if symbols["register_menu_hook"] != CODE:
        raise ValueError("unexpected official callback load address")
    payload = bytearray(code)
    layout = _layout(data)
    start = LAYOUT-CODE
    if any(payload[start:start+len(layout)]):
        raise ValueError("official callbacks intersect the layout adapter")
    payload[start:start+len(layout)] = layout
    for pc, expected, dst, link in HOOKS:
        _patch_branch(data, pc, expected, symbols[dst], link)
    if menu_font:
        for pc, expected, name, link in (
            (0x5AB8BC, 0xD10143FF, "mh4g_settings_tr", False),
            (0x54B2F4, 0xA9BD7BFD, "mh4g_touch_text", False),
            (0x52DB6C, 0x9406E847, "mh4g_menu_font", True),
            (0x52DBA4, 0x9406E839, "mh4g_menu_font", True),
        ):
            _patch_branch(data, pc, expected, symbols[name], link)
        # The embedded font can be used even if the device has no stock sans path.
        _patch_branch(data, 0x52DB2C, 0x3600017A, 0x52DB58)
        _code(data, 0x52DB54, "3700011a", "d503201f")
    _append_executable_segment(data, payload)
    return bytes(data)
