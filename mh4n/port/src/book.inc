static bool inSets(RCtx*c,u32 m){
    return valid(m)&&s.save&&rd8(c,m)==1&&rd8(c,m+6)==5&&rd8(c,m+9)==1&&
           rd8(c,m+11)==4&&rd8(c,m+7)<4&&rd32(c,m+16)==s.actor;
}
static bool safeSet(RCtx*c){
    Kit k{};
    return s.bound&&!s.blocked&&!s.awaiting&&s.save==rd32(c,ITEM_BOX_OWNER)&&
        owner(c,rd32(c,mh4g::LOBBY),s.actor,s.obj,s.save)&&identity(c,s.obj)&&
        s.id&&s.id==rd32(c,s.save+0x58)&&idle(c,s.obj)&&matched(c,s.obj)&&
        records(c,s.save,s.obj,k)&&k==s.ui.kit;
}
struct BindingView {
    int start=0,result=0,confirmed=-1;
    u32 menu=0;
    std::array<bool,40> occupied{},match{},stored{};
};
static thread_local BindingView bindings;
static int selected(RCtx*c){
    u32 q=bindings.menu+0x13c4;
    if(!valid(bindings.menu)||rd8(c,q+3)>7||rd8(c,q+4)>4)return -1;
    return rd8(c,q+3)+8*rd8(c,q+4);
}
static bool eligible(int i){
    return i>=0&&i<40&&((purpose==1&&bindings.match[i]&&s.live!=Looks{})||
        (purpose==2&&bindings.stored[i]));
}
static void prepare(RCtx*c,u32 menu,int action){
    bindings={};bindings.menu=menu;
    int matches=0,first=-1,stored=0;
    auto who=roleKey(c);
    for(int i=0;i<40;i++){
        auto r=record(c,i);
        bindings.occupied[i]=(r[0]!=255||r[1]!=255);
        if((bindings.match[i]=bindings.occupied[i]&&current(c,r)))++matches;
        gearstore::File f(who,i,""); Looks tmp{};
        if((bindings.stored[i]=f.read(tmp,nullptr,true)==gearstore::Result::Found)){
            ++stored;
            if(first<0)first=i;
        }
    }
    bindings.start=action==2?std::max(0,first):matches==1?uniqueSlot(c):0;
    purpose=action;
    trace(fmt::format("native list {} default {} matches {} records {}",purpose,bindings.start+1,matches,stored));
}
static void setPad(RCtx*c,u32 m,u32 p,u32 press){
    int tap=click.exchange(-1),pos=point.exchange(-1);
    if(purpose){
        int target=purpose+3;
        purpose=0;ext=-1;
        wr32(c,p+0x348,0);wr8(c,m+7,target==5?0:3);
        c->r[0]=target==5?1:2;
        trace("back to submenu");return;
    }
    if(press&32){ext=-1;return;}
    int row=tap>=0?tap:pos;
    if(row>=0&&row<6){
        if(tap>=0){
            ext=row>=4?row:-1;
            wr8(c,m+7,ext>=4?row-2:row);
            if(row<4){wr32(c,p+0x348,16);c->r[0]=16;return;}
        }else if(row!=(ext>=4?ext:int(rd8(c,m+7)))&&!press){
            ext=-1;
            if(row==5){wr8(c,m+7,0);c->r[0]=1;}
            else {wr8(c,m+7,row?row-1:1);c->r[0]=row?2:1;}
            return;
        }
    }
    if(ext>=4&&((press&16)||tap>=4)){
        if(!safeSet(c)){wr32(c,p+0x348,0);c->r[0]=0;return;}
        prepare(c,m,ext-3);ext=-1;
        wr8(c,m+7,0);wr32(c,p+0x348,16);c->r[0]=16;
    }
}
// The game's cursor init, slot names, selection predicate and commit.
static void initList(RCtx*c,RFunc fn){
    if(purpose&&c->r[14]==0xa3efc8&&c->r[4]==bindings.menu+0x13c4){
        wr8(c,c->r[4]+3,bindings.start%8);
        wr8(c,c->r[4]+4,bindings.start/8);
        trace("native cursor init");
    }
    fn(c);
}
static void slotName(RCtx*c,RFunc fn){
    if(purpose&&c->r[3]<40&&c->r[2]==s.save+0x12668+86*c->r[3]){
        int i=c->r[3];
        bool blank=purpose==2&&!bindings.stored[i];
        if(blank||!bindings.occupied[i]){
            u32 sp=c->r[13];c->r[13]-=32;
            c->r[2]=c->r[13];
            const char* t=blank?"-":purpose==1?"--":"*";
            for(int j=0;j<4;j++){wr16(c,c->r[2]+j*2,t[j]);if(!t[j])break;}
            fn(c);c->r[13]=sp;return;
        }
    }
    fn(c);
}
static void canSelect(RCtx*c,RFunc fn){
    u32 q=c->r[2];
    fn(c);
    if(purpose&&q==bindings.menu+0x13c4){
        int i=selected(c);
        wr8(c,q+10,eligible(i)?1:3);
    }
}
static void commitSet(RCtx*c,RFunc fn){
    if(!purpose){fn(c);return;}
    if(c->r[14]!=0xa66724)return;
    // Never delegate an appearance commit, even on invalid, stale or busy state.
    int i=selected(c);
    bindings.result=-1;
    if(c->r[1]!=bindings.menu||!eligible(i)||
       c->r[2]!=s.save+0x1265a+86*i||!safeSet(c)||i!=bindings.confirmed)return;
    auto r=record(c,i);
    bool match=(r[0]!=255||r[1]!=255)&&current(c,r);
    audit(c);
    Looks val=s.live;
    if(purpose==1&&match&&accessSet(c,i,true,val)){
        bindings.result=1;bindings.stored[i]=true;
    }else if(purpose==2&&accessSet(c,i,false,val,true)){
        bindings.result=2;bindings.stored[i]=false;
        if(match&&s.slot==i){s.source={};issue(c,{});}
    }
    audit(c);
}
static void listTick(RCtx*c,RFunc fn){
    if(!purpose||c->r[2]!=bindings.menu+0x13c4){fn(c);return;}
    u32 q=c->r[2];int prev=rd8(c,q),i=selected(c);
    fn(c);
    int now=rd8(c,q),j=selected(c);
    if(now==1&&prev==0){bindings.confirmed=j;bindings.result=0;trace(fmt::format("ask {} {}",purpose,j+1));}
    if(now!=prev||j!=i)trace(fmt::format("slot {} dialog {} result {}",j+1,now,bindings.result));
}
static void filterSet(RCtx*c,u32 menu,u32 p,u32 press){
    if(!purpose||menu!=bindings.menu)return;
    u32 q=menu+0x13c4;
    if(rd8(c,q)==0){
        wr32(c,c->r[13],0);
        wr32(c,p+0x348,press&~0x4080u);c->r[0]&=~0x4080u;
        if(!eligible(selected(c))&&(c->r[7]||rd8(c,q+11))){
            trace(fmt::format("disabled {}",selected(c)+1));
            c->r[7]=0;wr8(c,q+11,0);
        }
    }
}
static void publishBook(RCtx*c,u32 m){
    bool on=inSets(c,m);
    if(!on){ext=-1;point=-1;click=-1;}
    if(!valid(m)||m!=bindings.menu||(rd8(c,m)!=14&&!on))purpose=0;
    int mode=on?0:-1;
    if(purpose&&!on){
        bookPos=selected(c);
        mode=1+rd8(c,m+0x13c4);
        answer=mode==2?int(rd32(c,m+0x13d0)):-1;
    }
    if(menuMode.exchange(mode)!=mode)request=-1;
}
