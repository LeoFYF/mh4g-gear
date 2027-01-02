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

#ifdef GEAR_LOAD74
#include "radial92.h"
#endif
extern void *box_open(const char*,int);
extern void *box_sym(void*,const char*);
extern void box_interpret(void*,u32);
typedef int (*Event)(void*,u32);
typedef Event (*Bind)(CodeInfo*,Mh4gPatchState*,void(*)(void*,u32));
// The pinned host reserves 64 bytes between dynamic_state and screen_state.
static Event *box_slot(void) {return (Event*)(mh4g_dynamic_state_addr()+1);}
typedef unsigned long long (*Marks)(void);
static Marks *mark_slot(void){return (Marks*)(box_slot()+1);}
// Remaining 16 bytes of the pinned host state. No private state in the game library.
typedef int (*Guard)(u32,u32);
typedef Guard (*Start)(void*,u32(*)(u32*),u32(*)(void*,u32,u32,u8,u8,unsigned long));
static Start *start_slot(void){return (Start*)(mark_slot()+1);}
static Guard *guard_slot(void){return (Guard*)(start_slot()+1);}
extern u32 stock_ih_step(u32*);
extern u32 stock_map(void*,u32,u32,u8,u8,unsigned long);
extern void *stock_find(void*,u32);
void *gear_gx_find_impl(void *library,u32 target,void *thread) {
    Start start=*start_slot();
    if (start) {
        *start_slot()=0;
        *guard_slot()=start(*(void**)((u8*)thread+0x40),stock_ih_step,stock_map);
    }
    return stock_find(library,target);
}
unsigned long long gear_grid_marks(void){
    Marks read=__atomic_load_n(mark_slot(),__ATOMIC_ACQUIRE);
    return read?read():0;
}
int box_event(void *ctx,u32 target){
    Event e=*box_slot();
    return e && e(ctx,target);
}
extern u32 stock_ih_step(u32 *);
u32 gear_box_step(u32 *ctx) {
    u32 pc=ctx[15], flags=stock_ih_step(ctx);
    if (pc>=0x07000100u && pc<0x07040000u && *guard_slot()) (*guard_slot())(pc,0);
    if (!(flags&1) && !(pc&3) && ctx[14]==pc+4 && ctx[15]!=pc+4 &&
        pc>=0x100000 && pc<0x1100000 && ctx[15]>=0x200000 && ctx[15]<0xc30000) {
        Event e=*box_slot();
        if(!e)return flags;
        // Only translated wardrobe entry points and the existing native parts
        // callback can need a post-step event. Leave ordinary calls untouched.
        Mh4gPatchState *s=mh4g_dynamic_state_addr();
        u32 dest=ctx[15], bit=(dest>>MH4G_PATCH_WORD_SHIFT)-s->first_word;
        if(dest==0xacf458u || (s->bitmap && bit<s->word_count &&
           (__atomic_load_n(&s->bitmap[bit>>5],__ATOMIC_RELAXED)&(1u<<(bit&31))))) {
            // A consumed action has no callee. Keep any return PC selected by
            // the original interpreter instead of masking a non-local return.
            if(e(ctx,dest|0x80000000u) && ctx[15]==dest)ctx[15]=pc+4;
        }
    }
    return flags;
}
int mh4g_dynamic_init(const Host *original, CodeInfo *info, CodeInit init) {
    Mh4gPatchState *s = mh4g_dynamic_state_addr();
    *box_slot()=0; *start_slot()=0; *guard_slot()=0;
    __atomic_store_n(mark_slot(),(Marks)0,__ATOMIC_RELEASE);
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
        if(s->bitmap && info->text_crc32==0xabc3b6dbu){
            void *h=box_open("libwardrobe.so",6); // RTLD_NOW | RTLD_NOLOAD
#ifdef GEAR_LOAD74
            Dial92 *(*ref92)(void)=h?(Dial92 *(*)(void))box_sym(h,"gear_dial92_ref"):0;
            if(ref92) SET92(gear_dial92,ref92());
#endif
            Bind bind=h?(Bind)box_sym(h,"gear_bind_box"):0;
            if(bind)*box_slot()=bind(info,s,box_interpret);
            if(*box_slot()){
                Guard (*filter)(void)=(Guard(*)(void))box_sym(h,"gear_gx_filter");
                if(filter&&(*guard_slot()=filter()))*start_slot()=(Start)box_sym(h,"gear_gx_begin");
            }
            if(*box_slot())__atomic_store_n(mark_slot(),(Marks)box_sym(h,"gear_box_marks"),__ATOMIC_RELEASE);
        }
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
    if (*guard_slot() && size && (*guard_slot())(address,size))return 0;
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
