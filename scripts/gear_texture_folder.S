// AI水印：AI_GEN_WATERMARK::GNL#GPT6#cdo_mkt#20261203#WRITE#让 v36 的材质页显示文件夹按钮
// Installed over the v36 texture note callback. x1 is its vector<Row>&.
// action() receives two libc++ short strings and a std::function<void()>.
// The new callable's relocated
// vtable is assembled in the spare end of the existing Japanese runtime state.
sub sp, sp, #0xb0
stp x29, x30, [sp, #0x70]
stp x24, x23, [sp, #0x80]
stp x22, x21, [sp, #0x90]
stp x20, x19, [sp, #0xa0]
add x29, sp, #0x70
mrs x24, tpidr_el0
ldr x8, [x24, #0x28]
stur x8, [x29, #-8]
mov x19, x1

adrp x9, #$vtable_page
add x9, x9, #$vtable_offset
adrp x8, #$state_page
add x8, x8, #$state_offset
ldp x10, x11, [x9]
stp x10, x11, [x8]
adr x10, clone_new
adr x11, clone_into
stp x10, x11, [x8, #0x10]
ldp x10, x11, [x9, #0x20]
stp x10, x11, [x8, #0x20]
adr x10, open_folder
ldr x11, [x9, #0x38]
stp x10, x11, [x8, #0x30]
ldr x10, [x9, #0x40]
str x10, [x8, #0x40]

adr x9, row_id
ldp x10, x11, [x9]
stp x10, x11, [sp]
str xzr, [sp, #0x10]
adr x9, row_title
ldp x10, x11, [x9]
stp x10, x11, [sp, #0x18]
ldr x10, [x9, #0x10]
str x10, [sp, #0x28]

add x20, sp, #0x30
str x8, [sp, #0x30]
str x20, [sp, #0x50]
mov x0, x19
mov x1, sp
add x2, sp, #0x18
mov x3, x20
mov w4, #1
mov x5, xzr
bl #$action
ldr x0, [sp, #0x50]
cbz x0, finished
cmp x0, x20
mov w8, #4
mov w9, #5
csel w8, w8, w9, eq
ldr x9, [x0]
ldr x8, [x9, x8, lsl #3]
blr x8
finished:
ldr x8, [x24, #0x28]
ldur x9, [x29, #-8]
cmp x8, x9
b.ne stack_failure
ldp x20, x19, [sp, #0xa0]
ldp x22, x21, [sp, #0x90]
ldp x24, x23, [sp, #0x80]
ldp x29, x30, [sp, #0x70]
add sp, sp, #0xb0
ret
stack_failure:
b #$stack_failure
clone_new:
stp x29, x30, [sp, #-0x10]!
mov x29, sp
mov w0, #0x10
bl #$allocate
adrp x8, #$state_page
add x8, x8, #$state_offset
str x8, [x0]
ldp x29, x30, [sp], #0x10
ret
clone_into:
adrp x8, #$state_page
add x8, x8, #$state_offset
str x8, [x1]
ret
open_folder:
adr x0, java_method
b #$activity
.align 3
row_id:
.byte 30
.ascii "textures.folder"
.align 3
row_title:
.byte 30
.byte 0xe8,0x87,0xaa,0xe5,0xae,0x9a,0xe4,0xb9,0x89,0xe6,0x9d,0x90,0xe8,0xb4,0xa8
.byte 0,0,0,0,0,0,0,0
java_method:
.ascii "showTextureFolder"
.byte 0
