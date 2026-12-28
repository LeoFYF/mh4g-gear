"""Diagnostic call sites, only for the pinned 1.0.2.5 Android host."""
import struct

# The .bss extension of the vertex-cache host ends at d5b530 before
# these counters. A 16 KiB page boundary, d5c000, starts the RX segment.
LINK = """
load74_data = 0xd5b540;
load74_errno = 0xc4ba40;
load74_clock = 0xc4a080;
load74_print = 0xc4e0b0;
load74_write = 0xc4a6b0;
load74_pread = 0xc4d100;
load74_show = 0xc4a460;
load74_poll = 0xc4a510;
load74_time = 0xc4a060;
load74_steady = 0xbf82bc;
load74_schedule = 0x8f48f0;
load74_check = 0x9c17e4;
load74_screen_orig = 0xbe4a1c;
"""

def install(data, symbols, patch):
    # Fail closed on a changed ABI. In particular, the two gate callbacks
    # mark different bytes and the pipeline call receives its driver in x9.
    for at, old in (
        (0x9c1800, 0x3940c008), (0x9c1808, 0x3940c408),
        (0x9c1c68, 0x3900c008), (0x9c269c, 0x3900c408),
        (0x9c06c8, 0xaa0003f9), (0x9c072c, 0xa9385fa9),
        (0x9c073c, 0x8b5a2d01), (0xbcd064, 0xf9418929),
        (0xbcd090, 0x35001020), (0x75615c, 0xaa0003f6),
        (0x75ba7c, 0xaa0003f6), (0x8c4b04, 0xb81b03aa),
        (0x8c4b14, 0xd101c3a3),
    ):
        if struct.unpack_from("<I", data, at)[0] != old:
            raise ValueError(f"unexpected diagnostic call context {at:#x}")
    for site, old, name in (
        (0x8c4b20, 0x940c7fbf, "screen_entry"),
        (0x9c2d28, 0x940a28f6, "read"),   # PositionedFile::ReadAt
        (0x9bad74, 0x940a48e3, "other"),  # other FS pread, kept separate
        (0x9c0748, 0x97fcd06a, "schedule_entry"),
        (0x9c1c6c, 0x17fffede, "due"),
        (0x9c26a0, 0x17fffc51, "done"),
        (0x756190, 0x9412884b, "hd_sync"),   # end of timed HD read + decode
        (0x75bac0, 0x941271ff, "hd_async"),
        (0xbcd088, 0xd63f0120, "pipeline_entry"),
        (0x518154, 0x941cc8c3, "present"),
        (0x518634, 0x941cc78b, "extra"),
        (0x518654, 0x941cc7af, "pulse"),
        # The existing event log obtains its timestamp at these sites.
        (0x518838, 0x941cc60a, "pause"),
        (0x518690, 0x941cc674, "resume"),
        (0x516704, 0x941cce57, "gain"),
        (0x516758, 0x941cce42, "loss"),
        (0x516734, 0x941cce4b, "back"),
        (0x5164f4, 0x941ccedb, "front"),
    ):
        patch(data, site, old, symbols["load74_" + name], name not in ("due", "done"))
