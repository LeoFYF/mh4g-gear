namespace looks {
using namespace wardrobe;
static bool enabled;
static gear4g::Index idx;
static u32 weaponModels[14][32]{}; // Valid models from the checked game index, by weapon type.
// Build the appearance lookup from this installation's own decompressed code.
// The native equipment grid supplies text. No names or model table are shipped.
static bool loadIndex(){
    std::ifstream f(homePath/"game"/"code.bin",std::ios::binary|std::ios::ate);
    if(!f||f.tellg()!=16134144)return false;
    std::vector<unsigned char> c(16134144);
    f.seekg(0);
    if(!f.read(reinterpret_cast<char*>(c.data()),c.size())||
       gearstore::hex(::mh4n::cfg::Sha256(c.data(),c.size()))!="eb2b6b9c4bc10d2c9ea5b00d05e87a6a5bbad4768298b17c6d24e8f50f6283d5")return false;
    // count and range of reserved non-equipment entries in each table
    struct Table {unsigned size,first=0,last=0;};
    constexpr Table tables[]={{0},{972},{956},{956},{964},{987},{0},{246,228,233},{247},
        {247,231,234},{216,200,203},{185,172,172},{157,142,144},{227,207,214},{198,182,185},
        {221,206,208},{206,190,193},{229,215,216},{185,170,172},{160,135,137},{125,101,102}};
    const char* slots[]={"","body","arm","wst","leg","helm","","two","one","ham","lan","lbg","hbg","swo","axe","gun","bow","sou","hue","rod","gaxe"};
    std::stringstream out;
    for(unsigned t=1;t<=20;t++){
        if(t==6)continue;
        const bool armor=t<6,gun=t==11||t==12||t==16;
        const unsigned p=armor?0xe39218+4*(t-1):(gun?0xe391dc:0xe391a4)+4*(t-7);
        const unsigned base=(unsigned(c[p])|(unsigned(c[p+1])<<8)|(unsigned(c[p+2])<<16)|(unsigned(c[p+3])<<24))-0x100000;
        const unsigned stride=armor||gun?40:24;
        if(base>c.size()-stride*tables[t].size)return false;
        for(unsigned i=1;i<tables[t].size;i++){
            if(i>=tables[t].first&&i<=tables[t].last)continue;
            unsigned o=base+stride*i,flags=c[o+(armor?4:gun?28:22)]&3;
            if(!flags)continue;
            for(unsigned j=0;j<(armor?2u:1u);j++){
                if(armor&&!(flags&(1u<<j)))continue;
                unsigned model=c[o+2*j]+256u*c[o+2*j+1];
                if(!model||model>999)continue;
                if(!armor)weaponModels[t-7][model/32]|=1u<<(model%32);
                char sex=armor?(j?'f':'m'):'*';
                out<<t<<'\t'<<i<<'\t'<<sex<<'\t';
                if(armor)out<<sex<<'_';
                out<<slots[t]<<'\t'<<model<<"\t-\n";
            }
        }
    }
    return idx.load(out);
}
struct State {
    u32 save=0,actor=0,obj=0,id=0;
    std::array<u32,5> name{};
    wardrobe::Frame ui{};
    Looks source{},base{},live{},next{},prior{};
    std::array<std::string,6> paths{};
    unsigned awaiting=0,seen=0,age=0;
    bool bound=false,rollback=false,blocked=false,sets=false;
    int prevSlot=-1,prevDialog=-1,chosen=-1,slot=-1;
};
static thread_local State s;
struct Transit {
    std::string who;
    Kit kit{};
    Looks outfit{},cells{},base{};
    std::array<std::string,6> paths{};
    int slot=-1;
    u32 owner=0,role=0;
};
static thread_local Transit transit;
static thread_local bool resumed=false;
static thread_local int drift=0;

static thread_local unsigned epoch;
static void trace(const std::string& text){
    (void)text;
}
static void clear(){
    if(s.save || s.bound)trace("clear");
    s=State{};
    s.ui.generation=++epoch;
    publish(s.ui);
}
static bool valid(u32 p){return HeapPointer(p)&&p<0x0ffdf000;}
static bool owner(RCtx* c,u32 l,u32 a,u32 m,u32 save){
    if(!valid(l)||!valid(a)||!valid(m)||!valid(save)||rd32(c,l)!=mh4g::VT_CLBMAIN ||
       rd32(c,l+0x7c)!=a || rd32(c,a+0xe30)!=m || m!=a+0xe38 ||
       rd8(c,m+0x30)!=1 || rd8(c,m+0x33)!=0 ||
       !rd32(c,save+0x58) || rd32(c,m+0x58)!=rd32(c,save+0x58) ||
       rd8(c,m+0x34)>1 || rd8(c,m+0x34)!=rd8(c,save+0x70))return false;
    for(int i=0;i<20;i+=4)if(rd32(c,m+0x5c+i)!=rd32(c,save+0x5c+i))return false;
    return rd16(c,save+0x5c)!=0;
}
static bool identity(RCtx* c,u32 m){
    if(rd32(c,m+0x58)!=s.id||s.ui.sex!=(rd8(c,m+0x34)?'f':'m'))return false;
    for(int i=0;i<5;i++)if(rd32(c,m+0x5c+4*i)!=s.name[i])return false;
    return true;
}
static bool records(RCtx* c,u32 save,u32 m,Kit& k){
    for(int j=0;j<168;j++){
        const u32 pos=j<28?0x1c0+j:0x70+j-28;
        k[j]=rd8(c,save+0x98+j);
        if(k[j]!=rd8(c,m+pos) || k[j]!=rd8(c,m+pos+(j<28?28:168)))return false;
    }
    return true;
}
static const gear4g::Item* item(int i){
    auto p=s.ui.kit.data()+28*i;
    if(i?p[0]!=i:p[0]<7||p[0]>20)return nullptr;
    return idx.current(p[0],p[2]+256*p[3],s.ui.sex);
}
static bool bind(RCtx* c,u32 m){
    for(int i=0;i<6;i++){
        auto v=item(i);
        auto p=s.ui.kit.data()+28*i;
        if(!v&&!(i==5&&p[0]==5&&p[2]+256*p[3]==884))return false;
        s.base[i]=v?v->model:0;
        s.paths[i]="data\\pl_"+(v?v->slot:std::string(1,s.ui.sex)+"_helm");
        if(i){
            const auto old=rd32(c,m+0x1f4+4*i);
            if(old!=rd32(c,m+0x210+4*i))return false;
            if((old&4095)!=s.base[i]&&(!s.prior[i]||(old&4095)!=s.prior[i]))return false;
        }
    }
    return true;
}
static unsigned target(int i){return s.next[i]?s.next[i]:s.base[i];}
static bool fieldKit(RCtx*c,u32 data){
    if(!resumed||transit.who.empty()||!valid(data)||!valid(transit.owner)||
       rd32(c,ITEM_BOX_OWNER)!=transit.owner)return false;
    int offset=-1,live=-1;
    for(int j=0;j<168;j++){
        if(rd8(c,data+0x32+j)!=transit.kit[j]&&offset<0)offset=j;
        if(rd8(c,transit.owner+0x98+j)!=transit.kit[j]&&live<0)live=j;
    }
    static u32 prev=0;
    if(prev!=data){
        prev=data;
        int name=-1;
        for(int j=0;j<0x300;j+=2){
            bool ok=true;for(int z=0;z<20;z++)if(rd8(c,data+j+z)!=rd8(c,transit.owner+0x5c+z)){ok=false;break;}
            if(ok){name=j;break;}
        }
        trace(fmt::format("field data {:x} kit {} save {} name {} sex {}",data,offset,live,name,rd8(c,data)));
    }
    if(offset>=0||live>=0)return false;
    for(int j=0;j<20;j++)if(rd8(c,data+28+j)!=rd8(c,transit.owner+0x5c+j))return false;
    return true;
}
static void questPiece(RCtx*c,RFunc fn){
    const u32 lr=c->r[14],p=c->r[1],loader=c->r[4];
    fn(c);
    if(!enabled)return;
    u32 data,part;
    if(lr==0xbaa59c&&valid(loader)){
        data=rd32(c,loader+0x460);part=rd8(c,loader+0x45c)+1;
    }else if((lr==0xae25d0||lr==0xae26e4)&&loader<5){
        data=c->r[6];part=loader+1;
    }else return;
    if(part>5||p!=data+0x32+28*part||!fieldKit(c,data))return;
    if(transit.outfit[part]&&c->r[0]==transit.base[part]){
        c->r[0]=transit.outfit[part];
        trace(fmt::format("quest part {} model {}",part,c->r[0]));
    }
}
// A quest actor is assembled independently from the town preview. Only the
// local hunter's own slot may supply its visual controller's model number.
static bool fieldWeapon(RCtx* c){
    const u32 type=transit.kit[0],model=transit.outfit[0],save=transit.owner;
    return resumed&&!transit.who.empty()&&type>=7&&type<=20&&model&&model<=999&&
           model!=transit.base[0]&&c->r[0]==transit.base[0]&&
           (weaponModels[type-7][model/32]&(1u<<(model%32)))&&
           valid(save)&&rd32(c,ITEM_BOX_OWNER)==save&&transit.role&&rd32(c,save+0x58)==transit.role;
}
static bool fieldController(RCtx* c,u32 p,u32 control){
    const u32 players=rd32(c,0xf98f08);
    if(!valid(players)||rd8(c,control+0x2b)!=1||rd8(c,control+0x5a)==1)return false;
    const u32 number=rd8(c,control+0x2f);
    if(number>=4)return false;
    const u32 hunter=rd32(c,players+0xa98+4*number);
    if(!valid(hunter)||c->r[6]!=hunter+0xe30)return false;
    const u32 m=rd32(c,hunter+0xe30),body=c->r[4];
    if(!valid(m)||p!=m+0x1c0||rd8(c,m+0x33)!=number||
       (body!=m+0x5bf8&&body!=m+0x6cf0)||rd32(c,body+0xe28)!=hunter)return false;
    // 0xadf978 publishes the resolved class+model before 0xadf9e0 attaches
    // slot 7/8. Read the actual attachment, never infer a second component.
    const u32 slot=body==m+0x5bf8?7:8;
    const u32 packed=rd32(c,players+0x18+number*0x2a0+0x218+4*slot);
    if(packed!=((u32(rd8(c,m+0x31))<<24)|transit.outfit[0]))return false;
    for(int j=0;j<20;j+=4)
        if(rd32(c,m+0x5c+j)!=rd32(c,transit.owner+0x5c+j))return false;
    for(int j=0;j<168;++j){
        const u32 offset=j<28?0x1c0+j:0x70+j-28;
        if(rd8(c,m+offset)!=transit.kit[j]||rd8(c,transit.owner+0x98+j)!=transit.kit[j])return false;
    }
    return true;
}
static void modelHook(RCtx* c,RFunc original){
    const u32 lr=c->r[14],p=c->r[1];
    original(c);
    if(enabled&&transit.outfit[0]&&(lr==0xbaa7f4||lr==0xae2608||lr==0xae271c||lr==0x2d1fec)&&fieldWeapon(c)){
        const u32 control=rd32(c,0xf976b8);
        if(valid(control)){
            if(lr==0x2d1fec){
                if(fieldController(c,p,control)){c->r[0]=transit.outfit[0];return;}
            }else{
                const u32 data=p-0x32;
                // 0x2ac2fc returns +0xa8 for the local player; +0x30c is its
                // temporary record. Do not dress a namesake in another slot.
                const bool local=data==control+0xa8||data==control+0x30c;
                const bool requested=lr==0xbaa7f4
                    ?valid(c->r[4])&&rd32(c,c->r[4]+0x460)==data
                    :c->r[6]==data&&c->r[8]<4&&c->r[8]==rd8(c,control+0x2f);
                if(local&&requested&&fieldKit(c,data)){c->r[0]=transit.outfit[0];return;}
            }
        }
    }
    if(!enabled||!s.bound||s.blocked||!s.next[0])return;
    const u32 m=s.obj;
    if(!((p==m+0x1c0&&lr==0x2d1fec)||(p==m+0x1dc&&(lr==0x648048||lr==0x6495b8||lr==0x649660))))return;
    if(rd32(c,ITEM_BOX_OWNER)!=s.save||!owner(c,rd32(c,mh4g::LOBBY),s.actor,m,s.save)||!identity(c,m))return;
    for(int j=0;j<28;j++)if(rd8(c,p+j)!=s.ui.kit[j]||rd8(c,s.save+0x98+j)!=s.ui.kit[j])return;
    for(int j=28;j<168;j++)if(rd8(c,s.save+0x98+j)!=s.ui.kit[j])return;
    if(c->r[0]==s.base[0])c->r[0]=s.next[0];
}
static void pathHook(RCtx* c,RFunc original){
    const u32 p=c->r[2],lr=c->r[14],model=c->r[3];

    if(enabled&&s.bound&&s.awaiting&&p>=0xe95000&&p<0xe97000&&(lr==0xbac380||lr==0xbac3bc)){
        for(int i=0;i<6;i++){
            if(!(s.awaiting&(1u<<i))||model!=target(i))continue;
            const auto& name=s.paths[i];
            bool same=true;
            for(unsigned j=0;j<=name.size();j++)if(rd8(c,p+j)!=static_cast<unsigned char>(name[j]))same=false;
            if(same)s.seen|=1u<<i;
        }
    }
    original(c);
}
static bool idle(RCtx* c,u32 m){
    return !rd32(c,m+0x230)&&!rd16(c,m+0x234);
}
static bool matched(RCtx* c,u32 m){
    for(int i=1;i<=5;i++){
        auto v=rd32(c,m+0x1f4+i*4);
        if(v!=rd32(c,m+0x210+i*4)||(v&4095)!=target(i))return false;
    }
    return true;
}
static void issue(RCtx* c,Looks to,bool rollback=false){
    unsigned bits=0;
    u32 m=s.obj;
    // Forcing a reload of unchanged pieces can leave the native loader busy.
    const bool retryWeapon=rollback&&(s.awaiting&1);
    s.next=to;s.seen=s.age=0;s.rollback=rollback;
    for(int i=1;i<=5;i++){
        const auto p=m+0x210+4*i;
        const auto old=rd32(c,p);
        if((old&4095)==target(i)&&(rd32(c,m+0x1f4+4*i)&4095)==target(i))continue;
        wr32(c,p,(old&~4095u)|target(i));
        bits|=1u<<i;
        if(!target(i))s.seen|=1u<<i;
    }
    if(bits)wr16(c,m+0x232,bits>>1);
    if(to[0]!=s.live[0]||s.prior[0]||retryWeapon){bits|=1;wr16(c,m+0x234,1);}
    s.awaiting=bits;
    if(!bits){s.awaiting=0;s.live=to;s.ui.status=rollback?"已回退原装":"原装";return;}
    s.ui.status=rollback?"正在恢复原装":"正在切换";
    trace(fmt::format("request {} rollback {} targets {} {} {} {} {} {}",bits,rollback,target(0),target(1),target(2),target(3),target(4),target(5)));
}
static thread_local int purpose=0;
#include "sets.inc"
static void frame(RCtx* c){
    if(!enabled)return;
    auto state=gameState(c);
    if(state.front_end){
        if(!transit.who.empty())trace("title reset");
        transit={};resumed=false;purpose=0;
        if(s.save)clear();
        return;
    }
    if(state.place!=GameState::PLACE_TOWN){
        resumed=true;
        if(s.save)clear();
        return;
    }
    const u32 l=rd32(c,mh4g::LOBBY),save=rd32(c,ITEM_BOX_OWNER);
    const u32 a=valid(l)?rd32(c,l+0x7c):0,m=valid(a)?rd32(c,a+0xe30):0;
    // A different screen layout can hide help panes without closing the native box.
    const bool top=valid(l)&&rd8(c,l+0xe8b8)==1&&rd8(c,l+0xe8c1)==0&&
        rd8(c,l+0xe8c2)==7&&rd8(c,l+0xe8be)<7&&rd32(c,l+0xe8c8)==a;
    if(!owner(c,l,a,m,save)){
        if(s.save)clear();
        static bool reported=false;
        if(top&&!reported){
            trace(fmt::format("unbound {:x} {:x} {:x} sex {} {}",l,a,m,valid(save)?rd8(c,save+0x70):255,valid(m)?rd8(c,m+0x34):255));reported=true;
        }
        return;
    }
    if(s.save&&(save!=s.save||s.obj!=m||s.actor!=a||!identity(c,m)))clear();
    if(!s.save&&(!rd32(c,save+0x58)||rd32(c,m+0x58)!=rd32(c,save+0x58)))return;
    if(!s.save){
        s.save=save;s.obj=m;s.actor=a;s.id=rd32(c,m+0x58);
        for(int i=0;i<5;i++)s.name[i]=rd32(c,m+0x5c+4*i);
        s.ui.sex=rd8(c,m+0x34)?'f':'m';
    }
    if((boxBits&64)&&!s.sets){s.sets=true;trace("native set preview");}
    setEvent(c,l);
    if(s.ui.visible!=top){s.ui.visible=top;s.ui.generation=++epoch;}

    Kit k{};
    const bool consistent=records(c,save,m,k);
    if(!consistent||!idle(c,m)){
        if(s.awaiting&&++s.age==180){trace("busy timeout");s.ui.status="等待原生重载结束";}
        s.ui.visible=top&&consistent&&s.awaiting&&s.ui.kit==k;publish(s.ui);return;
    }
    if(!s.bound||s.ui.kit!=k){
        // A native set can keep a weapon or armour instance alive across two different kits.
        if(s.bound)s.prior=s.next;
        s.bound=false;s.awaiting=0;s.next=s.live={};s.blocked=false;
        if(rd8(c,l+0xe8b8)==14){s.ui.visible=false;publish(s.ui);return;}
        bool carry=transit.who==roleKey(c)&&transit.kit==k&&s.chosen<0;
        if(carry)s.prior=transit.outfit;
        const bool good=enabled;
        s.ui.kit=k;s.ui.generation=++epoch;
        if(!good||!bind(c,m)){
            s.ui.visible=false;publish(s.ui);
            static bool logged=false;
            if(!logged){trace(fmt::format("reject index {} type {} model {}",good,int(k[0]),rd32(c,m+0x1f8)));logged=true;}
            return;
        }
        s.bound=true;
        trace(fmt::format("bound {} {} {} {} {} {} {} {}",s.ui.sex,int(k[0]),s.base[0],s.base[1],s.base[2],s.base[3],s.base[4],s.base[5]));
        s.ui.status="原装";
        s.slot=s.chosen>=0?s.chosen:uniqueSlot(c);
        s.chosen=-1;
        Looks to{};
        if(carry){
            to=transit.outfit;s.source=transit.cells;s.slot=transit.slot;
            trace("session rebind");
        }else accessSet(c,s.slot,false,to);
        if(to!=Looks{}||s.prior!=Looks{})issue(c,to);
        s.prior={};
        s.sets=false;
    }
    if(rd8(c,l+0xe8b8)!=14&&s.chosen>=0&&!s.awaiting&&!s.blocked){
        Looks to{};
        s.slot=s.chosen;s.chosen=-1;
        accessSet(c,s.slot,false,to);
        if(to[0])s.prior[0]=to[0];
        if(to!=s.live||!matched(c,m)||to[0])issue(c,to);
        s.prior={};
    }
    s.ui.slot=s.slot+1;
    if(top)s.sets=false;
    if(s.awaiting){
        ++s.age;
        if(s.age>=5&&matched(c,m)&&(s.seen&s.awaiting)==s.awaiting){
            s.live=s.next;s.awaiting=0;s.ui.status=s.rollback?"已回退原装":"已切换";
            trace(fmt::format("settled seen {} rollback {}",s.seen,s.rollback));
        }else if(s.age>100){
            trace(fmt::format("failed {} seen {}",s.awaiting,s.seen));
            if(!s.rollback)issue(c,{},true);
            else{s.blocked=true;s.awaiting=0;s.ui.status="回退未确认，已停用";}
        }
    }
    if(!s.awaiting&&s.bound&&!s.blocked&&rd8(c,l+0xe8b8)!=14){
        if(s.live!=Looks{}&&!matched(c,m)){
            if(++drift==6){trace("model drift");issue(c,s.live);drift=0;}
        }else drift=0;
        if(!s.awaiting&&(transit.kit!=k||transit.outfit!=s.live||transit.cells!=s.source||transit.slot!=s.slot||transit.who!=roleKey(c))){
            transit={roleKey(c),k,s.live,s.source,s.base,s.paths,s.slot,s.save,s.id};
            trace(fmt::format("carry slot {} targets {} {} {} {} {} {}",s.slot+1,target(0),target(1),target(2),target(3),target(4),target(5)));
        }
    }
    publish(s.ui);
}
}
