// Host-side adapter for the existing dynamic-code ABI. Never modify the code library.
#include "../mh4n/tools/recomp/runtime/mh4g_dynamic.h"
namespace legacy {
using Hook=void(*)(RCtx*,RFunc);
using Setter=int(*)(u32,Hook);
struct Entry {u32 addr,mode;RFunc fn;};
struct Info {
    const Entry *table;
    u32 count,base,size,crc;
    uint64_t title;
    const u32 *points;
    const char *const *names;
    u32 n;
    Setter set;
};
static_assert(offsetof(Info,set)==56);
using Interpreter=void(*)(RCtx*,u32);
static Interpreter interpret;
static Setter stockSet;
static Mh4gPatchState *state;
static Hook stock[2];
static thread_local RFunc body[2];
static std::atomic<bool> integrated{false};
static bool armed;
static constexpr u32 pc[]={0x2ec1d4,0xb5bbb4,0xacfb84,0x99ce78,0x5d0178,0xade220,0xacf458,
                           0x2ec48c,0xa75720,0x57a870,0x588e74,0xa8c478,0xa66354,0x2ef458,0x9d5c60};
static void arm(){
    if(armed||!ready.load(std::memory_order_acquire))return;
    armed=true;
    for(unsigned i=0;i<15;++i){
        if(i==5||i==6||(!looks::enabled&&i!=14))continue;
        u32 w=pc[i]>>2, bit=w-state->first_word;
        __atomic_fetch_or(&state->bitmap[bit>>5],1u<<(bit&31),__ATOMIC_RELAXED);
        if(w<state->dirty_first)state->dirty_first=w;
        if(w>state->dirty_last)state->dirty_last=w;
    }
    __atomic_store_n(&state->epoch,state->epoch+1u?:1u,__ATOMIC_RELEASE);
}
template<int N> static void chain(RCtx*c){
    auto h=stock[N];
    if(h)h(c,body[N]);else body[N](c);
}
template<int N> static void hook(RCtx*c,RFunc fn){
    auto prev=body[N];body[N]=fn;
    if(integrated.load(std::memory_order_acquire))chain<N>(c);
    else {
        if(N==0)arm();
        dispatchBox(5+N,c,chain<N>);
    }
    body[N]=prev;
}
static Hook stockProjection;
static constexpr u32 projectionPC=0xc2b2d0;
static void projection(RCtx*c,RFunc original){
    const u32 matrix=c->r[0],camera=c->r[1];
    if(stockProjection)stockProjection(c,original);else original(c);
    fitProjection(c,matrix,camera);
}
static int install(u32 address,Hook h){
    if(address==projectionPC){
        stockProjection=h;
        return stockSet(address,projection);
    }
    for(int n=0;n<2;n++)if(address==pc[5+n]){
        stock[n]=h;
        return stockSet(address,n?hook<1>:hook<0>);
    }
    return stockSet(address,h);
}
template<int I> static void original(RCtx*c){interpret(c,pc[I]);}
static int event(RCtx*c,u32 target){
    if(!armed||integrated.load(std::memory_order_acquire))return 0;
    // Interpret nested ARM BLs once. Thumb and sequential instructions stay native.
    if(target&0x80000000u){
        target&=0x7fffffffu;
        auto lr=c->r[14];
        if(lr<0x100004||lr>0x1100000||(lr&3)||!c->mem||
           (c->mem[lr-1]&15)!=11)return 0;
        if(target==pc[6]){hook<1>(c,original<6>);return 1;}
    }
    static constexpr RFunc originals[]={original<0>,original<1>,original<2>,original<3>,original<4>,
        nullptr,nullptr,original<7>,original<8>,original<9>,original<10>,original<11>,original<12>,original<13>,original<14>};
    for(int i=0;i<15;++i)if(target==pc[i]&&originals[i]&&(i==14||looks::enabled)){
        dispatchBox(i,c,originals[i]);return 1;
    }
    return 0;
}
extern "C" JNIEXPORT auto gear_bind_box(Info*info,Mh4gPatchState*s,Interpreter run)->decltype(&event){
    if(!info||info->title!=0x000400000011d700ULL||info->crc!=0xabc3b6db||!info->set||!s||!s->bitmap||!run)return nullptr;
    for(auto a:pc){
        if((a>>2)-s->first_word>=s->word_count)return nullptr;
        bool found=false;
        for(u32 k=0;k<info->count;k++)if(info->table[k].addr==a&&!info->table[k].mode){found=true;break;}
        if(!found)return nullptr;
    }
    for(int i=5;i<=6;i++){
        bool found=false;
        for(u32 k=0;k<info->n;k++)if(info->points[k]==pc[i])found=true;
        if(!found)return nullptr;
    }
    state=s;interpret=run;stockSet=info->set;armed=false;integrated=false;
    install(projectionPC,nullptr);
    install(pc[5],nullptr);install(pc[6],nullptr);info->set=install;
    return event;
}
}
extern "C" JNIEXPORT void wardrobe_v4(int i,RCtx*c,RFunc fn){
    if(i==5)legacy::integrated.store(true,std::memory_order_release);
    dispatchBox(i,c,fn);
}
