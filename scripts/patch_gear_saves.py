"""Apply the SaveActivity/SaveFolder region changes to the pinned Gear DEX.

The original Gear APK contains custom UI code. These fixed-size edits keep
its remaining instructions, method references, branch targets and offsets.
"""
import hashlib
import struct
import zlib


def patch_gear_saves(data: bytes) -> bytes:
    dex = bytearray(data)

    def patch(offset: int, old: str, new: str) -> None:
        before, after = bytes.fromhex(old), bytes.fromhex(new)
        if dex[offset:offset + len(before)] != before or len(after) != len(before):
            raise ValueError(f"unexpected Gear save code at {offset:#x}")
        dex[offset:offset + len(before)] = after

    # SaveFolder.<clinit>: TITLES = {USA, EUR, JPN}. The unmodified FILES
    # initialization that follows still needs v3=0, v4=1 and v0=2.
    # Reserve three outgoing words for the filled-new-array instruction.
    patch(0x3AF38, "0000", "0300")
    old_titles = "1220 2301 9202 1a02 9202 1203 4d02 0103 1a02 9102 1214 4d02 0104"
    patch(0x3AF44, old_titles,
          "1a00 9202 1a01 9102 1a02 9002 2430 9202 1002 0c01 1203 1214 1220")

    # SaveActivity.extId already knows the three native extdata names.
    # Make it package-visible and call it from SaveFolder.extDir.
    patch(0x6DC48, "0a", "08")
    patch(0x3A27C, "1a01 9102 6e20 0209 1300 0a03 3803 0500 1a03 8202 2803 1a03 8302",
          "7110 3f07 0300 0c03 0000 0000 0000 0000 0000 0000 0000 0000 0000")

    # SaveActivity.problem: after the in-use check, compare the candidate's
    # region with the actual running game's region (including JPN).
    patch(0x353F4, "3800 0c00", "3800 2000")

    # SaveActivity.hasSave: use TITLES and its length, retaining v3=false
    # and v4=true for the original loop and return instructions.
    patch(0x34358, old_titles,
          "6201 7e02 2110 1203 1214 0000 0000 0000 0000 0000 0000 0000 0000")

    # SaveActivity.doExport: iterate TITLES. Preserve v2=2: the export
    # path construction also uses it as an array index. Reuse v8 for the
    # length at the loop head, before the loop loads its title into v8.
    patch(0x34FBC, "1222 2323 9202 1a04 9202 1205 4d04 0305 1a04 9102 1216 4d04 0306 0154 0147 3524 7700",
          "1222 6203 7e02 1205 1216 1204 1207 0000 0000 0000 0000 0000 0000 0000 2138 3584 7700")
    patch(0x350C6, "288a", "2889")

    dex[12:32] = hashlib.sha1(dex[32:]).digest()
    struct.pack_into("<I", dex, 8, zlib.adler32(dex[12:]))
    return bytes(dex)
