using gearstore::Record;
static Record record(RCtx* c,int index){
    Record r{};
    if(index>=0&&index<40)for(unsigned j=0;j<r.size();j++)r[j]=rd8(c,s.save+0x1265a+86*index+j);
    return r;
}
static bool current(RCtx* c,const Record& r){
    for(int i=0;i<14;i++)if(rd8(c,s.save+0x15c+i)!=r[i])return false;
    for(int part=0;part<7;part++)
        for(int j=0;j<6;j++)if(rd8(c,s.save+0x98+28*part+6+j)!=r[42+6*part+j])return false;
    return true;
}
static int uniqueSlot(RCtx* c){
    int pick=-1;
    for(int i=0;i<40;i++)if(current(c,record(c,i))){
        if(pick!=-1)return -1;
        pick=i;
    }
    return pick;
}
static bool validModels(const Looks& outfit){
    for(int i=0;i<6;i++)if(outfit[i]){
        if(outfit[i]>999||outfit[i]==s.base[i])return false;
        bool ok=false;
        for(int id=1;id<=986&&!ok;id++){
            auto v=idx.current(s.ui.kit[28*i],id,s.ui.sex);
            ok=v&&unsigned(v->model)==outfit[i];
        }
        if(!ok)return false;
    }
    return true;
}
static std::string roleKey(RCtx*c){
    std::string who="MH4G-JP";
    for(int i=0;i<8;i++)who+=char(rd8(c,s.save+0x54+i));
    return who+gearstore::bytes(s.name)+s.ui.sex;
}
static bool accessSet(RCtx* c,int slot,bool store,Looks& value,bool erase=false){
    using namespace gearstore;
    if(!store&&!erase)value={};
    if(!store&&!erase)s.source={};
    if(slot<0||slot>=40||(!erase&&!current(c,record(c,slot)))){
        s.ui.status="先调用或登记";trace("no unique set");return false;
    }
    if(!erase&&!store)s.slot=slot;
    const auto r=record(c,slot);
    if(!s.id||s.id!=rd32(c,s.save+0x58)||!identity(c,s.obj)){
        s.ui.status="角色校验失败";trace("role mismatch");return false;
    }
    auto who=roleKey(c);
    File file(who,slot,bytes(r)+bytes(s.ui.kit));
    if(erase){
        Looks old{};
        std::error_code ec;
        if(file.read(old,nullptr,true)!=Result::Found||!std::filesystem::remove(file.path,ec))return false;
        trace(fmt::format("erase set {} role {}",slot+1,hex(digest(who)).substr(0,8)));
        return true;
    }
    if(store){
        const bool good=validModels(value)&&file.write(value,s.source);
        if(good)s.slot=slot;
        s.ui.status=good?"已保存":"保存失败";
        trace(fmt::format("save set {} ok {} role {}",slot+1,good,hex(digest(who)).substr(0,8)));
        return good;
    }
    auto result=file.read(value,&s.source);
    if(result==Result::Broken||!validModels(value)){
        value={};s.ui.status="记录损坏";trace("bad record");return false;
    }
    const bool found=result==Result::Found;
    s.ui.status=found?"已读取":"无记录";
    trace(fmt::format("read set {} found {} role {}",slot+1,found,hex(digest(who)).substr(0,8)));
    return found;
}
static void setEvent(RCtx* c,u32 lobby){
    const u32 p=lobby+0xe8b8,q=p+0x13c4;
    if(purpose||rd8(c,p)!=14||rd8(c,p+6)!=5||rd8(c,p+9)!=1){
        s.prevDialog=-1;return;
    }
    const int action=rd8(c,q+2),row=rd8(c,q+3),page=rd8(c,q+4),dialog=rd8(c,q);
    if(action>1||action!=int(rd8(c,p+7))||row>=8||page>=5){
        s.prevDialog=-1;return;
    }
    const int slot=8*page+row;
    if(action==0&&dialog==2&&s.prevDialog==1&&s.prevSlot==slot){
        s.chosen=slot;trace(fmt::format("native applied {}",slot+1));
    }
    if(action==1&&dialog==0&&s.prevDialog==1&&s.prevSlot==slot&&rd8(c,q+0x40)==4&&
       rd8(c,q+12)==0&&s.bound&&!s.awaiting&&!s.blocked&&current(c,record(c,slot))){
        Kit k{};
        if(records(c,s.save,s.obj,k)&&s.ui.kit==k&&idle(c,s.obj)&&matched(c,s.obj)){
            trace(fmt::format("native registered {}",slot+1));
            s.slot=slot;
        }
    }
    s.prevSlot=slot;s.prevDialog=dialog;
}
