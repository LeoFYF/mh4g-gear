#include "box.hpp"
#include <jni.h>
#include <android/log.h>
#include <atomic>
#include <mutex>
#include <utility>
#define FMT_HEADER_ONLY
#include <fmt/format.h>
using u32=uint32_t;
struct RCtx {
    u32 r[16]; unsigned char state[184]; unsigned char* mem;
    void *pages,*user; u32 expect_next;
};
static_assert(offsetof(RCtx,mem)==0xf8 && sizeof(RCtx)==280);
using RFunc=void(*)(RCtx*);
namespace mh4g { constexpr u32 LOBBY=0xebc240, VT_CLBMAIN=0xe4aff0; }
constexpr u32 ITEM_BOX_OWNER=0xfb02a8;
static bool HeapPointer(u32 p){return !(p&3)&&p>=0x08000000&&p<0x10000000;}
template<class T> T readAt(RCtx* c,u32 a){T t;memcpy(&t,c->mem+a,sizeof t);return t;}
static auto rd8=readAt<uint8_t>;
static auto rd16=readAt<uint16_t>;
static auto rd32=readAt<u32>;
static auto ReadF32=readAt<float>;
static void wr16(RCtx*c,u32 a,uint16_t n){memcpy(c->mem+a,&n,2);}
static void wr32(RCtx*c,u32 a,u32 n){memcpy(c->mem+a,&n,4);}
static void WriteF32(RCtx*c,u32 a,float n){memcpy(c->mem+a,&n,4);}
struct GameState{enum {PLACE_TOWN=1}; int place;bool front_end;};
static GameState gameState(RCtx*c){
    const auto areas=rd32(c,0x01037c18),ctl=rd32(c,0x00f976b8);
    const auto count=HeapPointer(areas)?rd32(c,areas+0x3818):0;
    const auto area=count&&count<=8?rd32(c,areas+0x3820+(count-1)*4):0;
    const auto scene=HeapPointer(area)?rd32(c,area):0;
    return {scene==0xe4bc1c||(!scene&&HeapPointer(ctl)&&rd8(c,ctl+0x2b)==2),scene==0xe4c1d0||scene==0xe44808||scene==0xe4bbe4};
}
static std::atomic<bool> ready;
static void logBox(const std::string& msg){__android_log_write(ANDROID_LOG_INFO,"GearBox",msg.c_str());}
namespace wardrobe{
static std::mutex lock;
static Frame view;
static Request pending;
static bool busy;
void publish(const Frame&);
Request take(){std::lock_guard guard(lock);return std::exchange(pending,Request{});}
}
#include "wardrobe.inc"
#include "native.inc"
namespace wardrobe{
static Looks worn;
void publish(const Frame&f){
    std::lock_guard guard(lock);
    view=f;worn=looks::s.live;busy=looks::s.awaiting||looks::s.blocked;
    if(!view.visible||view.generation!=pending.generation) pending={};
}
}
#include <dlfcn.h>
#include <dirent.h>
#include <sys/socket.h>
#include <cerrno>
// The pinned Android host predates the room accessor. Both ENet client and
// server hold a UDP socket while active. Inspect only our own descriptor types.
// Unknown state or another network datagram user keeps the standard town box.
static bool noRoomTransport(){
    DIR* dir=opendir("/proc/self/fd");
    if(!dir)return false;
    bool ok=true;
    for(;;){
        errno=0;
        dirent* e=readdir(dir);
        if(!e){ok=errno==0;break;}
        if(e->d_name[0]=='.')continue;
        int fd=atoi(e->d_name),type=0;
        socklen_t len=sizeof(type);
        if(getsockopt(fd,SOL_SOCKET,SO_TYPE,&type,&len)){
            if(errno==ENOTSOCK||errno==EBADF)continue;
            ok=false;break;
        }
        if(type!=SOCK_DGRAM)continue;
        sockaddr_storage addr{};
        len=sizeof(addr);
        if(getsockname(fd,reinterpret_cast<sockaddr*>(&addr),&len)||addr.ss_family!=AF_UNIX){
            ok=false;break;
        }
    }
    closedir(dir);
    return ok;
}
static bool roomIdle(){
    static auto idle=[](){
        auto h=dlopen("libmain.so",RTLD_NOW|RTLD_NOLOAD);
        return h?reinterpret_cast<bool(*)()>(dlsym(h,"gear_box_room_idle")):nullptr;
    }();
    return idle?idle():noRoomTransport();
}
static void dispatchBox(int i,RCtx* ctx,RFunc orig){
    if(!ready.load(std::memory_order_acquire)){orig(ctx);return;}
    using namespace looks;
    if(i==14){
        const u32 l=rd32(ctx,mh4g::LOBBY);
        if(ctx->r[14]==0x002c3b20&&ctx->r[1]==1&&ctx->r[0]==l&&valid(l)&&rd32(ctx,l)==mh4g::VT_CLBMAIN){
            const auto st=gameState(ctx);
            const u32 a=rd32(ctx,l+0x7c);
            if(st.place==GameState::PLACE_TOWN&&!st.front_end&&valid(a)&&
               owner(ctx,l,a,rd32(ctx,a+0xe30),rd32(ctx,ITEM_BOX_OWNER))&&roomIdle()){
                ctx->r[1]=0;
                trace(enabled?"town native home on":"town native home off");
            }
        }
        return orig(ctx);
    }
    if(!enabled){
        const u32 obj=ctx->r[0];
        orig(ctx);
        if(i==6&&valid(obj)&&(rd32(ctx,obj+0x44)&0x400)){
            if(rd32(ctx,obj)==0xDF5F0CED)boxBits|=1;
            if(rd32(ctx,obj)==0x566EBCDB)boxBits|=2;
        }
        if(i==5){
            u32 l=rd32(ctx,mh4g::LOBBY),m=l+0xe8b8;
            screen=(boxBits&3)==3&&valid(l)&&rd32(ctx,l)==mh4g::VT_CLBMAIN&&rd8(ctx,m)==1&&
                rd8(ctx,m+9)==0&&rd8(ctx,m+10)==7&&rd32(ctx,m+16)==rd32(ctx,l+0x7c)?21:0;
            boxBits=0;
        }
        return;
    }
    switch(i){
        case 8:return commitSet(ctx,orig);
        case 9:return initList(ctx,orig);
        case 10:return slotName(ctx,orig);
        case 11:return canSelect(ctx,orig);
        case 13:return questPiece(ctx,orig);
        case 12:return listTick(ctx,orig);
        case 7:return icon(ctx,orig);case 0:return modelHook(ctx,orig);
        case 1:return pathHook(ctx,orig);
        case 2:return draw(ctx,orig);
        case 3:return pad(ctx,orig);
        case 4:return step(ctx,orig);
        case 5:{
            static bool first=true;
            if(first){first=false;trace("wardrobe active");}
            orig(ctx);
            static thread_local int last=0;
            if(boxBits!=last&&(boxBits&3))trace(fmt::format("layout {}",boxBits));
            last=boxBits;
            frame(ctx);observe(ctx);boxBits=0;
            return;
        }
        case 6:{
            u32 object=ctx->r[0],drawArg=ctx->r[1];
            orig(ctx);
            auto constants=rd32(ctx,drawArg+0x83c);
            if(!constants||!object)return;
            if(purpose){
                u32 id=rd32(ctx,object),bottom=(rd32(ctx,drawArg+0x1bc)>>1)&31;
                if((bottom&&id==0xa45bbb3f)||(!bottom&&purpose==2&&!eligible(selected(ctx))&&
                   (id==0x683cbe5d||id==0xc6efb651||id==0xc78bc13f||id==0x3759bfcb)))
                    WriteF32(ctx,constants+4,ReadF32(ctx,constants+4)+2000.f);
            }
            if(grid&&!(rd32(ctx,drawArg+0x1bc)&62)){
                const u32 p=rd32(ctx,object+4);
                if(!(p&3)&&((p>=0x100000&&p<0x11ffff8)||valid(p)||
                   (p>=0x14000000&&p<0x1bfffff8)||(p>=0x30000000&&p<0x37fffff8))){
                    const auto name=ctx->mem+p;
                    if(!memcmp(name,"ui034_",6)||!memcmp(name,"ui041_",6))
                        WriteF32(ctx,constants+4,ReadF32(ctx,constants+4)+2000.f);
                }
            }
            offset(ctx,object,constants);
            if(!duplicate&&(rd32(ctx,object+0x44)&0x400)){
                switch(rd32(ctx,object)){
                    case 0xE1ED6C41:boxBits|=128;break;
                    case 0x1D91C604:boxBits|=64;break;
                    case 0xDF5F0CED:boxBits|=1;break;
                    case 0x566EBCDB:boxBits|=2;break;
                    case 0xE4B8CF44:boxBits|=4;break;
                    case 0xEC443375:boxBits|=8;break;
                    case 0xAD1A72F6:boxBits|=16;break;
                    case 0xA015873B:case 0xD712B7AD:boxBits|=32;break;
                }
            }
            return;
        }
        default:orig(ctx);
    }
}
extern "C" JNIEXPORT unsigned long long gear_box_marks(){
    return wardrobe::marks.load(std::memory_order_relaxed);
}
// Match the PC fitting room camera only for the top-screen perspective projection.
static void fitProjection(RCtx*c,u32 matrix,u32 camera){
    if(!gear_box_marks()||matrix<0x100000||matrix>0x3fffffc0||ReadF32(c,matrix+60)!=0.f)return;
    const u32 scene=rd32(c,0x1037c1c);
    if(scene&&!HeapPointer(scene))return;
    if(scene)for(int i=0;i<8;i++){
        const u32 vp=scene+0x18+0x1a8*i;
        if(rd32(c,vp+4)==camera&&rd8(c,vp+0x16)==1)return;
    }
    WriteF32(c,matrix,ReadF32(c,matrix)*.55f);
    WriteF32(c,matrix+20,ReadF32(c,matrix+20)*.55f);
    WriteF32(c,matrix+32,ReadF32(c,matrix+32)-.48f*ReadF32(c,matrix+44));
    WriteF32(c,matrix+36,ReadF32(c,matrix+36)+.16f*ReadF32(c,matrix+44));
}
#include "legacy.hpp"
#include "gx_runtime.hpp"
#define JNI(name) extern "C" JNIEXPORT
JNI(init) jboolean JNICALL Java_com_mh4u_port_BoxUi_init(JNIEnv*e,jclass,jstring dir,jboolean active ){
    if(ready)return true;
    auto p=e->GetStringUTFChars(dir,nullptr);if(!p)return false;
    wardrobe::homePath=p;e->ReleaseStringUTFChars(dir,p);

    if(!active){
        looks::enabled=false;ready.store(true,std::memory_order_release);
        logBox("transmog off");return true;
    }
    if(!looks::loadIndex()){
        looks::enabled=false;ready.store(true,std::memory_order_release);
        logBox("Local index unavailable; keeping normal equipment changes");return false;
    }
    looks::enabled=true;ready.store(true,std::memory_order_release);
    logBox("local index verified");return true;
}
JNI(state) jint JNICALL Java_com_mh4u_port_BoxUi_state(JNIEnv*,jclass){return looks::screen;}
JNI(send) void JNICALL Java_com_mh4u_port_BoxUi_send(JNIEnv*,jclass,jint id,jint action){
    if(id==looks::screen&&id>0) looks::touch=id*10+action;
}
