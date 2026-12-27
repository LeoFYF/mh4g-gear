// AI水印：AI_GEN_WATERMARK::GNL#GPT6#cdo_mkt#20261203#FIX#翻译聊天设置格式化前的界面文案
// AI水印：AI_GEN_WATERMARK::GNL#GPT6#cdo_mkt#20261203#FIX#翻译布局编辑器的动态格式
.text
.p2align 2

.global stock_compute_layout
stock_compute_layout:
    ldr w9, [x7]
    b stock_compute_layout_continue

// A horizontal item-HUD swipe uses the same native preview and release as a long press.
.global mh4g_item_swipe
mh4g_item_swipe:
    adrp x8, stock_touch_item_state
    add x8, x8, :lo12:stock_touch_item_state
    ldr w9, [x8, #0x18]             // hunt
    cmp w9, #2
    b.ne .Litem_swipe
    ldr w9, [x8]                    // item HUD visible
    cmp w9, #1
    b.ne .Litem_swipe
    adrp x8, stock_touch_bar_open
    ldrb w9, [x8, :lo12:stock_touch_bar_open]
    cbnz w9, .Litem_swipe
    ldr x9, [x21]                   // active finger ID from touch_event
    adrp x10, stock_touch_bar_finger
    str x9, [x10, :lo12:stock_touch_bar_finger]
    mov w9, #1
    strb w9, [x8, :lo12:stock_touch_bar_open]
.Litem_swipe:
    b stock_item_swipe

// At the stock lower-screen bounds branch, keep the stylus path for empty space.
// A visible control takes its finger through the existing button dispatch.
.global mh4g_bottom_touch_priority
mh4g_bottom_touch_priority:
    b.ne .Ltouch_priority_quick_items
    adrp x8, stock_touch_visible
    ldrb w8, [x8, :lo12:stock_touch_visible]
    cbz w8, .Ltouch_priority_unclaimed

    adrp x8, stock_touch_run_lock
    ldrb w8, [x8, :lo12:stock_touch_run_lock]
    cbz w8, .Ltouch_priority_hit
    adrp x8, stock_touch_stick_on
    ldrb w8, [x8, :lo12:stock_touch_stick_on]
    cbnz w8, .Ltouch_priority_hit
    ldr q5, [sp, #0x10]
    fmov s0, s5
    mov s1, v5.s[1]
    bl stock_touch_on_lock_circle
    tbnz w0, #0, .Ltouch_priority_assign

.Ltouch_priority_hit:
    add x0, x24, #8                // State::layout
    ldr q5, [sp, #0x10]             // touch position in window pixels
    fmov s0, s5
    mov s1, v5.s[1]
    ldp s2, s3, [x24]              // window dimensions
    mov w8, #0x28f6
    movk w8, #0x3f9c, lsl #16      // stock 1.22 hit slop
    fmov s4, w8
    adrp x8, stock_touch_stick_on
    ldrb w8, [x8, :lo12:stock_touch_stick_on]
    cmp w8, #0
    cset w2, eq                    // claim the visible stick while it is free
    adrp x8, stock_touch_menu
    ldrb w3, [x8, :lo12:stock_touch_menu]
    mov w4, wzr                    // outside the editor
    str xzr, [sp, #-16]!
    mov x1, sp                     // part output also enables the attack seam
    bl stock_touch_hit
    add sp, sp, #16
    tbnz w0, #31, .Ltouch_priority_unclaimed
.Ltouch_priority_assign:
    ldr q5, [sp, #0x10]
    b stock_touch_assign_finger
.Ltouch_priority_quick_items:
    b stock_touch_quick_items
.Ltouch_priority_unclaimed:
    b stock_touch_unclaimed

// Keep the draft used for persistence and the live screen state in agreement.
// w0 is the new single-screen mode's lower-screen default.
.global mh4g_save_single_screen
mh4g_save_single_screen:
    adrp x8, stock_draft_lower_screen
    ldrb w9, [x8, :lo12:stock_draft_lower_screen]
    adrp x10, stock_saved_lower_screen
    ldrb w10, [x10, :lo12:stock_saved_lower_screen]
    cmp w9, w10
    csel w0, w0, w9, eq
    strb w0, [x8, :lo12:stock_draft_lower_screen]
    b stock_set_lower_screen

.global mh4g_idle_settings_check
mh4g_idle_settings_check:
    tbnz w0, #0, .Lsettings_open
    b idle_settings_continue
.Lsettings_open:
    cmp x26, #400                   // the stock time since the last window event
    b.lo .Lsettings_redraw
    ldr w8, [sp, #0xc4]            // the game was paused by the settings
    tbz w8, #0, .Lsettings_redraw
    mov w19, #67                    // idle menu redraw interval, in ms
    b idle_settings_continue
.Lsettings_redraw:
    b idle_settings_redraw

// The stock solver uses the USA target byte and the feet as its aim origin.
// MH4G selects an ordinal in the host and uses its hunting HUD's model centre.
.macro jpn_camera_layout label
    adrp x14, layout_manager_address
    ldr w14, [x14, :lo12:layout_manager_address]
    mov w15, #0x7ea0
    movk w15, #0x103, lsl #16
    cmp w14, w15
    b.ne \label
.endm

.macro camera_target name, reg, resume
.global \name
\name:
    jpn_camera_layout 1f
    adrp x14, jpn_camera_target
    ldr \reg, [x14, :lo12:jpn_camera_target]
    b \resume
1:
    ldrb \reg, [x26, w20, uxtw]
    b \resume
.endm
camera_target mh4g_camera_target_ui, w8, camera_target_ui_continue
camera_target mh4g_camera_target_match, w10, camera_target_match_continue

.macro camera_position name, monster, legacy, jpn, resume
.global \name
\name:
    jpn_camera_layout 1f
    add w8, \monster, #\jpn
    b \resume
1:
    add w8, \monster, #\legacy
    b \resume
.endm
camera_position mh4g_camera_choose_z, w21, 0xd08, 0x170, camera_choose_z_continue
camera_position mh4g_camera_choose_x, w21, 0xd00, 0x168, camera_choose_x_continue
camera_position mh4g_camera_aim_z, w20, 0xd08, 0x170, camera_aim_z_continue
camera_position mh4g_camera_aim_x, w20, 0xd00, 0x168, camera_aim_x_continue
camera_position mh4g_camera_aim_y, w20, 0xd04, 0x16c, camera_aim_y_continue

.global mh4g_camera_follow_yaw
mh4g_camera_follow_yaw:
    jpn_camera_layout 1f
    fcvtas x27, s2                  // the stock, smoothed yaw step
    ldr x11, [sp, #0x8]             // keep the lock-on indicator's follow time
    adrp x9, camera_followed_at
    str x11, [x9, :lo12:camera_followed_at]
    cbz w27, 2f
    add w9, w21, w27                // input yaw, also applied to both render rig copies
    and w9, w9, #0xffff
    str w9, [x26, w20, uxtw]
    add w10, w23, #0xec4
    ldr w9, [x26, w10, uxtw]
    add w9, w9, w27
    and w9, w9, #0xffff
    str w9, [x26, w10, uxtw]
    add w10, w23, #0xecc
    ldr w9, [x26, w10, uxtw]
    add w9, w9, w27
    and w9, w9, #0xffff
    str w9, [x26, w10, uxtw]
2:
    b camera_follow_finish
1:
    fneg s0, s0
    b camera_pitch_continue

.equ callback_frame_size, 544
.macro save_callback_registers
    sub sp, sp, #callback_frame_size
    stp x0, x1, [sp]
    stp x2, x3, [sp, #16]
    stp x4, x5, [sp, #32]
    stp x6, x7, [sp, #48]
    stp x8, x9, [sp, #64]
    stp x10, x11, [sp, #80]
    stp x12, x13, [sp, #96]
    stp x14, x15, [sp, #112]
    stp x16, x17, [sp, #128]
    stp x18, x30, [sp, #144]
    stp q0, q1, [sp, #160]
    stp q2, q3, [sp, #192]
    stp q4, q5, [sp, #224]
    stp q6, q7, [sp, #256]
    stp q16, q17, [sp, #288]
    stp q18, q19, [sp, #320]
    stp q20, q21, [sp, #352]
    stp q22, q23, [sp, #384]
    stp q24, q25, [sp, #416]
    stp q26, q27, [sp, #448]
    stp q28, q29, [sp, #480]
    stp q30, q31, [sp, #512]
.endm

.macro restore_callback_registers
    ldp q30, q31, [sp, #512]
    ldp q28, q29, [sp, #480]
    ldp q26, q27, [sp, #448]
    ldp q24, q25, [sp, #416]
    ldp q22, q23, [sp, #384]
    ldp q20, q21, [sp, #352]
    ldp q18, q19, [sp, #320]
    ldp q16, q17, [sp, #288]
    ldp q6, q7, [sp, #256]
    ldp q4, q5, [sp, #224]
    ldp q2, q3, [sp, #192]
    ldp q0, q1, [sp, #160]
    ldp x18, x30, [sp, #144]
    ldp x16, x17, [sp, #128]
    ldp x14, x15, [sp, #112]
    ldp x12, x13, [sp, #96]
    ldp x10, x11, [sp, #80]
    ldp x8, x9, [sp, #64]
    ldp x6, x7, [sp, #48]
    ldp x4, x5, [sp, #32]
    ldp x2, x3, [sp, #16]
    ldp x0, x1, [sp]
    add sp, sp, #callback_frame_size
.endm

.global mh4g_screen_edit_commit
mh4g_screen_edit_commit:
    save_callback_registers
    cmp w28, #11                    // E_SAVE, as opposed to E_CANCEL
    cset w0, eq
    bl mh4g_finish_screen_edit
    restore_callback_registers
    cmp w28, #11
    b screen_edit_commit_continue

.global mh4g_screen_button_rows
mh4g_screen_button_rows:
    tbnz w8, #0, .Lcombined_buttons // s_combos_alone, in View::Buttons
    save_callback_registers
    ldr x0, [sp, #(callback_frame_size + 0x28)] // the page's row vector
    bl mh4g_append_settings_button
    restore_callback_registers
    b screen_buttons_list
.Lcombined_buttons:
    b screen_buttons_combined

.global mh4g_store_screen_switch
mh4g_store_screen_switch:
    // add_bool's two callbacks share a store, for activation and left/right.
    adrp x10, gear_settings_shown
    add x10, x10, :lo12:gear_settings_shown
    cmp x8, x10
    b.eq .Lstore_settings_button
    adrp x10, gear_textures_enabled
    add x10, x10, :lo12:gear_textures_enabled
    cmp x8, x10
    b.eq .Lstore_textures_switch
    strb w9, [x8]
    ret
.Lstore_settings_button:
    mov w0, w9
    b mh4g_store_settings_button
.Lstore_textures_switch:
    mov w0, w9
    b mh4g_store_textures_switch

.global mh4g_gear_geometry
mh4g_gear_geometry:
    // touch.cpp's place_raw is shared by drawing, hit testing and corner precedence.
    cmp w1, #8                       // C_SETTINGS
    b.ne .Lusual_geometry
    stp x0, x1, [sp, #-48]!
    stp d0, d1, [sp, #16]
    str x30, [sp, #32]
    adrp x0, gear_hide_settings_env
    add x0, x0, :lo12:gear_hide_settings_env
    bl stock_getenv
    cbz x0, .Lgear_shown
    ldrb w8, [x0]
    cmp w8, #'1'
    b.ne .Lgear_shown
    ldr x30, [sp, #32]
    add sp, sp, #48
    mov w8, #0xc9800000             // well outside the viewport
    fmov s0, w8
    fmov s1, s0
    fmov s2, wzr
    ret
.Lgear_shown:
    ldr x30, [sp, #32]
    ldp d0, d1, [sp, #16]
    ldp x0, x1, [sp], #48
.Lusual_geometry:
    sub sp, sp, #0x30
    b stock_gear_geometry_continue

.global mh4g_settings_tr
mh4g_settings_tr:
    adrp x8, menu_language
    ldr w8, [x8, :lo12:menu_language]
    cbz w8, mh4g_translate_label
    sub sp, sp, #0x50
    b menu_tr_continue

.global mh4g_touch_text
mh4g_touch_text:
    cbnz w0, .Lkeep_language
    adrp x8, menu_language
    ldr w8, [x8, :lo12:menu_language]
    cbnz w8, .Lkeep_language
    mov x0, x1
    b mh4g_translate_label
.Lkeep_language:
    stp x29, x30, [sp, #-0x30]!
    b menu_touch_text_continue

// Keep the chat locale update and translate its selected UI wording before
// the caller formats or combines it.
.global mh4g_chat_text
mh4g_chat_text:
    stp x29, x30, [sp, #-0x10]!
    bl .Lstock_chat_text
    ldp x29, x30, [sp], #0x10
    b mh4g_local_menu_text
.Lstock_chat_text:
    sub sp, sp, #0x50
    b stock_chat_text_continue

.global mh4g_touch_format
mh4g_touch_format:
    // Preserve snprintf's other arguments across the format translation.
    sub sp, sp, #208
    stp x0, x1, [sp]
    stp x2, x3, [sp, #16]
    stp x4, x5, [sp, #32]
    stp x6, x7, [sp, #48]
    str x30, [sp, #64]
    stp q0, q1, [sp, #80]
    stp q2, q3, [sp, #112]
    stp q4, q5, [sp, #144]
    stp q6, q7, [sp, #176]
    add x0, sp, #24
    bl mh4g_touch_format_args
    ldp x0, x1, [sp]
    ldp x2, x3, [sp, #16]
    ldp x4, x5, [sp, #32]
    ldp x6, x7, [sp, #48]
    ldr x30, [sp, #64]
    ldp q0, q1, [sp, #80]
    ldp q2, q3, [sp, #112]
    ldp q4, q5, [sp, #144]
    ldp q6, q7, [sp, #176]
    add sp, sp, #208
    b stock_touch_format

// AI水印：AI_GEN_WATERMARK::GNL#GPT6#cdo_mkt#20261203#FIX#从独立的存档路径生成运行时目录
.macro save_path_hook name, kind
.global \name
\name:
    mov w4, #\kind
    b .Lsave_path
.endm
save_path_hook mh4g_main_save, 0
save_path_hook mh4g_main_meta, 1
save_path_hook mh4g_extra_save, 2
save_path_hook mh4g_event_save, 3
.Lsave_path:
    stp x0, x1, [sp, #-80]!
    stp x2, x3, [sp, #16]
    stp x8, x30, [sp, #32]
    mov x0, x3
    mov w1, w4
    add x2, sp, #48
    bl mh4g_save_path_arg
    cbz w0, .Llegacy_save_path
    adr x0, .Ldirect_save_path
    mov w1, #2
    mov w2, #0xd
    add x3, sp, #48
    b .Lformat_save_path
.Llegacy_save_path:
    ldp x0, x1, [sp]
    ldp x2, x3, [sp, #16]
.Lformat_save_path:
    ldr x8, [sp, #32]
    bl stock_path_format
    ldr x30, [sp, #40]
    add sp, sp, #80
    ret
.Ldirect_save_path:
    .asciz "{}"
.p2align 2

// AI水印：AI_GEN_WATERMARK::GNL#GPT6#cdo_mkt#20261203#FIX#在原生设置的指定位置连接新按钮
.global mh4g_cheat_row_hook
mh4g_cheat_row_hook:
    mov x2, x26                 // Row& in draw_rows' normal row branch
    b mh4g_cheat_row_button

.global mh4g_cheat_list_hook
mh4g_cheat_list_hook:
    stp x0, x8, [sp, #-32]!
    str x30, [sp, #16]
    bl mh4g_reload_cheat_file
    ldr x30, [sp, #16]
    ldp x0, x8, [sp], #32
    b stock_cheat_list

.global mh4g_cheat_wrap_hook
mh4g_cheat_wrap_hook:
    stp x0, x30, [sp, #-16]!
    mov x0, x26
    fmov s0, s9
    fmov s1, s8
    bl mh4g_cheat_wrap
    fmov s9, s0                 // Shared by stock measurement and drawing.
    ldp x0, x30, [sp], #16
    ret

.global mh4g_update_row_hook
mh4g_update_row_hook:
    stp x19, x30, [sp, #-16]!
    mov x19, x0
    bl stock_add_bool
    mov x0, x19
    ldp x19, x30, [sp], #16
    b mh4g_append_system_actions

// Move the original single-screen entry, including its stock row and reset callbacks.
.global mh4g_onescreen_menu_entry
mh4g_onescreen_menu_entry:
    adrp x0, mh4g_controls_page
    add x0, x0, :lo12:mh4g_controls_page
    mov w1, #35
    b stock_menu_entry

.global mh4g_activity_vtable_addr
mh4g_activity_vtable_addr:
    adrp x0, mh4g_activity_vtable
    add x0, x0, :lo12:mh4g_activity_vtable
    ret

.global mh4g_verify_format
mh4g_verify_format:
    // Preserve the variadic integer, SIMD, and indirect return arguments.
    sub sp, sp, #224
    stp x0, x1, [sp]
    stp x2, x3, [sp, #16]
    stp x4, x5, [sp, #32]
    stp x6, x7, [sp, #48]
    stp x8, x30, [sp, #64]
    stp q0, q1, [sp, #80]
    stp q2, q3, [sp, #112]
    stp q4, q5, [sp, #144]
    stp q6, q7, [sp, #176]
    bl mh4g_local_menu_text
    ldr x1, [sp, #8]
    ldp x2, x3, [sp, #16]
    ldp x4, x5, [sp, #32]
    ldp x6, x7, [sp, #48]
    ldp x8, x30, [sp, #64]
    ldp q0, q1, [sp, #80]
    ldp q2, q3, [sp, #112]
    ldp q4, q5, [sp, #144]
    ldp q6, q7, [sp, #176]
    add sp, sp, #224
    stp x29, x30, [sp, #-0x40]!
    b stock_verify_format_continue

.global mh4g_verify_regions
mh4g_verify_regions:
    // The two validity flags and the low title IDs come from the container check.
    ldr w10, [sp, #0x130]
    and w11, w10, w24
    cbz w11, .Lpartial
    cmp w22, w28
    b.eq .Lpartial
    b verify_mismatched_regions
.Lpartial:
    cmp w10, w9
    b.ne .Lwrong_region
    cmp w24, w8
    b.eq .Lcorrect_region
.Lwrong_region:
    b verify_requires_japan
.Lcorrect_region:
    b verify_update_details

.global mh4g_verify_japan_base
mh4g_verify_japan_base:
    // The base is identified by program ID. The known code is in the update.
    adrp x25, verify_base_record
    add x25, x25, :lo12:verify_base_record
    b verify_show_base

.macro verify_label dst, literal
.global \dst
\dst:
    adrp x2, \literal
    add x2, x2, :lo12:\literal
    ret
.endm
// For dynamic report lines the two localized arguments are chosen before formatting.
.macro verify_chinese_label dst, english, chinese
.global \dst
\dst:
    adrp x2, \english
    add x2, x2, :lo12:\english
    adrp x16, menu_language
    ldr w16, [x16, :lo12:menu_language]
    cbnz w16, 1f
    adrp x2, \chinese
    add x2, x2, :lo12:\chinese
1:
    ret
.endm
verify_chinese_label mh4g_verify_base_en, mh4g_verify_region_en, mh4g_verify_region_zh
verify_label mh4g_verify_base_es, mh4g_verify_region_es
verify_chinese_label mh4g_verify_patch_en, mh4g_verify_update_en, mh4g_verify_update_zh
verify_label mh4g_verify_patch_es, mh4g_verify_update_es

.text
.global gear_folder_mark
gear_folder_mark:
    mov x0, x22
    mov w1, w21
    ldr s0, [sp, #0x210]
    ldr s1, [sp, #0x214]
    ldr s2, [sp, #0x150]
    fmov s3, s12
    bl gear_paint_folder
    b section_icon_end

.global gear_reset_check
gear_reset_check:
    // The directly applied external pages have no draft to reset. Only skip
    // these two "gx.head.*" headers in Mods, never the other sections.
    cmp w8, #3
    b.ne .Lreset_other
    stp x9, x10, [sp, #-16]!
    ldr x9, [sp, #0x38]
    ldr x9, [x9]
    cbz x9, .Lreset_keep_mod
    ldrb w10, [x9]
    tbnz w10, #0, .Lreset_keep_mod
    ldur w9, [x9, #1]
    mov w10, #0x7867
    movk w10, #0x682e, lsl #16
    cmp w9, w10
    ldp x9, x10, [sp], #16
    b.eq .Lskip_reset
    b .Lkeep_reset
.Lreset_keep_mod:
    ldp x9, x10, [sp], #16
    b .Lkeep_reset
.Lreset_other:
    cmp w8, #6
    b.eq .Lskip_reset
    cmp w8, #4
    b.ne .Lkeep_reset
    // Only the texture draft has resettable settings on the file tab.
    // First row ids are page.gameplay/saves, save.main or textures.enabled.
    ldr x8, [sp, #0x28]
    ldr x8, [x8]
    cbz x8, .Lskip_reset
    ldrb w8, [x8, #1]
    cmp w8, #'t'
    b.eq .Lkeep_reset
.Lskip_reset:
    b section_reset_done
.Lkeep_reset:
    b section_reset_start

// Same prologue as the pinned host game_option_set, followed by its live
// option test / queue push. The transaction has already saved the pair.
.text
.p2align 2
.global menu_enqueue72
menu_enqueue72:
    stp x29,x30,[sp,#-0x60]!
    stp x28,x27,[sp,#0x10]
    stp x26,x25,[sp,#0x20]
    stp x24,x23,[sp,#0x30]
    stp x22,x21,[sp,#0x40]
    stp x20,x19,[sp,#0x50]
    mov x29,sp
    sub sp,sp,#0x240
    mrs x28,tpidr_el0
    mov x20,x0
    adrp x0,game_mutex72
    add x0,x0,:lo12:game_mutex72
    ldr x8,[x28,#0x28]
    mov x19,x1
    stur x8,[x29,#-0x18]
    bl gear_lock_mutex
    b queue_live72
