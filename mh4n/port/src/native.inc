namespace looks {
static std::atomic<int> screen{0},touch{0};
static void wr8(RCtx*c,u32 a,int x){c->mem[a]=x;}
static int tap(int id){int v=touch.exchange(0);return v/10==id?v%10:0;}
static thread_local bool extra=false,duplicate=false;

static bool parentShown(RCtx* c){
    if(!enabled||!s.bound)return false;
    u32 lobby=rd32(c,mh4g::LOBBY),p=lobby+0xe8b8;
    return valid(lobby)&&rd32(c,lobby)==mh4g::VT_CLBMAIN&&rd8(c,p)==1&&rd8(c,p+9)<=1&&
        rd8(c,p+10)==7&&rd8(c,p+6)<7&&rd32(c,p+16)==s.actor;
}
static bool atTop(RCtx* c){
    if(!enabled||!s.bound||!s.ui.visible)return false;
    const u32 lobby=rd32(c,mh4g::LOBBY),p=lobby+0xe8b8;
    return valid(lobby)&&rd32(c,lobby)==mh4g::VT_CLBMAIN&&rd8(c,p)==1&&rd8(c,p+9)==0&&
      rd8(c,p+10)==7&&rd8(c,p+6)<7&&rd32(c,p+16)==s.actor;
}
static thread_local int ext=-1;
static bool inSets(RCtx*,u32);
static void step(RCtx* c,RFunc fn){
    if(c->r[14]==0xa2fd64&&c->r[1]==4&&inSets(c,rd32(c,mh4g::LOBBY)+0xe8b8)){
        if(ext>=4)c->r[0]=ext;
        c->r[1]=6;fn(c);
        ext=c->r[0]>=4?int(c->r[0]):-1;
        if(ext>=4)c->r[0]=ext-2;
        return;
    }
    if(c->r[14]!=0xa2fb50||c->r[1]!=7||!atTop(c)){fn(c);return;}
    const u32 from=c->r[0];
    if(extra&&from==6)c->r[0]=7;
    c->r[1]=8;
    fn(c);
    extra=c->r[0]==7;
    trace(fmt::format("step {} -> {}",from,c->r[0]));
    // Never expose index 7 to the original seven-way dispatch table.
    if(extra)c->r[0]=6;
}

static thread_local bool grid=false,backToExtra=false;
static const gear4g::Item* pick(RCtx* c,u32 cell){
    if(!s.bound||!valid(s.save)||s.save!=rd32(c,ITEM_BOX_OWNER)||
       cell<s.save+0x1796||cell>=s.save+0x1796+1500*28||(cell-s.save-0x1796)%28)return nullptr;
    int t=rd8(c,cell);
    if(t<1||(t>5&&t!=s.ui.kit[0]))return nullptr;
    return idx.current(t,rd16(c,cell+2),s.ui.sex);
}
// Only the native grid renderer's per-icon eligibility temporaries.
static void icon(RCtx* c,RFunc fn){
    if(grid&&c->r[14]==0x5728e0){
        u32 sp=c->r[13],cell=c->r[1];
        if(rd32(c,sp+4)==cell&&rd32(c,sp+0x1d0)==0x90){
            bool ok=pick(c,cell)!=nullptr;
            wr32(c,sp+0x1c,!ok);wr32(c,sp+0x34,ok);
            static int first=0;
            if(first++<2)trace(fmt::format("icon {:x} owner {:x} allowed {}",cell,s.save,ok));
        }
    }
    fn(c);
}
static void audit(RCtx*c){
    std::string bytes;
    for(auto pair:{std::pair<u32,u32>{0x98,210},{0x1796,42000},{0x1265a,3440}})
        for(u32 j=0;j<pair.second;j++)bytes+=char(rd8(c,s.save+pair.first+j));
    trace("kit+box+sets "+gearstore::hex(gearstore::digest(bytes)));
}
#include "book.inc"
static void pad(RCtx* c,RFunc fn){
    const u32 lr=c->r[14];
    fn(c);
    if(!enabled||(!s.save&&!grid))return;
    u32 p=rd32(c,0x1037c4c),menu=rd32(c,mh4g::LOBBY)+0xe8b8;
    if(!valid(p))return;
    auto press=rd32(c,p+0x348);
    if(lr==0xa663c0){
        if(purpose&&menu==bindings.menu&&rd8(c,menu+0x13c4)==1){
            int v=rd32(c,menu+0x13d0);
            int cmd=tap(40+v);
            if(!press&&(v==0||v==1)&&(cmd==1||cmd==2)){
                press=cmd-1==v?16:cmd==1?1:2;
                wr32(c,p+0x348,press);c->r[0]=press;
            }
        }
        filterSet(c,menu,p,press);
    }
    if(lr==0xa2f9d8&&inSets(c,menu)){int cmd=tap(30);if(cmd==4||cmd==5)click=cmd;setPad(c,menu,p,press);return;}
    if(lr==0xa08a70&&grid){
        int cmd=tap(10);
        if(cmd==2)press|=16;
        if(cmd==3){press|=32;c->r[0]|=32;}
        wr32(c,p+0x348,press&~0x4010u);
        c->r[0]&=~0x4010u;
        if(!valid(menu)||!valid(s.save)||rd32(c,ITEM_BOX_OWNER)!=s.save)return;
        const u32 q=menu+0x1164;
        int n=100*rd8(c,q+2)+10*rd16(c,q+18)+rd16(c,q+16);
        if(press&0x4030)audit(c);
        if((press&0x20)&&!(press&0x80)&&!rd8(c,q)&&(c->r[0]&0x20)){
            // Let the game's own exit rebuild the top-level layout directly.
            wr8(c,menu+6,6);wr8(c,menu+9,0);backToExtra=true;
        }
        if((press&16)&&!(press&0x4020)&&rd8(c,menu)==9&&!rd8(c,q)&&!rd8(c,q+0x21)&&
           rd8(c,q+2)<15&&rd16(c,q+16)<10&&rd16(c,q+18)<10&&s.bound&&!s.blocked&&!s.awaiting){
            u32 cell=s.save+0x1796+n*28;
            auto v=pick(c,cell);
            trace(fmt::format("pick {} type {} id {} model {}",n,rd8(c,cell),rd16(c,cell+2),v?v->model:0));
            Kit k{};
            if(v&&owner(c,rd32(c,mh4g::LOBBY),s.actor,s.obj,s.save)&&identity(c,s.obj)&&
               records(c,s.save,s.obj,k)&&k==s.ui.kit&&idle(c,s.obj)&&matched(c,s.obj)){
                auto to=s.live;
                int i=v->type>5?0:v->type;
                to[i]=unsigned(v->model)==s.base[i]?0:v->model;
                s.source[i]=to[i]?n+1:0;
                if(to!=s.live)issue(c,to);
            }
        }
        return;
    }
    if(lr!=0xa2f9d8||!valid(menu))return;
    if(grid){
        grid=false;
        if(s.save){trace("returned");audit(c);}
        if(backToExtra&&rd8(c,menu+9)==0&&rd8(c,menu+6)==6)extra=true;
        backToExtra=false;
    }
    if(!atTop(c))return;
    if(rd8(c,menu+6)!=6)extra=false;
    int row=tap(20)==2?8:hover.exchange(-1);
    if(row==8&&!(press&32)){
        extra=true;wr8(c,menu+6,6);
        press|=16;wr32(c,p+0x348,press);c->r[0]|=16;
        trace("mouse click 8");
    }else if(row>=0&&row<=7&&!press&&row!=int(extra?7:rd8(c,menu+6))){
        extra=false;
        wr8(c,menu+6,row?row-1:1);
        c->r[0]=row?2:1;
        trace(fmt::format("mouse hover {}",row+1));
    }
    if(extra&&(press&16)&&(c->r[0]&16)){
        wr8(c,menu+6,4);wr8(c,menu+7,0);wr8(c,menu+9,1);wr8(c,menu+11,5);
        grid=true; extra=false;
        trace("native grid");audit(c);
        std::array<int,21> first;first.fill(-1);
        for(int j=0;j<1500;j++){
            u32 cell=s.save+0x1796+j*28;
            int t=rd8(c,cell);
            if(t>20||first[t]!=-1)continue;
            auto v=pick(c,cell);
            if(v&&s.base[t>5?0:t]==unsigned(v->model))continue;
            first[t]=j;
        }
        trace(fmt::format("first empty {} armor {} {} {} {} {} charm {} same {} other {}",first[0],first[1],first[2],first[3],first[4],first[5],first[6],first[s.ui.kit[0]],first[s.ui.kit[0]==7?8:7]));
    }
}
struct Restore {
    RCtx* c;
    std::vector<std::pair<u32,u32>> data;
    void set(u32 p,u32 n){data.emplace_back(p,rd32(c,p));wr32(c,p,n);}
    void number(u32 p,float f){u32 u;memcpy(&u,&f,4);set(p,u);}
    ~Restore(){for(auto it=data.rbegin();it!=data.rend();++it)wr32(c,it->first,it->second);}
};
static u32 findNode(RCtx* c,u32 p,u32 hash){
    for(int n=0;n<24&&valid(p);n++,p=rd32(c,p+20))if(rd32(c,p)==hash)return p;
    return 0;
}
static thread_local std::array<u32,4> spare{};
static thread_local bool primed=false;
static thread_local u32 slotLobby=0;
static bool frameSlots(RCtx* c,u32 root){
    if(!valid(root)||rd32(c,root)!=0x3fbbf99f)return false;
    u32 part=rd32(c,root+20);
    if(!valid(part)||rd32(c,part)!=0x26a0c8de)return false;
    u32 p=rd32(c,part+32);
    const u32 hashes[]={0xcc9d8960,0xbb9ab9f6,0x19569021,0x5bd73c9b};
    for(int i=0;i<4;i++){
        if(!valid(p)||rd32(c,p)!=hashes[i]||rd8(c,p+16)!=0)return false;
        u32 d=rd32(c,p+8);
        if(!valid(d))return false;
        spare[i]=rd32(c,d+0x58)&~255u;
        for(int j=0;j<i;j++)if(spare[i]==spare[j])return false;
        p=rd32(c,p+20);
    }
    return !p;
}
// The two validated overlay packs replace core_common.arc. Their font_jpn
// agrees on these cells only. Preserve every other glyph and layout.
static std::atomic<bool> useOverlayFont{false};
static u32 boxGlyph(u32 v){
    if(!useOverlayFont.load(std::memory_order_relaxed))return v;
    switch(v){
    case 0x3f3e:return 0x3eaf; // 装
    case 0xd71:return 0xd6f; // 备
    case 0x133b:return 0x1339; // 幻
    case 0x768:return 0x766; // 化
    case 0x2c6a:return 0x2bdb; // 登
    case 0x4275:return 0x41e6; // 记
    case 0x40a1:return 0x4012; // 解
    case 0x4d55:return 0x4cc6; // 除
    case 0xdc3:return 0xdc1; // 套
    case 0x82d:return 0x82b; // 变
    case 0x1bd7:return 0x1bd5; // 更
    case 0x2c73:return 0x2be4; // 的
    case 0xd81:return 0xd7e; // 外
    case 0x4080:return 0x3fb0; // 观
    case 0x14e:return 0x14e; // 。
    case 0x16df:return 0x16dd; // 成
    case 0x6ef:return 0x6ed; // 功
    case 0xd9c:return 0xd9a; // 失
    case 0x43f0:return 0x4361; // 败
    case 0x1d40:return 0x5d40; // ？
    case 0x1abe:return 0x1abc; // 无
    case 0x1419:return 0x1417; // 录
    case 0x30b9:return 0x302a; // 空
    case 0x1f79:return 0x1eea; // 槽
    case 0x24b:return 0x249; // 不
    case 0x3168:return 0x30d9; // 符
    case 0x42bd:return 0x422e; // 请
    case 0x593:return 0x591; // 先
    case 0x429b:return 0x420c; // 试
    case 0x30be:return 0x302f; // 穿
    default:return v;
    }
}
static bool row(RCtx* c,u32 object,u32 hash,Restore& tmp){
    u32 root=rd32(c,object+8);
    if(!valid(root))return false;
    if(hash==0xD3721A87)return rd32(c,root)==0x3fbbf99f;
    bool text=hash==0xdf5f0ced;
    u32 part=findNode(c,root,text?0x1f231f01:0xebae6400);
    if(!part)return false;
    u32 last=findNode(c,rd32(c,part+32),text?0xf269df20:0xa1d60447);
    if(!last)return false;
    u32 next=rd32(c,last+20);
    if(!valid(next))return false;
    if(text){
        // Four cells from this title's Chinese font, rendered by the game's own glyph sprites.
        const u32 codes[]={0x3f3e,0xd71,0x133b,0x768};
        u32 g=rd32(c,next+32);
        int slot=0;
        for(auto code:codes){
            code=boxGlyph(code);
            if(!valid(g)||rd8(c,g+16)!=0)return false;
            u32 d=rd32(c,g+8);
            if(!valid(d)||!(rd32(c,d+4)&0x80000000))return false;
            tmp.set(d+0x58,spare[slot++]|(rd32(c,d+0x58)&255u));
            tmp.set(d+4,0x80000000u|(code>>12));
            tmp.number(d+0x30,(code&63)/64.f);
            tmp.number(d+0x34,((code>>6)&63)/64.f);
            g=rd32(c,g+20);
        }
    }
    tmp.set(object+8,part);
    tmp.set(part+32,last);
    return true;
}
#include "rows.inc"
static void draw(RCtx* c,RFunc fn){
    u32 object=c->r[0];
    if(!enabled||!valid(object)){fn(c);return;}
    const u32 h=rd32(c,object);
    Restore clean{c,{}};
    if(h==0xa015873b&&inSets(c,rd32(c,mh4g::LOBBY)+0xe8b8)&&(rd32(c,object+0x44)&0x400))
        subRows(c,fn,object,clean);
    if(h==0xaa4cb539&&inSets(c,rd32(c,mh4g::LOBBY)+0xe8b8))return;
    if(h==0xaa4cb539&&(purpose||ext>=4))setHelp(c,clean,object);
    static thread_local bool restoreHelp=false;
    if(enabled&&h==0xaa4cb539&&(restoreHelp||(extra&&atTop(c)))){
        restoreHelp=extra&&atTop(c);
        clean.set(object+0x44,rd32(c,object+0x44)&~0x100u);
        if(restoreHelp){
            u32 label=findNode(c,rd32(c,object+8),0xf733d562);
            u32 node=label?rd32(c,label+20):0,g=valid(node)?rd32(c,node+32):0;
            unsigned j=0;
            const unsigned codes[]={0x82d,0x1bd7,0x3f3e,0xd71,0x2c73,0xd81,0x4080,0x14e};
            while(valid(g)&&j<8){
                const auto code=boxGlyph(codes[j++]);
                u32 d=rd32(c,g+8);
                if(!valid(d)||!(rd32(c,d+4)&0x80000000u))break;
                clean.set(d+4,0x80000000u|(code>>12));
                clean.number(d+0x30,(code&63)/64.f);clean.number(d+0x34,((code>>6)&63)/64.f);
                if(j==8)clean.set(g+20,0);
                g=rd32(c,g+20);
            }
        }
    }
    if(h==0xd3721a87&&enabled){
        const u32 root=rd32(c,object+8);
        if(frameSlots(c,root)){
            clean.set(object+0x44,rd32(c,object+0x44)&~0x100u);
            if(parentShown(c)){
                clean.set(root+20,0);
                slotLobby=rd32(c,mh4g::LOBBY);
                primed=true;
            }
        }
    }
    if(!parentShown(c)||slotLobby!=rd32(c,mh4g::LOBBY))primed=false;
    if(!primed||(h!=0xd3721a87&&h!=0x22eb5ddf&&h!=0xdf5f0ced)||!(rd32(c,object+0x44)&0x400)){
        fn(c);return;
    }
    {
        Restore tmp{c,{}};
        if(row(c,object,h,tmp)){
            tmp.set(object+0x44,rd32(c,object+0x44)&~0x100u);
            tmp.set(object+0x40,rd32(c,object+0x40));
            auto saved=*c;
            duplicate=true;fn(c);duplicate=false;
            *c=saved;
        }
    }

    fn(c);
}
static void offset(RCtx* c,u32 object,u32 constants){
    if(duplicate||(extra&&rd32(c,object)==0x566ebcdb&&atTop(c)))
        WriteF32(c,constants+4,ReadF32(c,constants+4)-(rd32(c,object)==0xa015873b?36.f:18.f));
}
static void observe(RCtx* c){
    auto menu=rd32(c,mh4g::LOBBY)+0xe8b8;
    publishBook(c,menu);
    int id=grid&&s.save?10:atTop(c)?20:menuMode==0?30:menuMode==2&&answer>=0&&answer<=1?40+answer.load():0;
    // Closing the blue chest can leave its top selection in the lobby state.
    // Publish Android's touch shortcuts only while the native rows are drawn.
    if(id==20 && (boxBits&3)!=3)id=0;
    if(screen.exchange(id)!=id)touch=0;
    unsigned long long bits=0;
    if(grid&&s.bound&&valid(menu)&&rd8(c,menu)==9&&rd8(c,menu+0x1164)==0){
        int page=rd8(c,menu+0x1166);
        bits=1ull<<48;
        if(boxBits&128)bits|=1ull<<49;
        if(boxBits&128)for(int i=0;i<6;i++){
            if(!s.live[i]||s.blocked)continue;
            auto match=[&](unsigned j){
                if(j>=1500)return false;
                auto v=pick(c,s.save+0x1796+j*28);
                return v&&(v->type>5?0:v->type)==i&&unsigned(v->model)==s.live[i];
            };
            unsigned j=s.source[i]-1;
            if(!match(j)){
                for(j=0;j<1500&&!match(j);j++){}
                if(j==1500)continue;
                if(!s.awaiting)s.source[i]=j+1;
            }
            if(int(j/100)==page)bits|=(1ull+j%100)<<(8*i);
        }
        static unsigned long long last=0;
        if(last!=bits){trace(fmt::format("marks page {} {:x}",page+1,bits));last=bits;}
    }
    marks.store(bits);
    topActive=atTop(c);
    if(!topActive)hover=-1;
    if(!atTop(c))extra=false;
    else if(backToExtra)extra=true;
    if(s.save){
        u32 p=rd32(c,mh4g::LOBBY)+0xe8b8;
        static std::string last;
        auto now=fmt::format("menu {} {} {} {} {}",rd8(c,p),rd8(c,p+6),rd8(c,p+7),rd8(c,p+9),rd8(c,p+11));
        if(now!=last){last=now;trace(now);}
    }
    if(atTop(c)){
        static int last=-1;
        int i=extra?7:rd8(c,rd32(c,mh4g::LOBBY)+0xe8be);
        if(i!=last){last=i;trace(fmt::format("cursor {}",i+1));}
    }
}
}
