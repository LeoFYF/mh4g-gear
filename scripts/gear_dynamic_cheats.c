/* AI水印：AI_GEN_WATERMARK::GNL#GPT6#cdo_mkt#20261204#WRITE#跟踪金手指实际写入的游戏指令 */
#include "../mh4n/tools/recomp/runtime/mh4g_dynamic.h"

typedef unsigned int u32;
typedef unsigned char u8;
typedef struct {
    const void *table;
    u32 count, text_base, text_size, text_crc32;
} CodeInfo;
typedef struct {
    u32 version, ctx_size;
    void *call, *svc, *trap, *bad_return, *budget, *slow_read, *slow_write, *preempt_flag;
} Host;
typedef int (*CodeInit)(const Host *, CodeInfo *);
extern _Bool stock_cheat_read(void *, void *, u32, u32);
extern _Bool stock_cheat_write(void *, u32, const void *, u32);
extern void *stock_calloc(unsigned long, unsigned long);
extern void *stock_memcpy(void *, const void *, unsigned long);
extern void stock_free(void *);
extern unsigned long mh4g_dynamic_bridge(void *, u32, u32, u32);
extern Mh4gPatchState *mh4g_dynamic_state_addr(void);

int mh4g_dynamic_init(const Host *original, CodeInfo *info, CodeInit init) {
    Mh4gPatchState *s = mh4g_dynamic_state_addr();
    if (s->bitmap) stock_free(s->bitmap);
    *s = (Mh4gPatchState){0};
    Host host;
    stock_memcpy(&host, original, sizeof(host));
    host.slow_read = (void *)mh4g_dynamic_bridge;
    host.slow_write = (void *)mh4g_dynamic_bridge;
    int result = init(&host, info);
    if (result && s->accepted && info->text_size &&
        (unsigned long)info->text_base + info->text_size <= 0x40000000ul) {
        s->first_word = info->text_base >> MH4G_PATCH_WORD_SHIFT;
        s->word_count = ((info->text_base + info->text_size - 1) >> MH4G_PATCH_WORD_SHIFT) - s->first_word + 1;
        s->bitmap = stock_calloc((s->word_count + 31) / 32, sizeof(u32));
        s->dirty_first = ~0u;
    }
    return result;
}

unsigned long mh4g_get_patch_state(void) {
    Mh4gPatchState *s = mh4g_dynamic_state_addr();
    s->accepted = 1;
    return (unsigned long)s;
}

_Bool mh4g_dynamic_store(void *memory, u32 address, const void *value, u32 size) {
    Mh4gPatchState *s = mh4g_dynamic_state_addr();
    if (!s->bitmap || !size || size > 4 || address >= 0x40000000u)
        return stock_cheat_write(memory, address, value, size);
    u32 start = address >> MH4G_PATCH_WORD_SHIFT, end = (address + size - 1) >> MH4G_PATCH_WORD_SHIFT;
    const u32 last = s->first_word + s->word_count - 1;
    if (end < s->first_word || start > last)
        return stock_cheat_write(memory, address, value, size);

    u8 previous[4];
    const _Bool read = stock_cheat_read(memory, previous, address, size);
    if (!stock_cheat_write(memory, address, value, size)) return 0;
    if (read) {
        _Bool changed = 0;
        for (u32 i = 0; i < size; ++i) changed |= previous[i] != ((const u8 *)value)[i];
        if (!changed) return 1;
    }
    if (start < s->first_word) start = s->first_word;
    if (end > last) end = last;
    for (u32 i = start; i <= end; ++i) {
        const u32 offset = i - s->first_word;
        s->bitmap[offset >> 5] |= 1u << (offset & 31);
    }
    if (start < s->dirty_first) s->dirty_first = start;
    if (end > s->dirty_last) s->dirty_last = end;
    u32 epoch = s->epoch + 1;
    __atomic_store_n(&s->epoch, epoch ? epoch : 1, __ATOMIC_RELEASE);
    return 1;
}
