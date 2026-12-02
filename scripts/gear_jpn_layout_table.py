"""Select the MH4G layout differences in Gear's OneScreen::Frame.

Reproduce the comparison with tools/onescreen_table.py --lang jpn, passing the
Chinese MH4G 1.2 CIA first and the MH4G CCI second. The Japanese archive has
one extra root group and three different page positions. All the other default
placements, screen conditions, pane hides and screen-specific placements match.
"""
import struct


STUB = 0xC633C0
WEAPON_STUB = 0xC633F8
RECORDS = 0xC63428
ENTRIES = 0x2A73DC

# Fixed-PC AArch64 stubs for the pinned Gear. The PCs are image-relative, so the
# ADRP, ADR and B instructions continue to work with Android's load randomization.
# SMHLAYOUT_INSTANCE.here_ is at 0xD5E050, also read by Frame at 0x8D7FC4.
INSTRUCTIONS = (
    # Before the group's existing NameIndex search, w9 = rd32(ctx, group).
    # Only Japanese 0x0202B801 (ui540_yajirushi) shares the placement for
    # 0xFA2EEEF5 (ui540_help). Neither is a screen term, a conditional block,
    # or a hidden pane. Notes/moves are keyed by the actual group pointer and
    # read its real hash: two simultaneous groups keep independent state.
    0x5297002A, 0x72A0404A,  # mov/movk w10, 0x0202B801
    0x6B0A013F, 0x54000121,  # cmp w9,w10; b.ne group_done
    0xF00007CA, 0xB940514A,  # adrp x10,0xd5e000; ldr w10,[x10,#0x50]
    0x528FD40B, 0x72A0206B,  # mov/movk w11, 0x01037EA0 (Japanese sMhLayout)
    0x6B0B015F, 0x54000061,  # cmp w10,w11; b.ne group_done
    0x529DDEA9, 0x72BF45C9,  # mov/movk w9, 0xFA2EEEF5
    0xAA1103EA, 0x17F1D46F,  # group_done: mov x10,x17; b 0x8d85b0
    # Choosing the first entry of a screen's placement range (w12).
    0x7100C59F, 0x54000121,  # cmp w12,#49 (weapon_guide); b.ne original
    0xF00007CE, 0xB94051CE,  # adrp x14,0xd5e000; ldr w14,[x14,#0x50]
    0x528FD40F, 0x72A0206F,  # mov/movk w15, 0x01037EA0
    0x6B0F01DF, 0x54000061,  # cmp w14,w15; b.ne original
    0x1000008C, 0x17F1D6CC,  # adr x12,records; b 0x8d8f4c
    0x9BBC0D8C, 0x17F1D6CA,  # original: umaddl x12,w12,w28,x3; b 0x8d8f4c
)


def patch_jpn_layout_table(elf: bytearray) -> None:
    """Install the two selectors in the already extended Gear RX segment."""
    entry_size = 24
    first, count = 49, 16
    start = ENTRIES + first * entry_size
    table = elf[start:start + count * entry_size]
    if len(table) != count * entry_size or struct.unpack_from("<H", table)[0] != 257:
        raise ValueError("unexpected Gear weapon-guide table")
    for block, x, y in ((268, -86.7, -38.0), (270, -86.0, -39.4), (271, -87.4, -38.0)):
        offset = (block - 257) * entry_size
        if (struct.unpack_from("<H", table, offset)[0] != block or
                struct.unpack_from("<3f", table, offset + 12) != (-86.0, -86.0, -38.0)):
            raise ValueError(f"unexpected Gear weapon-guide placement {block}")
        struct.pack_into("<3f", table, offset + 12, x, x, y)

    code = struct.pack(f"<{len(INSTRUCTIONS)}I", *INSTRUCTIONS)
    payload = code + table
    if STUB + len(code) != RECORDS or elf[STUB:STUB+len(payload)] != bytes(len(payload)):
        raise ValueError("missing reserved Gear RX space for MH4G placements")
    hooks = ((0x8D85AC, 0xAA1103EA, STUB), (0x8D8F48, 0x9BBC0D8C, WEAPON_STUB))
    for pc, expected, _ in hooks:
        if struct.unpack_from("<I", elf, pc)[0] != expected:
            raise ValueError(f"unexpected Gear single-screen call site {pc:#x}")
    elf[STUB:STUB+len(payload)] = payload
    for pc, _, target in hooks:
        struct.pack_into("<I", elf, pc, 0x14000000 | (((target-pc)//4) & 0x03FFFFFF))
