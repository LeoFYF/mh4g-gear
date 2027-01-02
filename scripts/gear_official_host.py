# AI水印：AI_GEN_WATERMARK::GNL#GPT6#cdo_mkt#20261203#FIX#连接聊天和设置中文渲染
# AI水印：AI_GEN_WATERMARK::GNL#GPT6#cdo_mkt#20261203#FIX#单屏标题显示游戏原有版本号
# AI水印：AI_GEN_WATERMARK::GNL#GPT6#cdo_mkt#20261204#FIX#让指令型金手指使用普通开关
# AI水印：AI_GEN_WATERMARK::GNL#GPT6#cdo_mkt#20261204#OPT#将顶点缓存宿主接入安卓安装包
"""Gear adapters for khorne-hub's official Android hosts.

This variant uses the official GPL runtime and the same adaptation callbacks as
the local Gear build. Offsets are validated against the pinned official ELF.
"""
import hashlib
import json
import re
import struct
import tempfile
from pathlib import Path

from gear_jpn_layout_table import INSTRUCTIONS
from gear_jpn_menu import SCRIPTS, linked_callbacks
from gear_native_brand import _code, _immediate, patch_runtime_messages
from gear_public_locale import locale_sources
import gear_vertex_cache_host
import gear_sections
import gear_load74

OFFICIAL_HOST_SHA256 = "34535a88ddb0da92727577b500a80103896ec8b752594ae0e087e5d7d2195849"
PAGE = 0x4000
STATE = 0xD57FA0
STATE_BYTES = 0x390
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


def identity(address):
    return address


def official_linker_script(with_locale=False, locate=identity) -> str:
    base = (SCRIPTS / "gear_jpn_menu.ld").read_text(encoding="ascii")

    def relocate(match):
        name, address = match.groups()
        return f"{name} = {locate(runtime_address(name, int(address, 16))):#x};"

    relocated = (re.sub(r"(?m)^(\w+) = (0x[0-9a-f]+);", relocate, base)
            .replace(". = 0xc623c0;", f". = {CODE:#x};")
            .replace(". = 0xc63600;", f". = {CODE+0x1240:#x};"))
    if not with_locale:
        return relocated
    symbols = """menu_language = 0xc9d994;
    menu_tr_continue = 0x5ab8c0;
    menu_touch_text_continue = 0x54b2f8;
    imgui_font_config = 0x6e5628;

    imgui_add_font = 0x6e69f4;
    phone_spanish_cache = 0xc8fb68;
    stock_menu_measure = 0x6ba474;
    stock_font_measure = 0x6eeb18;
    stock_menu_draw = 0x6e3b60;
    stock_touch_format = 0x5360fc;
    stock_hunt_numbers = 0xc48030;
    imgui_foreground = 0x6c5cc8;
    imgui_current_font = 0x6d5b48;
    stock_getenv = 0xc46b20;
    stock_gear_geometry_continue = 0x53f638;
    gear_item_hud_dx = 0xc91f9c;
    gear_item_hud_dy = 0xc91fb8;
    gear_item_hud_size = 0xc91fd4;
    gear_item_hud_hidden = 0xc91fde;
    gear_hud_size = 0xc91fe0;
    gear_map_hud_dx = 0xc91f94;
    gear_map_hud_dy = 0xc91fb0;
    gear_map_hud_size = 0xc91fcc;
    gear_map_hud_hidden = 0xc91fdc;
    stock_compute_layout_continue = 0x51e050;
    stock_cut_left = 0xc935d8;
    stock_cut_right = 0xc935dc;
    stock_touch_editing = 0x538178;
    stock_hud_moved_ns = 0xc98818;
    stock_editor_panel = 0xc8fa20;
    stock_touch_frame = 0x532070;
    stock_touch_item_state = 0xc8f840;
    stock_touch_bar_finger = 0xc94440;
    stock_touch_bar_open = 0xc94448;
    stock_item_swipe = 0x546f48;
    stock_touch_visible = 0xc9779a;
    stock_touch_menu = 0xc97799;
    stock_touch_stick_on = 0xc94410;
    stock_touch_run_lock = 0xc945d1;
    stock_touch_on_lock_circle = 0x546b68;
    stock_touch_hit = 0x545778;
    stock_touch_quick_items = 0x52edbc;
    stock_touch_unclaimed = 0x52edd0;
    stock_touch_assign_finger = 0x52ef54;
    stock_draft_lower_screen = 0xc9d977;
    stock_saved_lower_screen = 0xc9e277;
    stock_set_lower_screen = 0x52e7a4;
    stock_setting_int = 0x610e6c;
    stock_setting_set_int = 0x6115d4;
    stock_settings_save = 0x610814;
    screen_buttons_list = 0x5d0af8;
    screen_buttons_combined = 0x5cffc8;
    idle_settings_continue = 0x5172e0;
    idle_settings_redraw = 0x5172f8;
    screen_edit_commit_continue = 0x5443b8;
    mh4g_screen_state = 0xd581e0;
    jpn_camera_target = 0xd582e0;
    gear_settings_shown = 0xd582e4;
    gear_textures_enabled = 0xd582e5;
    gear_target_button = 0xc91eb8;
    gear_kick_button = gear_target_button - 4;
    gear_skip_button = gear_target_button + 4;
    gear_lock_on = 0xd409c8;
    camera_target_ui_continue = 0x8b97a4;
    camera_target_match_continue = 0x8b9858;
    camera_choose_z_continue = 0x8b9920;
    camera_choose_x_continue = 0x8b9928;
    camera_aim_z_continue = 0x8b9a7c;
    camera_aim_x_continue = 0x8b9a84;
    camera_aim_y_continue = 0x8b9ab8;
    camera_pitch_continue = 0x8b9b9c;
    camera_follow_finish = 0x8b9cd0;
    camera_followed_at = 0xd409d0;
    stock_path_format = 0xbe1858;
    stock_cursor_pos = 0x6d844c;
    stock_cursor_set = 0x6d8468;
    stock_font_size = 0x6d5b5c;
    stock_button = 0x6fa6d0;
    stock_push_color = 0x6b9460;
    stock_pop_colors = 0x6b9568;
    stock_setenv = 0xc46aa0;
    stock_activity = 0xc46940;
    stock_cheat_list = 0x7069b8;
    stock_cheat_load = 0x705d50;
    stock_cheat_draft = 0xc9dec8;
    stock_cheat_read = 0xa274e4;
    stock_cheat_write = 0xa27614;
    box_open = 0xc48810;
    box_sym = 0xc48820;
    stock_calloc = 0xc476a0;
    stock_memcpy = 0xc47600;
    stock_interpret_missing = 0xa1bfb0;
    mh4g_dynamic_state = 0xd581a0;
    stock_add_bool = 0x5bf52c;
    stock_section_action = 0x5acd3c;
    stock_menu_entry = 0x56b440;
    stock_action_vtable = 0xc5c900;
    mh4g_activity_vtable = 0xd58120;
    stock_new = 0xc3fd10;
    stock_free = 0xc3fdc0;
    stock_pop_clip = 0x6e0808;
    stock_rect_fill = 0x6e3058;
    mh4g_cheat_overlay = 0xd58180;
    jpn_title_visible = 0xd5804b;
    stock_verify_format_continue = 0x655230;
    stock_chat_text_continue = 0x5afa6c;
    verify_mismatched_regions = 0x64bc54;
    verify_requires_japan = 0x64bc80;
    verify_update_details = 0x64bef8;
    verify_base_record = 0xc636b8;
    verify_show_base = 0x64c18c;
    """
    symbols = re.sub(r"0x[0-9a-f]+", lambda m: f"{locate(int(m[0], 16)):#x}", symbols)
    # Interpreter::Run in the verified 1.0.2.5 host. Already a profile VA.
    if locate is not identity:
        symbols += "    stock_ih_step = 0x743850;\n"
    else:
        symbols += "    stock_ih_step = 0;\n"  # No step hook installed on other builds.
    if locate is not identity:
        symbols += "    stock_find = 0xa21618; stock_map = 0xa28ffc;\n"
    else:
        symbols += "    stock_find = 0; stock_map = 0;\n"
    if locate is gear_vertex_cache_host.address:
        symbols += "gear_top_aspect = 0xc950b4; gear_vertical_fov = 0xc950d0; gear_fov_atanf = 0xc4dcf0; gear_fov_tanf = 0xc4dd00;\n"
    symbols += gear_sections.LINK
    return symbols + relocated.replace(
        "    /DISCARD/", f"    . = {CODE+0x2000:#x};\n"
        "    .locale : { *touch.o(.text.gear_hud) *aids.o(.text.gear_hud) *locale*.o(.text .rodata .rodata.*) }\n    /DISCARD/")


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


def _credits_reference(data, pc, old, new, register=0):
    def address_words(address):
        return _adrp(pc, address, register), 0x91000000 | ((address & 0xfff) << 10) | (register << 5) | register

    if struct.unpack_from("<II", data, pc) != address_words(old):
        raise ValueError(f"unexpected startup credits reference at {pc:#x}")
    struct.pack_into("<II", data, pc, *address_words(new))


def _patch_startup_credits(data, symbols):
    # Keep the stock card drawing, measure/draw text consistently and leave About intact.
    for pc, register in ((0x5980B8, 1), (0x598640, 1), (0x598708, 4), (0x598734, 4)):
        _credits_reference(data, pc, 0x19F56A, symbols["mh4g_startup_title"], register)
    for pc, old, label in (
        (0x597D00, 0x13995E, "author"),
        (0x597DB4, 0x19E3C5, "empty"),
        (0x597E24, 0x19E3C8, "source"),
        (0x597EA0, 0x11B352, "upstream_author"),
        (0x597F48, 0x15954E, "upstream_source"),
    ):
        _credits_reference(data, pc, old, symbols["mh4g_startup_" + label])
    # The four lines are complete strings. Keep the original license and basis
    # as the stock card's two footer lines.
    _code(data, 0x597D88, "528001c2", "52800002")
    _code(data, 0x597E00, "52800162", "52800002")
    _code(data, 0x597F20, "52800402", "52800002")
    _credits_reference(data, 0x597FF0, 0x171D64, 0x19E3C8)
    _credits_reference(data, 0x598004, 0x0FEDFF, 0x15954E)


def _layout(data: bytearray, locate=identity) -> bytes:
    table_start = locate(0x29041C + 49 * 24)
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
    address = locate(runtime_address("layout_manager_address", 0xD5E050))
    low = address & 0xFFF
    instructions[4] = _adrp(LAYOUT+16, address, 10)
    instructions[5] = 0xB940014A | ((low // 4) << 10)
    instructions[13] = branch(LAYOUT+52, locate(0x8C13E8))
    instructions[16] = _adrp(LAYOUT+64, address, 14)
    instructions[17] = 0xB94001CE | ((low // 4) << 10)
    instructions[23] = branch(LAYOUT+92, locate(0x8C1D84))
    instructions[25] = branch(LAYOUT+100, locate(0x8C1D84))
    _patch_branch(data, locate(0x8C13E4), 0xAA1103EA, LAYOUT)
    _patch_branch(data, locate(0x8C1D80), 0x9BBC0D8C, LAYOUT+56)
    return struct.pack(f"<{len(instructions)}I", *instructions) + table


def _append_executable_segment(data: bytearray, payload: bytes, state=STATE, size=STATE_BYTES) -> None:
    """Keep the original VMAs. Map the new headers together with the RX adapter."""
    phoff, = struct.unpack_from("<Q", data, 32)
    entsize, count = struct.unpack_from("<HH", data, 54)
    if phoff != 64 or entsize != 56 or count != 9:
        raise ValueError("unexpected official ELF program headers")
    headers = [list(struct.unpack_from("<II6Q", data, phoff+i*entsize)) for i in range(count)]
    if headers[0][0] != 6 or headers[3][0:2] != [1, 6] or headers[3][3]+headers[3][6] != state:
        raise ValueError("unexpected official ELF writable segment")
    headers[3][6] += size
    if ((state + size + PAGE - 1) & -PAGE) > SEGMENT:
        raise ValueError("official callback writable state overlaps executable segment")
    offset = (len(data)+PAGE-1) & -PAGE
    # Some Android native bridges require the program table in the first page.
    # Reuse the PT_NOTE slot, keeping the GNU note bytes in the first load segment.
    if headers[-1][0] != 4 or headers[-1][2] != 0x238:
        raise ValueError("unexpected official host note")
    length = (CODE-SEGMENT+len(payload)+1024+PAGE-1) & -PAGE
    headers[-1] = [1, 5, offset, SEGMENT, SEGMENT, length, length, PAGE]
    data.extend(bytes(offset-len(data) + length))
    for i, header in enumerate(headers):
        struct.pack_into("<II6Q", data, phoff+i*entsize, *header)
    start = offset+CODE-SEGMENT
    data[start:start+len(payload)] = payload


def patch_official_host(original: bytes, llvm_bin=None, menu_font=None, *, vertex_cache=False, version=None) -> bytes:
    profile = gear_vertex_cache_host if vertex_cache else None
    if hashlib.sha256(original).hexdigest() != (profile.SHA256 if profile else OFFICIAL_HOST_SHA256):
        raise ValueError("unexpected official Android libmain.so")
    locate = profile.address if profile else identity
    words = profile.EXPECTED if profile else {}
    data = bytearray(original)

    def hook(site, expected, target, link=False):
        _patch_branch(data, locate(site), words.get(site, expected), target, link)

    patch_runtime_messages(data, *(profile.RODATA if profile else (0xF9980, 0x424FBC)))
    if menu_font:
        # The renderer already draws controls over both screens. Keep the stock
        # draw and hit paths from dropping controls that overlap the lower one.
        _code(data, locate(0x54013C), "aa0003e8 7100203f", "2a1f03e0 d65f03c0")
        hook(0x545EF0, 0x340027C9, locate(0x5463E8))  # The menu pad inlines its own coverage check.
        _code(data, locate(0x64BF00), "1a9803e8", "1a9813e8")  # Verify an update only for the Japanese title.
        # Unknown code reaches the SHA-1 diagnostic. CIA metadata can differ between compatible copies.
        hook(0x64BF44, 0x37F80F79, locate(0x64C130))
        _code(data, locate(0x64C174), "1a8803e8", "1a8813e8")  # Report the Japanese base game.
        _code(data, locate(0x64C7DC), "528c200b", "529ae00b")
        _code(data, locate(0x64C7E8), "72a0024b", "72a0022b")
        _code(data, locate(0x64C804), "1a891173", "2a0b03f3")  # Inspect MH4G main and extra save data.
        config = Path(__file__).resolve().parents[1] / "mh4n/config/mh4g-jpn-zh-onescreen-versions.json"
        expected_code = json.loads(config.read_text(encoding="utf-8"))["versions"][0]["code_sha1"].encode("ascii")
        before = b"c9225f87ca3f65e8537484d029b08b8b04c3717d" + b"\0"
        hash_at = locate(0x1A5773)
        if data[hash_at:hash_at + len(before)] != before or len(expected_code) != 40:
            raise ValueError("unexpected update hash in the official verifier")
        data[hash_at:hash_at + 40] = expected_code
        # The other stock entries recognize 4U code, which cannot be a 4G update.
        hook(0x65539C, 0xD0FFD661, locate(0x6553E4))
    else:
        _code(data, locate(0x64BC34),
              "37000269 35000248 b94133e8 0a180108 7100051f 54001581 6b1c02df 54001540",
              "6b1c02df 54000081 35000228 37000209 140000ad b94133e8 6a18011f 54001540")
        _code(data, locate(0x64BD68), "940021a3", "94002485")
        _code(data, locate(0x64C7F4), "1a9f17e8", "52800028")
        _code(data, locate(0x64C804), "1a891173", "1a8912d3")
    # update_shift has reset both sides to the saved geometry at this point.
    # Always take its existing early return so drawing and hit testing agree.
    hook(0x531D88, 0x34001508, locate(0x532028))
    # A tap still takes the stock glow branch. Skip the directional swipe overlay.
    hook(0x535334, 0x1E220100, locate(0x5354EC))
    _immediate(data, locate(0x567438), 0x7534, 0x6734)

    with tempfile.TemporaryDirectory() as temp:
        sources = locale_sources(Path(temp), menu_font, version) if menu_font else ()
        measure = bool(profile and sources and version is not None and version >= 74)
        linker = official_linker_script(bool(sources), locate)
        if measure:
            if locate(STATE) != 0xd5b1a0:
                raise ValueError("unexpected writable state for diagnostics")
            # Use the stock 1.0.2.5 click, including the user's Controls/Haptics setting.
            if (locate(0xc94410)!=0xc97410 or data[0x53922c:0x539230]!=bytes.fromhex("fd7bbaa9")
                    or data[0x5349d0:0x5349d4]!=bytes.fromhex("28411739")):
                raise ValueError("Unexpected stock touch/haptic layout")
            linker = "stock_haptic_tap = 0x53922c; stock_stick_sprint = 0xc975d0; gear_dial92 = 0xd5bff0; dial92_host_controls = 0x540518;\n" + gear_load74.LINK + linker
            sources = (*sources, SCRIPTS / "gear_load74.c")
        code, symbols = linked_callbacks(llvm_bin, linker, sources)
    if profile and sources:
        # 1.0.2.5 Interpreter::Run. A nested guest BL can bypass the translated entry hook.
        _patch_branch(data, 0x70FFBC, 0x9400CE25, symbols["gear_box_step"], True)
        # First guest call, before CodeLibrary::Find. Only in this pinned host.
        _patch_branch(data, 0xA1F118, 0x94000940, symbols["gear_gx_find"], True)
    if symbols["register_menu_hook"] != CODE:
        raise ValueError("unexpected official callback load address")
    payload = bytearray(code)
    layout = _layout(data, locate)
    start = LAYOUT-CODE
    if any(payload[start:start+len(layout)]):
        raise ValueError("official callbacks intersect the layout adapter")
    payload[start:start+len(layout)] = layout
    for pc, expected, dst, link in HOOKS:
        if profile and menu_font and version is not None and dst == "append_credits_site":
            continue
        hook(pc, expected, symbols[dst], link)
    if menu_font:
        if profile:
            # The Gear editor can force the lower screen visible in dual mode.
            # Use the resulting Layout::shown for the shortcut crop and GPU mode.
            _code(data, 0x51767C, "794c43e8 3dc183e0 3dc187e1 7907a3e8",
                  "794c43f8 3dc183e0 3dc187e1 7907a3f8")
            _code(data, 0x5176F0, "b94113e9", "395883e9")
            if version is not None:
                _patch_startup_credits(data, symbols)
                if version >= 72:
                    gear_sections.install(data, symbols, _patch_branch)
                if measure:
                    gear_load74.install(data, symbols, _patch_branch)
                    _patch_branch(data, 0x540514, 0xa9be7bfd, symbols["dial92_controls"], False)
                hook(0x60DB88, 0xD10243FF, symbols["mh4g_texture_rows"])
        hook(0x591D94, 0xB0FFDD69, locate(0x591EB0))  # Skip the redundant Import save row.
        hook(0x5968AC, 0xB0003853, locate(0x59693C))  # Preserve startup credits and manually opened cards.
        # Code-writing cheats use the same row styling and toggle as other cheats.
        hook(0x5900CC, 0x34000288, locate(0x59011C))
        hook(0x5901C4, 0x340006E8, locate(0x5902A0))
        hook(0x591FCC, 0xB0FFDCE9, locate(0x5920E0))  # The log action now lives on the main System page.
        for pc, expected, name, link in (
            (0x51E04C, 0xB94000E9, "mh4g_compute_layout", False),
            (0x5172DC, 0x370000E0, "mh4g_idle_settings_check", False),
            (0x52E3C8, 0x941C6726, "mh4g_touch_frame", True),
            (0x52EDB8, 0x540000C0, "mh4g_bottom_touch_priority", False),
            (0x52F754, 0x94005DFD, "mh4g_item_swipe", True),
            (0x52F794, 0x94005DED, "mh4g_item_swipe", True),
            (0x5DF634, 0x94199D4F, "mh4g_save_single_screen", True),
            (0x5443B4, 0x71002F9F, "mh4g_screen_edit_commit", False),
            (0x5CFFC4, 0x360059A8, "mh4g_screen_button_rows", False),
            (0x5BF790, 0x39000109, "mh4g_store_screen_switch", False),
            (0x5BF820, 0x39000109, "mh4g_store_screen_switch", False),
            (0x8B97A0, 0x38744B48, "mh4g_camera_target_ui", False),
            (0x8B9854, 0x38744B4A, "mh4g_camera_target_match", False),
            (0x8B991C, 0x113422A8, "mh4g_camera_choose_z", False),
            (0x8B9924, 0x113402A8, "mh4g_camera_choose_x", False),
            (0x8B9A78, 0x11342288, "mh4g_camera_aim_z", False),
            (0x8B9A80, 0x11340288, "mh4g_camera_aim_x", False),
            (0x8B9AB4, 0x11341288, "mh4g_camera_aim_y", False),
            (0x8B9B98, 0x1E214000, "mh4g_camera_follow_yaw", False),
            (0x53F634, 0xD100C3FF, "mh4g_gear_geometry", False),
            (0x58F1FC, 0x940076D0, "mh4g_cheat_actions", True),
            (0x62B124, 0x94036E25, "mh4g_cheat_list_hook", True),
            (0xA1D9E0, 0xD63F0300, "mh4g_dynamic_init_hook", True),
            (0x709C94, 0x940C7660, "mh4g_dynamic_store", True),
            (0x709CE8, 0x940C764B, "mh4g_dynamic_store", True),
            (0x709D3C, 0x940C7636, "mh4g_dynamic_store", True),
            (0x5DBCC4, 0x1E204120, "mh4g_cheat_wrap_hook", True),
            (0x5DBF18, 0x940479EE, "mh4g_cheat_row_hook", True),
            (0x5DD418, 0x94040CFC, "mh4g_cheat_row_draw", True),
            (0x590D48, 0x1400B9F9, "mh4g_update_row_hook", False),
            (0x5D4484, 0x97FF5D0E, "mh4g_log_location", True),
            (0x606898, 0x97FD92EA, "mh4g_onescreen_menu_entry", True),
            (0x99FA14, 0x94090791, "mh4g_main_save", True),
            (0x99FB34, 0x94090749, "mh4g_main_meta", True),
            (0x99B940, 0x940917C6, "mh4g_extra_save", True),
            (0x99BCA0, 0x940916EE, "mh4g_extra_save", True),
            (0x99BF34, 0x94091649, "mh4g_extra_save", True),
            (0x99C2C8, 0x94091564, "mh4g_extra_save", True),
            (0x9AA1D4, 0x9408DDA1, "mh4g_event_save", True),
            (0x52E38C, 0x941C6729, "mh4g_draw_title_version", True),
            (0x5AB8BC, 0xD10143FF, "mh4g_settings_tr", False),
            (0x54B2F4, 0xA9BD7BFD, "mh4g_touch_text", False),
            (0x5AFA68, 0xD10143FF, "mh4g_chat_text", False),
            (0x64BC34, 0x37000269, "mh4g_verify_regions", False),
            (0x64C180, 0x12167AC8, "mh4g_verify_japan_base", False),
            (0x64C1A0, 0xF9401722, "mh4g_verify_base_en", True),
            (0x64C208, 0xF9401B22, "mh4g_verify_base_es", True),
            (0x64D5E8, 0xF9401682, "mh4g_verify_patch_en", True),
            (0x64D654, 0xF9401A82, "mh4g_verify_patch_es", True),
            (0x65522C, 0xA9BC7BFD, "mh4g_verify_format", False),
            (0x52DB6C, 0x9406E847, "mh4g_menu_font", True),
            (0x52DBA4, 0x9406E839, "mh4g_menu_font", True),
        ):
            hook(pc, expected, symbols[name], link)
        # Only the settings UI's draw calls are redirected. Measuring and drawing
        # the same translated text preserves wrapping and row placement.
        menu_calls = {
            0x6BA474: "mh4g_menu_measure",
            0x6EEB18: "mh4g_font_measure",
            0x6E3B60: "mh4g_menu_draw",
        }
        touch_calls = {**menu_calls, 0x5360FC: "mh4g_touch_format"}
        for start, end, callers in ((0x594D04, 0x5BFE00, menu_calls), (0x532070, 0x55DC00, touch_calls)):
            callers = {locate(address): name for address, name in callers.items()}
            for pc in range(locate(start), locate(end), 4):
                op, = struct.unpack_from("<I", data, pc)
                if op >> 26 != 0x25:
                    continue
                target = pc + (((op & 0x1FFFFFF) - (op & 0x2000000)) * 4)
                if target in callers:
                    _patch_branch(data, pc, op, symbols[callers[target]], True)
        # The embedded font can be used even if the device has no stock sans path.
        hook(0x52DB2C, 0x3600017A, locate(0x52DB58))
        _code(data, locate(0x52DB54), "3700011a", "d503201f")
    _append_executable_segment(data, payload, locate(STATE), 0xe60 if measure else STATE_BYTES)
    return bytes(data)
