# AI水印：AI_GEN_WATERMARK::GNL#GPT6#cdo_mkt#20261203#FIX#连接公开发行版的标题状态回调
"""Link the Japanese menu callbacks into the fixed Gear Android host."""
import hashlib
import shutil
import struct
import subprocess
import tempfile
from pathlib import Path

from gear_jpn_layout_table import patch_jpn_layout_table


SCRIPTS = Path(__file__).resolve().parent
BRANDED_SHA256 = "6a7b7f7e2357b6898d66e86713cf35ca96de459ec2039c60437eb2b2f55f1ace"
RX_END = 0xC623C0
NEW_RX_END = 0xC64000
PAGE = 0x4000


def linked_callbacks(llvm_bin, linker_script=None, locale_sources=()):
    def tool(name):
        exe = shutil.which(name, path=str(llvm_bin) if llvm_bin else None)
        if not exe:
            raise ValueError(f"cannot find {name}; pass --llvm-bin")
        return exe

    with tempfile.TemporaryDirectory() as temp:
        obj = Path(temp) / "menu.o"
        touch = obj.with_name("touch.o")
        aids = obj.with_name("aids.o")
        elf = obj.with_suffix(".elf")
        out = obj.with_suffix(".bin")
        menu_defines = ["-DGEAR_MENU_LOCALE"] if locale_sources else []
        if any(source.name == "gear_load74.c" for source in locale_sources):
            menu_defines.append("-DGEAR_LOAD74")
        subprocess.run([tool("clang"), "--target=aarch64-linux-android29", "-c", *menu_defines,
                        SCRIPTS / "gear_jpn_menu.S", "-o", obj], check=True)
        objects = [obj, touch, aids]
        for source, dest in ((SCRIPTS / "gear_jpn_touch.c", touch), (SCRIPTS / "gear_jpn_aids.c", aids),
                             *((source, Path(temp) / f"locale{i}.o") for i, source in enumerate(locale_sources))):
            flags = [] if source.suffix == ".S" else ["-Oz",
                            "-ffreestanding", "-fno-stack-protector", "-fno-pic", "-fno-unwind-tables",
                            "-fno-asynchronous-unwind-tables", "-mno-outline-atomics"]
            subprocess.run([tool("clang"), "--target=aarch64-linux-android29", "-c", *menu_defines, *flags,
                            source, "-o", dest], check=True)
            if source in locale_sources:
                objects.append(dest)
        linker = SCRIPTS / "gear_jpn_menu.ld"
        if linker_script is not None:
            linker = obj.with_suffix(".ld")
            linker.write_text(linker_script, encoding="ascii")
        subprocess.run([tool("ld.lld"), "-T", linker, "-e",
                        "register_menu_hook", *objects, "-o", elf], check=True)
        subprocess.run([tool("llvm-objcopy"), "-O", "binary", "--only-section=.text", "--only-section=.qol",
                        *(["--only-section=.locale"] if locale_sources else []), elf, out], check=True)
        symbols = {}
        for line in subprocess.check_output([tool("llvm-nm"), "--defined-only", elf], text=True).splitlines():
            fields = line.split()
            if len(fields) == 3:
                symbols[fields[2]] = int(fields[0], 16)
        return out.read_bytes(), symbols


def extend_rx(data):
    # Shift the later file-backed segments by a whole Android page. Their
    # VMAs, permissions and dynamic relocations are unchanged. Stop the RX
    # mapping at the next segment's aligned start (also valid on 16 KB phones).
    # Only the last RW segment grows in memory, for the zero-initialized touch state.
    phoff, shoff = struct.unpack_from("<QQ", data, 32)
    phsize, phnum, shsize, shnum = struct.unpack_from("<4H", data, 54)
    if data[:6] != b"\x7fELF\x02\x01" or (phsize, shsize) != (56, 64):
        raise ValueError("unexpected ELF header")
    buf = bytearray(data[:RX_END]) + bytearray(PAGE) + data[RX_END:]
    struct.pack_into("<Q", buf, 40, shoff + PAGE)
    found = False
    found_touch_state = False
    for idx in range(phnum):
        p = phoff + idx * phsize
        kind, flags, off, va, _, size, mem, align = struct.unpack_from("<II6Q", data, p)
        if (kind, flags, off, va, size, mem) == (1, 5, 0, 0, RX_END, RX_END):
            struct.pack_into("<QQ", buf, p + 32, NEW_RX_END, NEW_RX_END)
            found = True
        elif off >= RX_END:
            if kind == 1 and (va // PAGE * PAGE < NEW_RX_END or (va - off - PAGE) % align):
                raise ValueError("incompatible ELF segment alignment")
            struct.pack_into("<Q", buf, p + 8, off + PAGE)
            if kind == 1 and flags == 6 and va + mem == 0xD75360:
                struct.pack_into("<Q", buf, p + 40, mem + 0x100)
                found_touch_state = True
    if not found or not found_touch_state:
        raise ValueError("expected Gear executable and writable segments are missing")
    for idx in range(shnum):
        field = shoff + idx * shsize + 24
        offset, = struct.unpack_from("<Q", data, field)
        if offset >= RX_END:
            struct.pack_into("<Q", buf, field + PAGE, offset + PAGE)
    return buf


def patch_gear_menus(data, llvm_bin=None):
    if hashlib.sha256(data).hexdigest() != BRANDED_SHA256:
        raise ValueError("unexpected branded Gear host")
    code, symbols = linked_callbacks(llvm_bin)
    if symbols["register_menu_hook"] != RX_END or len(code) > NEW_RX_END - RX_END:
        raise ValueError("menu callbacks exceed their reserved executable space")
    buf = extend_rx(data)
    buf[RX_END:RX_END+len(code)] = code
    patch_jpn_layout_table(buf)
    sites = [(0x8C4C20, 0xD63F0100, "register_menu_hook", 0x94000000),
             (0x52BCF0, 0x941CC830, "menu_ui_title", 0x94000000),
             (0x52BD48, 0x941CC81A, "menu_ui_title", 0x94000000),
             (0x5F6D28, 0x94199C22, "menu_ui_title", 0x94000000),
             (0x8D090C, 0x7100011F, "camera_scope", 0x14000000),
             (0x8DAE18, 0x14000001, "jpn_menu_projection", 0x14000000),
             (0x5454B0, 0x141C6750, "jpn_touch_event", 0x14000000),
             (0x535860, 0x941CA3BC, "jpn_town_touch", 0x94000000),
             (0x668640, 0x394C03E8, "verify_compatible_library", 0x14000000),
             (0x52DE40, 0x941CC0F4, "lobby_overlay_wanted", 0x94000000),
             (0x5A92C0, 0x94199829, "append_about_site", 0x94000000),
             (0x5ABD90, 0x94198D75, "append_credits_site", 0x94000000),
             (0x8D8FD8, 0xD0002428, "keep_lobby_player_panel", 0x14000000)]
    sites.extend((pc, instruction, name, 0x14000000) for pc, instruction, name in (
        (0x8E6584, 0x529E46CC, "gather_save_before"),
        (0x8E6B60, 0x529E46CB, "gather_save_after"),
        (0x8E6F68, 0x529E46C9, "gather_save_more"),
        (0x8E6F80, 0x529E46EB, "gather_rare_more"),
        (0x8E79A8, 0x529E46C8, "gather_save_restore"),
        (0x8E7A04, 0x529E46EB, "gather_rare_restore"),
        (0x8E7B40, 0x529C440A, "gather_note_1"),
        (0x8E7C50, 0x529C440A, "gather_note_2"),
        (0x8E7D54, 0x529C440A, "gather_note_3"),
        (0x8E7D80, 0x5295AA0A, "gather_quest_id"),
        (0x8E7DDC, 0x529C440A, "gather_note_4"),
        (0x8E7EFC, 0x529C4408, "gather_note_5"),
    ))
    for pc, expected, target, opcode in sites:
        if struct.unpack_from("<I", buf, pc)[0] != expected:
            raise ValueError(f"unexpected instruction at {pc:#x}")
        delta = symbols[target] - pc
        if delta % 4 or abs(delta) >= (1 << 27):
            raise ValueError("branch target out of range")
        struct.pack_into("<I", buf, pc, opcode | ((delta // 4) & 0x03FFFFFF))
    return bytes(buf)
