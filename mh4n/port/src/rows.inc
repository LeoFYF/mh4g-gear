static bool letters(RCtx*c,Restore&t,u32 label,std::initializer_list<u32> codes,const u32* slots=nullptr){
    if(!valid(label))return false;
    u32 node=rd32(c,label+20);
    if(!valid(node))return false;
    u32 g=rd32(c,node+32);int n=0;
    for(auto v:codes){
        v=boxGlyph(v);
        if(!valid(g)||rd8(c,g+16)!=0)return false;
        u32 d=rd32(c,g+8);
        if(!valid(d)||!(rd32(c,d+4)&0x80000000u))return false;
        if(slots)t.set(d+0x58,slots[n]|(rd32(c,d+0x58)&255u));
        t.set(d+4,0x80000000u|(v>>12));
        t.number(d+0x30,(v&63)/64.f);t.number(d+0x34,((v>>6)&63)/64.f);

        u32 next=rd32(c,g+20);
        ++n;
        if(n==int(codes.size()))t.set(g+20,0);
        g=next;
    }
    return true;
}
static void subRows(RCtx*c,RFunc fn,u32 o,Restore&clean){
    u32 frame=rd32(c,o+8),idle=o+0x50;
    if(!valid(frame)||rd32(c,frame)!=0x48bcc909||rd32(c,idle)!=0xd712b7ad||(rd32(c,idle+0x44)&0x400))return;
    u32 list=findNode(c,frame,0x85b265d7),cursor=findNode(c,frame,0x421e9757),txt=findNode(c,frame,0xa8583c7b);
    if(!list||!cursor||!txt)return;
    u32 bg=findNode(c,rd32(c,list+32),0x2c31c5b9);
    u32 label=findNode(c,rd32(c,txt+32),0x4db87c5c),label2=findNode(c,rd32(c,txt+32),0x3abf4cca);
    if(!bg||!label||!label2)return;
    u32 slots[12];int count=0;
    for(u32 group=rd32(c,idle+8);valid(group)&&count<12;group=rd32(c,group+20)){
        if(rd8(c,group+16)!=1)break;
        for(u32 n=rd32(c,group+32);valid(n)&&count<12;n=rd32(c,n+20)){
            u32 d=rd32(c,n+8);if(!valid(d)||rd8(c,n+16))return;
            slots[count++]=rd32(c,d+0x58)&~255u;
        }
    }
    if(count!=12)return;
    clean.set(o+0x44,rd32(c,o+0x44)&~0x100u);
    {
        Restore tmp{c,{}};
        if(!letters(c,tmp,label,{0x2c6a,0x4275,0x133b,0x768,0xdc3,0x3f3e},slots)||
           !letters(c,tmp,label2,{0x40a1,0x4d55,0x133b,0x768,0xdc3,0x3f3e},slots+6))return;
        tmp.set(list+32,bg);tmp.set(txt+32,label);
        if(ext<4)tmp.set(list+20,txt);
        tmp.set(o+0x40,rd32(c,o+0x40));
        auto saved=*c;duplicate=true;fn(c);duplicate=false;*c=saved;
    }
    if(ext>=4)clean.set(list+20,txt);
}
static void setHelp(RCtx*c,Restore&t,u32 o){
    u32 label=findNode(c,rd32(c,o+8),0xf733d562);
    if(!label)return;
    t.set(o+0x44,rd32(c,o+0x44)&~0x100u);
    int mode=purpose?purpose:ext-3;
    int i=purpose?selected(c):-1;
    int dialog=purpose?rd8(c,bindings.menu+0x13c4):0;
    if(dialog==2){
        if(bindings.result==1)letters(c,t,label,{0x2c6a,0x4275,0x16df,0x6ef});
        else if(bindings.result==2)letters(c,t,label,{0x40a1,0x4d55,0x16df,0x6ef});
        else letters(c,t,label,{0xd9c,0x43f0,0x14e});
    }else if(dialog==1){
        if(mode==1)letters(c,t,label,{0x2c6a,0x4275,0x133b,0x768,0x1d40});
        else letters(c,t,label,{0x40a1,0x4d55,0x133b,0x768,0x1d40});
    }else if(purpose&&i>=0&&!eligible(i)){
        if(mode==2)letters(c,t,label,{0x1abe,0x133b,0x768,0x4275,0x1419});
        else if(!bindings.occupied[i])letters(c,t,label,{0x30b9,0x1f79});
        else if(!bindings.match[i])letters(c,t,label,{0x3f3e,0xd71,0x24b,0x3168});
        else letters(c,t,label,{0x42bd,0x593,0x429b,0x30be});
    }else if(mode==1)letters(c,t,label,{0x2c6a,0x4275,0x133b,0x768,0xdc3,0x3f3e});
    else letters(c,t,label,{0x40a1,0x4d55,0x133b,0x768,0xdc3,0x3f3e});
}
