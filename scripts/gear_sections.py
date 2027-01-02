"""Pinned Android 1.0.2.5 registration changes. All addresses are profile VAs."""
import struct

LINK = """
section_page = 0x56e78c;
hunter72 = 0xd5b270;
menu_batch = 0xd5b4e8;
ini_boolean = 0x611b10;
ini_setting = 0x60f4ac;
ini_casecmp = 0xc4a6c0;
game_ini72 = 0xca0708;
game_mutex72 = 0xca06e0;
app_ini72 = 0xca2b90;
app_mutex72 = 0xca2b68;
app_loaded72 = 0xca2c39;
queue_live72 = 0x56a760;
ini_fopen = 0xc49ce0;
ini_fread = 0xc4b510;
ini_ferror = 0xc4b3f0;
ini_fclose = 0xc49eb0;
ini_open = 0xc4dde0;
ini_write = 0xc4a6b0;
ini_sync = 0xc4ddf0;
ini_close = 0xc4b880;
ini_rename = 0xc49be0;
ini_unlink = 0xc4a010;
ini_errno = 0xc4ba40;
ini_access = 0xc4b0c0;
ini_malloc = 0xc4ca90;
ini_free = 0xc4caa0;
ini_strlen = 0xc49bc0;
ini_memcmp = 0xc49c30;
ini_snprintf = 0xc4e0b0;
h72_hold = 0xc95198;
h72_flex = 0xc95199;
h72_sharpen = 0xc9519a;
h72_bow = 0xc95179;
h72_yaw = 0xd43cc4;
h72_locked = 0xd43a08;
h72_hand = 0xd43a00;
h72_camera = 0xd43bc0;
h72_atan2 = 0xc4b620;
reward_state = 0xd5b2b0;
reward_no_limit = 0xc9519b;
reward_send_all = 0xc9519c;
section_header = 0x5b25c4;
section_set_text = 0x520a20;
section_switch = 0x5abdf8;
section_pad_buttons = 0x588db0;
section_deadzone = 0x5b7c38;
section_bow = 0x57d070;
section_reset_bow_lock = 0x57d250;
section_lock = 0xca0b8f;
section_qol = 0xca09c0;
section_verify = 0x5cd7c4;
section_hd_reset = 0x592f2c;
section_hunting = 0x584650;
section_reset_start = 0x5d0128;
section_reset_done = 0x5d4680;
section_icon_end = 0x5a5d6c;
section_polyline = 0x6e1b94;
scene_settings_open = 0x52ef44;
scene_town_available = 0x55ed9c;
scene_r3_binding = 0xc92384;
scene_town_binding = 0xc92388;
scene_r3_original = 0x535ff0;
scene_mode_result = 0x540580;
scene_mode_original = 0x54088c;
scene_map_toggle = 0x5478dc;
scene_stock_icon = 0x559c6c;
section_add_choice = 0x5b8dd4;
"""

def install(data, symbols, patch_branch):
    # gear_no_reset also registers the always-visible pad editor. Both the
    # reset and visibility functors must be empty at that registration site.
    if (struct.unpack_from("<I", data, 0x60716c)[0] != 0xf9002bff or
            struct.unpack_from("<I", data, 0x607188)[0] != 0xf90013ff):
        raise ValueError("unexpected menu reset or visibility callback")

    # Keep the existing touch control and native gamepad dispatch. All four
    # sites are verified against the pinned 1.0.2.5 Android host.
    for site, word, name, link in (
        (0x535fec, 0xa9be7bfd, "scene_r3_gate", False),
        (0x54080c, 0x35000408, "scene_visible_gate", False),
        (0x5307e8, 0x94005c3d, "scene_map_press", True),
        (0x555634, 0x9400118e, "scene_icon_gate", True),
    ):
        patch_branch(data, site, word, symbols[name], link)

    def change(offset, fmt, old, new):
        if struct.unpack_from(fmt, data, offset)[0] != old:
            raise ValueError(f"unrecognized settings host at {offset:#x}")
        struct.pack_into(fmt, data, offset, new)

    # libc++ page names and keys in .data.rel.ro are local RELATIVE
    # relocations. Rotate both arrays. The chat shortcut selects Multiplayer.
    for at, old, new in (
        (0x40da0, 0x15dbf3, 0x1945de), (0x40db8, 0x1945de, 0x15dbd8),
        (0x40dd0, 0x15dbd8, symbols["gear_files_label"]),
        (0x41388, 0x1287d4, 0x19e6be), (0x413a0, 0x19e6be, 0x18676e),
        (0x413b8, 0x18676e, 0x1287d4),
    ):
        if struct.unpack_from("<Q", data, at-8)[0] != 1027:
            raise ValueError("expected R_AARCH64_RELATIVE")
        change(at, "<Q", old, new)
    change(0x595df0, "<I", 0x52800060, 0x52800040)
    # page_title uses a second, inlined id-to-index mapping. Keep the
    # internal eight-character id of the retired tab for this lookup.
    change(0x600fa8, "<I", 0x52800048, 0x52800088)
    change(0x601000, "<I", 0x52800068, 0x52800048)
    change(0x601038, "<I", 0x52800088, 0x52800068)
    # Retain hunters for multiplayer, the hammer for mods and draw a folder for files.
    change(0x5a51c8, "<I", 0x540037c1, 0x14000000 | ((0x5a5770-0x5a51c8)//4))
    change(0x5a53d4, "<I", 0x54001ce0, 0x54000000 | (((0x5a5c50-0x5a53d4)//4) << 5))
    change(0x5a53dc, "<I", 0x540043a0, 0x54000000 | ((((0x5a51cc-0x5a53dc)//4) & 0x7ffff) << 5))
    patch_branch(data, 0x5a51cc, 0x529999a8, symbols["gear_folder_mark"])
    patch_branch(data, 0x5d0120, 0x7100191f, symbols["gear_reset_check"])
    # The new hunt page already has a title. The caller owns its temporaries.
    change(0x5847c8, "<I", 0x9400b77f, 0xd503201f)
    # Lock-on gets an independent callback. The rest of the stock function
    # still builds Bow aim with the stock help text and condition handling.
    change(0x57d0b8, "<I", 0x94010bb2, 0xd503201f)
    for site, word, name in (
        (0x59be34, 0x941ab7a3, "menu_updates72"),
        (0x5dfdc4, 0x9419ad53, "menu_stage72"),
        (0x5dff5c, 0x9419aced, "menu_stage72"),
        (0x5e1b7c, 0x9419a601, "menu_commit72"),
        (0x584f04, 0x9400cfb4, "gear_number_options"),
        (0x585700, 0x9400cdb5, "gear_number_options"),
        (0x585e4c, 0x9400cbe2, "gear_number_options"),
        # The inline ? panel lies outside the picker's translated draw range.
        # Use its existing measurement and rendering wrappers for the whole string.
        (0x5dee60, 0x94044283, "mh4g_font_measure"),
        (0x5df0f4, 0x940415f0, "mh4g_menu_draw"),
        (0x58918c, 0x9400a50e, "gear_gather_title"),
        (0x57f1e4, 0x9400e295, "gear_pad_deadzone"),
        (0x604298,0x97fda93d,"gear_external_page"),
        (0x604340,0x97fda913,"gear_add_page"),
        (0x6043e8, 0x97fda8e9, "gear_cheat_page"),
        (0x604484, 0x97fda8c2, "gear_hunt_page"),
        (0x604520, 0x97fda89b, "gear_gather_page"),
        (0x6046f4, 0x97fda826, "gear_saves_page"),
        (0x6045bc, 0x97fda874, "gear_texture_page"),
        (0x604bd4, 0x97fd9c46, "gear_controls_lock"),
        (0x606984, 0x97fd94da, "gear_hunt"),
        (0x606e1c, 0x97fd93b4, "gear_pad_reset"),
        (0x606f04, 0x97fd937a, "gear_gather"),
        (0x606fec, 0x97fd9340, "gear_gather"),
        (0x6070d4, 0x97fd9306, "gear_gather"),
        (0x6071a8, 0x97fd92d1, "gear_no_reset"),
        (0x607290, 0x97fd9297, "gear_gather_extra"),
        (0x607608, 0x97fd91b9, "gear_aid_extras"),
        (0x607df4, 0x97fd8fbe, "gear_texture_toggle"),
        (0x607edc, 0x97fd8f84, "gear_texture_size"),
    ):
        patch_branch(data, site, word, symbols[name], True)
    # Retire old pages and their reset callbacks. No hidden duplicate DLC,
    # native list or system game/code entry can alter the new owner's state.
    for at, word in ((0x604790,0x97fda7ff),
                     (0x607520,0x97fd91f3), (0x6076f0,0x97fd917f), (0x607d20,0x97fd8ff3)):
        change(at, "<I", word, 0xd503201f)
