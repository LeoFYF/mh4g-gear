// AI水印：AI_GEN_WATERMARK::GNL#GPT6#cdo_mkt#20261204#WRITE#复用原生缺失函数解释路径
.text
.p2align 2

.global mh4g_dynamic_init_hook
mh4g_dynamic_init_hook:
    mov x2, x24
    b mh4g_dynamic_init

.global mh4g_dynamic_state_addr
mh4g_dynamic_state_addr:
    adrp x0, mh4g_dynamic_state
    add x0, x0, :lo12:mh4g_dynamic_state
    ret

.global mh4g_dynamic_bridge
mh4g_dynamic_bridge:
    mov w8, #0x4447
    movk w8, #0x4d48, lsl #16
    cmp w2, w8
    b.ne .Lunsupported
    cbz x0, mh4g_get_patch_state

    stp x29,x30,[sp,#-32]!
    stp x0,x1,[sp,#16]
    bl box_event
    mov w8,w0
    ldp x0,x1,[sp,#16]
    ldp x29,x30,[sp],#32
    cbz w8,box_interpret
    ret
.global box_interpret
box_interpret:
    // HostCall's context to thread conversion, then CodeHost::Call's frame.
    // Skip only its precompiled function lookup, preserving the stock interpreter and unwind frame.
    ldr x8, [x0, #0x108]
    mov w2, w1
    ldr x0, [x8]
    mov x1, x8
    sub sp, sp, #0x80
    stp x29, x30, [sp, #0x50]
    stp x22, x21, [sp, #0x60]
    stp x20, x19, [sp, #0x70]
    add x29, sp, #0x50
    mrs x22, TPIDR_EL0
    mov x21, x0
    mov w20, w2
    ldr x8, [x22, #0x28]
    mov x19, x1
    stur x8, [x29, #-8]
    b stock_interpret_missing
.Lunsupported:
    mov x0, xzr
    ret

// CodeHost::Call keeps GuestThread& in x19 at the verified Find site.
.global gear_gx_find
gear_gx_find:
    mov x2,x19
    b gear_gx_find_impl
