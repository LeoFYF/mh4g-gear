// AI水印：AI_GEN_WATERMARK::GNL#GPT6#cdo_mkt#20261203#FIX#在游戏帧结束时记录单屏标题状态
// Gear 1.0.2 ARM64 host adapters. All addresses are image-relative at link
// time. The inner menu implementation remains the one shipped with Gear.
.text
.p2align 2
.global register_menu_hook
register_menu_hook:
    ldr x9, [x23, #24]              // RCodeInfo.title_id
    mov x10, #0xd700
    movk x10, #0x11, lsl #16
    movk x10, #0x4, lsl #48
    cmp x9, x10
    b.ne .Lregister_original
    ldr w9, [x23, #20]              // RCodeInfo.text_crc32
    mov w10, #0xb6db
    movk w10, #0xabc3, lsl #16
    cmp w9, w10
    b.ne .Lnext
    mov w9, #0xe220
    movk w9, #0xad, lsl #16
    cmp w0, w9
    b.ne .Lobject
    adrp x9, gear_frame
    add x9, x9, :lo12:gear_frame
    cmp x1, x9
    b.ne .Lnext
    adr x1, jpn_frame
    br x8                           // return through Install's normal result check
.Lobject:
    mov w9, #0xf458
    movk w9, #0xac, lsl #16
    cmp w0, w9
    b.ne .Lcamera
    adrp x9, gear_object
    add x9, x9, :lo12:gear_object
    cmp x1, x9
    b.ne .Lnext
    adr x1, jpn_object
    br x8
.Lcamera:
    mov w9, #0x2f70
    movk w9, #0xbe, lsl #16
    cmp w0, w9
    b.ne .Laids
    adrp x9, gear_camera
    add x9, x9, :lo12:gear_camera
    cmp x1, x9
    b.ne .Lnext
.Lregister_original:
    br x8
.Laids:
    stp x8, x30, [sp, #-32]!
    str w0, [sp, #16]
    bl jpn_select_aid
    mov x1, x0
    ldr w0, [sp, #16]
    ldp x8, x30, [sp], #32
    cbnz x1, .Lregister_original
.Lnext:
    mov x28, x23                    // info for Install's next iteration
    b gear_next_hook

.global menu_ui_title
menu_ui_title:
    stp x29, x30, [sp, #-16]!
    mov x29, sp
    bl gear_content_title
    mov x9, #0xd700
    movk x9, #0x11, lsl #16
    movk x9, #0x4, lsl #48
    cmp x0, x9
    mov x9, #0x6300
    movk x9, #0x12, lsl #16
    movk x9, #0x4, lsl #48
    csel x0, x9, x0, eq             // the three callers compare with Gear's USA ID
    ldp x29, x30, [sp], #16
    ret

.global jpn_frame
jpn_frame:
    stp x19, x20, [sp, #-64]!
    stp x29, x30, [sp, #16]
    add x29, sp, #16
    mov x19, x0
    mov x20, x1
    bl jpn_before_aids
    mov x0, x19
    adrp x9, single_screen_option
    ldrb w1, [x9, :lo12:single_screen_option]
    mov w2, wzr                     // this guest profile uses a 400-pixel top screen
    adrp x9, jpn_roster_this_frame
    strb wzr, [x9, :lo12:jpn_roster_this_frame]
    add x8, sp, #32                 // libc++ string result (indirect result register)
    bl one_frame
    adrp x9, jpn_roster_this_frame
    ldrb w10, [x9, :lo12:jpn_roster_this_frame]
    add x9, x9, :lo12:jpn_roster_visible
    stlrb w10, [x9]
    ldrb w9, [sp, #32]
    ldr x10, [sp, #40]
    lsr w11, w9, #1
    tst w9, #1
    csel x10, x10, x11, ne
    cbz x10, .Lrelease
    add x0, sp, #32
    bl gear_log_string
.Lrelease:
    add x0, sp, #32
    bl gear_destroy_string
    mov x0, x19
    mov x1, x20
#ifdef GEAR_MENU_LOCALE
    bl mh4g_reward_frame
#else
    bl jpn_run_paced_frame
#endif
    mov x0, x19
    bl jpn_after_aids
    mov x0, x19
#ifdef GEAR_MENU_LOCALE
    bl mh4g_update_title_frame
#else
    bl jpn_frame_state
#endif
    ldp x29, x30, [sp, #16]
    ldp x19, x20, [sp], #64
    ret

.global jpn_object
jpn_object:
    stp x19, x20, [sp, #-64]!
    stp x21, x22, [sp, #16]
    stp x23, x30, [sp, #32]
    mov x19, x0
    ldp w20, w21, [x0]              // the guest args before original(ctx)
    blr x1
    ldr x8, [x19, #0xf8]            // RCtx.mem, as used by Gear's own callback
    add w9, w21, #0x1bc
    add w10, w21, #0x83c
    ldr w9, [x8, w9, uxtw]
    ldr w22, [x8, w10, uxtw]
    ubfx w23, w9, #1, #5
    cbz w22, .Lscissor
    mov x0, x19
    mov w1, w20
    mov w2, w23
    mov w3, w22
    bl jpn_note_layout
.Lscissor:
    mov x0, x19
    mov w1, w20
    mov w2, w21
    mov w3, w23
    bl one_scissor
    cbz w22, .Ldone
    mov x0, x19
    mov w1, w20
    mov w2, w21
    mov w3, w22
    mov w4, w23
#ifdef GEAR_LOAD74
    bl jpn_layout78
#else
    bl one_object
#endif
#ifdef GEAR_MENU_LOCALE
    mov x0, x19
    mov w1, w20
    mov w2, w21
    mov w3, w22
    mov w4, w23
    bl jpn_move_hud
#endif
.Ldone:
    ldp x23, x30, [sp, #32]
    ldp x21, x22, [sp, #16]
    ldp x19, x20, [sp], #64
    ret

// The stock camera turn already uses the same input and rig offsets on MH4G.
// Older Japanese libraries without the hunting table still use manual turns.
.global camera_scope
camera_scope:
    adrp x9, layout_manager_address
    ldr w9, [x9, :lo12:layout_manager_address]
    mov w10, #0x7ea0
    movk w10, #0x103, lsl #16
    cmp w9, w10
    b.ne .Lcamera_original
#ifdef GEAR_MENU_LOCALE
    adrp x9, gear_hunt_enemy_address
    ldr w9, [x9, :lo12:gear_hunt_enemy_address]
    mov w10, #0x2214
    movk w10, #0xf1, lsl #16
    cmp w9, w10
    b.eq .Lcamera_original
#endif
    ldr x26, [x19, #0xf8]
    b gear_camera_view
.Lcamera_original:
    cmp w8, #0                     // instruction replaced at the call site
    b gear_camera_lock_on

.section .qol, "ax"
.global keep_lobby_player_panel
keep_lobby_player_panel:
    stp x16, x17, [sp, #-16]!
    cmp w8, #41                     // Gear's default block for ui500_PL_list
    b.ne .Lplace_original
    adrp x16, layout_manager_address
    ldr w16, [x16, :lo12:layout_manager_address]
    mov w17, #0x7ea0
    movk w17, #0x103, lsl #16
    cmp w16, w17
    b.ne .Lplace_original
    ldr x16, [x22, #0xf8]           // RCtx.mem
    mov w17, #0x76b8
    movk w17, #0xf9, lsl #16
    ldr w17, [x16, w17, uxtw]      // sGameControl
    cbz w17, .Lplace_original
    add w17, w17, #0x2b
    ldrb w17, [x16, w17, uxtw]
    cmp w17, #2                     // town / Gathering Hall
    b.ne .Lplace_original
    ldr w17, [x19]                  // current (guest group, placement block) pair
    add w17, w17, #0x44
    ldr w17, [x16, w17, uxtw]
    tbz w17, #10, .Lplace_original  // group is shown
    adrp x16, jpn_roster_this_frame
    mov w17, #1
    strb w17, [x16, :lo12:jpn_roster_this_frame]
    mov w27, #64                    // F_BOTTOM with original size and draw priority
.Lplace_original:
    ldp x16, x17, [sp], #16
    adrp x8, gear_layout_notes_page // overwritten instruction
    b gear_layout_place_next

.global lobby_overlay_wanted
lobby_overlay_wanted:
    ldr w0, [sp, #0x3e0]            // SDL_main's DisplayOptions.mode
    b jpn_lobby_bottom_wanted

.global append_about_site
append_about_site:
    adr x1, .Labout_site
    mov w2, #.Labout_site_end - .Labout_site
    b gear_string_append

.global append_credits_site
append_credits_site:
    adr x1, .Lcredits_site
    mov w2, #.Lcredits_site_end - .Lcredits_site
    b gear_string_append

.Labout_site:
    .ascii " github.com/khorne-hub/4u-native\nMH4G Gear (unofficial): https://github.com/LeoFYF/mh4g-gear"
.Labout_site_end:
.Lcredits_site:
    .ascii " github.com/khorne-hub/4u-native | Unofficial MH4G adaptation"
.Lcredits_site_end:

.p2align 2
.global verify_compatible_library
verify_compatible_library:
    // Verify Game Files has already checked ELF and any inside/sidecar conflict.
    // Its candidate ID is the libc++ string at x29 - 0xd0.
    stp x16, x17, [sp, #-16]!
    sub x16, x29, #0xd0
    cbnz w19, .Llong_library_id
    ldrb w17, [x16], #1
    cmp w17, #32
    b.eq .Lcompare_library_id
    b .Lincompatible_library
.Llong_library_id:
    ldr x17, [x16, #8]
    cmp x17, #16
    b.ne .Lincompatible_library
    ldr x16, [x16, #16]
.Lcompare_library_id:
    adr x17, .Llegacy_library_id
    ldr x8, [x16]
    ldr x17, [x17]
    cmp x8, x17
    b.ne .Lincompatible_library
    adr x17, .Llegacy_library_id
    ldr x8, [x16, #8]
    ldr x17, [x17, #8]
    cmp x8, x17
    b.ne .Lincompatible_library
    ldp x16, x17, [sp], #16
    cbnz w19, .Laccept_long_id
    b gear_verify_short_id_ok
.Laccept_long_id:
    b gear_verify_long_id_ok
.Lincompatible_library:
    ldp x16, x17, [sp], #16
    ldrb w8, [sp, #0x300]
    b gear_verify_id_error
.p2align 3
.Llegacy_library_id:
    .ascii "1f3ea6fffd40f394"

// The original gather helper uses USA save and quest offsets as immediates.
// These instruction replacements preserve NZCV and all registers but the
// original destination. The two encodings are chosen from the live game map.
.macro region_imm name, finish, dst, usa, jpn
.global \name
\name:
    stp x16, x17, [sp, #-16]!
    adrp x16, layout_manager_address
    ldr w16, [x16, :lo12:layout_manager_address]
    mov w17, #0x7ea0
    movk w17, #0x103, lsl #16
    eor \dst, w16, w17
    ldp x16, x17, [sp], #16
    cbz \dst, 1f
    mov \dst, #\usa
    b \finish
1:
    mov \dst, #\jpn
    b \finish
.endm

region_imm gather_save_before, resume_save_before, w12, 0xf236, 0xf232
region_imm gather_save_after, resume_save_after, w11, 0xf236, 0xf232
region_imm gather_save_more, resume_save_more, w9, 0xf236, 0xf232
region_imm gather_rare_more, resume_rare_more, w11, 0xf237, 0xf233
region_imm gather_save_restore, resume_save_restore, w8, 0xf236, 0xf232
region_imm gather_rare_restore, resume_rare_restore, w11, 0xf237, 0xf233
region_imm gather_note_1, resume_note_1, w10, 0xe220, 0xda18
region_imm gather_note_2, resume_note_2, w10, 0xe220, 0xda18
region_imm gather_note_3, resume_note_3, w10, 0xe220, 0xda18
region_imm gather_quest_id, resume_quest_id, w10, 0xad50, 0xad4c
region_imm gather_note_4, resume_note_4, w10, 0xe220, 0xda18
region_imm gather_note_5, resume_note_5, w8, 0xe220, 0xda18
