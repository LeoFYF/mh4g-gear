.text
.p2align 2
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
