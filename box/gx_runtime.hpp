#pragma once
#include <algorithm>
#include <span>
#include <sys/mman.h>
namespace gx {
struct Release { std::span<const u32> sites; const char *plugin,*result; };
#include "gx_table.hpp"
using Step=u32(*)(RCtx*);
using Map=u32(*)(void*,u32,u32,unsigned char,unsigned char,uint64_t);
using Guard=int(*)(u32,u32);
constexpr u32 base=0x07000000,entry=base+0x100,area=0x40000;
static std::vector<unsigned char> plugin;
static const Release *release;
static std::atomic<int> status; // -1 refused, 1 pending, 2 initialized, 3 in game
static std::atomic<u32> collision;
static void log(const std::string& msg){__android_log_write(ANDROID_LOG_INFO,"GearGX",msg.c_str());}
static std::string sha(const unsigned char* p,size_t n){
    return gearstore::hex(::mh4n::cfg::Sha256(p,n));
}
static Guard refused(const std::string& msg){
    log("refused "+msg);status=-1;return nullptr;
}
static int guard(u32 addr,u32 size){
    if (!size) {
        if(status.load(std::memory_order_relaxed)==2) {
            status=3;log(fmt::format("guest callback PC={:08X}",addr));
        }
        return 0;
    }
    const auto list=release->sites;
    const auto it=std::lower_bound(list.begin(),list.end(),addr&~3u);
    const uint64_t end=uint64_t(addr)+size;
    if((it!=list.end()&&*it<end)||(addr<base+area&&end>base)) {
        u32 first=0;
        if(collision.compare_exchange_strong(first,addr))log(fmt::format("blocked conflicting cheat {:08X} size={}",addr,size));
        return 1;
    }
    return 0;
}
struct Stage {
    // Sparse guest address space. Only allowlisted words and the plugin pages
    // are populated. Never execute guest bytes on the host.
    unsigned char *data=static_cast<unsigned char*>(mmap(nullptr,base+area,PROT_READ|PROT_WRITE,
                                                          MAP_PRIVATE|MAP_ANONYMOUS,-1,0));
    ~Stage(){if(data!=MAP_FAILED)munmap(data,base+area);}
};
static Guard begin(RCtx* ctx,Step step,Map map) {
    if(!release||status!=1)return nullptr;
    if(!ctx||!ctx->mem||!ctx->user||!step||!map||!legacy::state)return refused("ABI");
    // Pinned 1.0.2.5: GuestThread::host_, CodeHost::memory_, GuestMemory::base_.
    void* host=*static_cast<void**>(ctx->user);
    void* memory=host?*static_cast<void**>(host):nullptr;
    if(!memory||*static_cast<unsigned char**>(memory)!=ctx->mem)return refused("guest memory");
    const auto sites=release->sites;
    auto *s=legacy::state;
    Stage stage;
    if(stage.data==MAP_FAILED)return refused("scratch");
    for(u32 a:sites) {
        const u32 bit=(a>>2)-s->first_word;
        if(bit<s->word_count && (s->bitmap[bit>>5]&(1u<<(bit&31))))return refused(fmt::format("code {:08X}",a));
        std::memcpy(stage.data+a,ctx->mem+a,4);
    }
    std::memcpy(stage.data+entry,plugin.data()+512,plugin.size()-512);
    RCtx c{};
    c.mem=stage.data;c.r[13]=base+area-16;c.r[14]=0xfffffff0;c.r[15]=entry;
    u32 steps=0,flush=0;
    for(;c.r[15]!=0xfffffff0;++steps){
        const u32 p=c.r[15];
        if(steps>50000||p<entry||p>=entry+plugin.size()-512||p%4)return refused("init flow");
        const u32 op=rd32(&c,p);
        if((p==entry+24&&op==0xef000092)||(p==entry+28&&op==0xef000094)){
            ++flush;c.r[15]+=4;continue;
        }
        if((op&0x0f000000)==0x0f000000||(step(&c)&1))return refused("init instruction");
    }
    if(c.r[0]!=1||flush!=2)return refused(fmt::format("game version steps={} r0={} svc={}",steps,c.r[0],flush));
    std::vector<u32> words;
    for(u32 a:sites)words.push_back(rd32(&c,a));
    if(sha(reinterpret_cast<const unsigned char*>(words.data()),words.size()*4)!=release->result)
        return refused("init digest");
    if(map(memory,base,area,7,4,~uint64_t(0)))return refused("guest address in use");
    std::memcpy(ctx->mem+base,stage.data+base,area);
    u32 count=0;
    for(size_t i=0;i<sites.size();++i) {
        const u32 a=sites[i],w=a>>2,bit=w-s->first_word;
        if(rd32(ctx,a)==words[i])continue;
        wr32(ctx,a,words[i]);
        if(bit>=s->word_count)continue;
        __atomic_fetch_or(&s->bitmap[bit>>5],1u<<(bit&31),__ATOMIC_RELAXED);
        s->dirty_first=std::min(w,s->dirty_first);s->dirty_last=std::max(w,s->dirty_last);
        ++count;
    }
    __atomic_store_n(&s->epoch,s->epoch+1u?:1u,__ATOMIC_RELEASE);
    status=2;
    log(fmt::format("init OK {} steps={} words={} text={} crc=ABC3B6DB",release==&r0?"1.0":"1.23.58",steps,sites.size(),count));
    return guard;
}
}
extern "C" JNIEXPORT gx::Guard gear_gx_filter(){
    return gx::status.load()==1?gx::guard:nullptr;
}
extern "C" JNIEXPORT gx::Guard gear_gx_begin(RCtx* ctx,gx::Step step,gx::Map map){
    return gx::begin(ctx,step,map);
}
extern "C" JNIEXPORT jboolean JNICALL Java_com_mh4u_port_GearGX_arm(JNIEnv* e,jclass,jbyteArray data,jint id){
    using namespace gx;
    if(id<0||id>1||status||!data)return false;
    auto n=e->GetArrayLength(data);
    if(n<=512||n>area-256)return false;
    plugin.resize(n);
    e->GetByteArrayRegion(data,0,n,reinterpret_cast<jbyte*>(plugin.data()));
    auto& r=id?r1:r0;
    if(e->ExceptionCheck()||sha(plugin.data(),plugin.size())!=r.plugin)return false;
    // GearGX.prepare verifies each corresponding core_common.arc digest
    // and rejects conflicting replacements before arming these two packs.
    looks::useOverlayFont.store(id==0||id==1,std::memory_order_relaxed);
    release=&r;status=1;return true;
}
extern "C" JNIEXPORT jint JNICALL Java_com_mh4u_port_GearGX_status(JNIEnv*,jclass){
    if(gx::status.load()>=2)if(auto addr=gx::collision.load())return addr;
    return gx::status.load();
}
