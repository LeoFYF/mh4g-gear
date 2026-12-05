/* AI水印：AI_GEN_WATERMARK::GNL#GPT6#cdo_mkt#20261204#WRITE#共享指令写入状态和解释执行接口 */
#ifndef MH4G_DYNAMIC_H
#define MH4G_DYNAMIC_H

/* ABI shared by the hosts (Android's Gear patch, the native runtime's code_library.cpp for PC) and the optional
 * instrumented game library. */
#define MH4G_PATCH_WORD_SHIFT 2
#define MH4G_PATCH_MAGIC 0x4d484447u

typedef struct {
    unsigned int epoch;
    unsigned int first_word;
    unsigned int word_count;
    unsigned int dirty_first;
    unsigned int dirty_last;
    unsigned int accepted;
    unsigned int *bitmap;
} Mh4gPatchState;

/* unsigned long long, not unsigned long: the state's address comes back through it, and Windows x64 (--pc) has a
 * 32-bit long. The same 64-bit register as before on Android's AArch64. */
typedef unsigned long long (*Mh4gPatchBridge)(void *ctx, unsigned int target, unsigned int tag, unsigned int unused);

#ifdef MH4G_DYNAMIC_LIBRARY
extern const Mh4gPatchState *mh4g_patch_state;
void mh4g_interpret_patch(RCtx *ctx, u32 target);
_Bool mh4g_patch_overlaps(u32 start, u32 end);

RC_INLINE u32 mh4g_patch_epoch(void) {
    return mh4g_patch_state ? __atomic_load_n(&mh4g_patch_state->epoch, __ATOMIC_ACQUIRE) : 0;
}

RC_INLINE _Bool mh4g_patch_in(u32 start, u32 end) {
    return mh4g_patch_state && mh4g_patch_state->epoch
        && start >> MH4G_PATCH_WORD_SHIFT <= mh4g_patch_state->dirty_last
        && (end - 1) >> MH4G_PATCH_WORD_SHIFT >= mh4g_patch_state->dirty_first
        && mh4g_patch_overlaps(start, end);
}
#endif

#endif
