/* AI水印：AI_GEN_WATERMARK::GNL#GPT6#cdo_mkt#20261204#WRITE#接通游戏库和运行时解释执行 */
#include "recomp.h"
#define MH4G_DYNAMIC_LIBRARY
#include "mh4g_dynamic.h"

/* Keep the native ABI and the normal callbacks identical for other hosts. */
#define rc_code_init mh4g_base_code_init
#include "rc_dll.c"
#undef rc_code_init

const Mh4gPatchState *mh4g_patch_state;
static Mh4gPatchBridge bridge;

RC_EXPORT int rc_code_init(const RHost *callbacks, RCodeInfo *info) {
    if (!mh4g_base_code_init(callbacks, info)) return 0;
    bridge = 0;
    mh4g_patch_state = 0;
    if (callbacks->slow_read &&
        (void (*)(void))callbacks->slow_read == (void (*)(void))callbacks->slow_write) {
        bridge = (Mh4gPatchBridge)callbacks->slow_read;
        mh4g_patch_state = (const Mh4gPatchState *)bridge(0, 0, MH4G_PATCH_MAGIC, 0);
    }
    return 1;
}

_Bool mh4g_patch_overlaps(u32 start, u32 end) {
    const Mh4gPatchState *s = mh4g_patch_state;
    u32 first = start >> MH4G_PATCH_WORD_SHIFT;
    u32 last = (end - 1) >> MH4G_PATCH_WORD_SHIFT;
    if (first < s->dirty_first) first = s->dirty_first;
    if (last > s->dirty_last) last = s->dirty_last;
    if (first > last) return 0;
    first -= s->first_word;
    last -= s->first_word;
    while (first <= last) {
        const u32 low = first & 31;
        const u32 high = (first >> 5) == (last >> 5) ? (last & 31) : 31;
        const u32 mask = (~0u << low) & (~0u >> (31 - high));
        if (s->bitmap[first >> 5] & mask) return 1;
        first = (first | 31u) + 1;
    }
    return 0;
}

void mh4g_interpret_patch(RCtx *ctx, u32 target) {
    bridge(ctx, target, MH4G_PATCH_MAGIC, 0);
}
