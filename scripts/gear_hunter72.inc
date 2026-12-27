/* MH4G JPN v1.2, Chinese update (text CRC abc3b6db).
 * The JPN sMhPad hook replaces, rather than chains into, MhPadUpdate.
 * Match hooks.cpp QolPadStep and BowAimStep after the guest has filled its pad.
 * No stock USA guest address or raw save data is used. */
typedef unsigned short H72Half;
typedef unsigned long long H72Time;
typedef struct {
    H72Time drawn;
    u32 hunter, target, last;
    int aim;
    u8 gathering, repeated, rest, aiming, released, ticks, chosen;
} H72;
_Static_assert(sizeof(H72) <= 0x40, "hunter state exceeds its own allocation");
extern H72 hunter72;
extern u32 gear_hunt_enemy_address, jpn_camera_target;
extern u8 gear_lock_on, h72_hold, h72_flex, h72_sharpen, h72_bow;
extern u32 h72_yaw, h72_locked;
extern H72Time h72_camera, h72_hand;
extern u32 gear_local_hunter(void *, int *);
extern u32 gear_call_game(void *, u32, const u32 *, H72Time);
extern H72Time gear_steady_now(void);
extern float h72_atan2(float, float);
static int h72heap(u32 p) { return (p & 0xf8000003u)==0x08000000u; }
static int h72data(u32 p) {
    return !(p&3) && ((p>=0x100000 && p<0x1100000) || h72heap(p)
           || (p>=0x14000000 && p<0x1c000000) || (p>=0x30000000 && p<0x38000000));
}
static u32 h72r(const u8 *m,u32 a) { return *(const u32 *)(m+a); }
static H72Half h72h(const u8 *m,u32 a) { return *(const H72Half *)(m+a); }
static float h72f(const u8 *m,u32 a) { return *(const float *)(m+a); }
static int h72gather(u32 a) {
    return a==0x4d || a==0x4e || (a>=0x51 && a<=0x54) || a==0x8f || a==0x90
           || (a>=0x94 && a<=0x96) || (a>=0xa7 && a<=0xac);
}
/* JPN b0654c takes four registers and the float at [sp]. The host helper
 * preserves registers. Reserve the guest stack argument and restore it too. */
static int h72neutral(void *ctx,u8 *m,u32 h,u32 rest) {
    u32 *sp=(u32 *)ctx+13, save=*sp;
    if (!h72heap(save-8) || save>0x10000000) return 0;
    u32 *word=(u32 *)(m+save-8), before=*word;
    u32 args[]={h,rest,4,0};
    *sp=save-8;
    *word=0;
    gear_call_game(ctx,0xb0654c,args,4);
    *sp=save;
    *word=before;
    return 1;
}
static void h72qol(void *ctx,u8 *m,u32 h,u32 st,u32 p) {
    H72 *s=&hunter72;
    const u32 mode=m[st+0x371], a=h72h(m,st+0x372);
    if (h72_hold) {
        const u32 held=h72h(m,p+0x30c);
        const int rest=!a || a==0x18, gathering=h72gather(a);
        if (s->repeated && (mode || (!rest && !gathering))) {
            s->gathering=s->repeated=0;
            h72neutral(ctx,m,h,s->rest);
            return;
        }
        s->repeated=0;
        if (!mode && (held&0x3fc) && (gathering || (rest && s->gathering))) {
            if (gathering) {
                s->gathering=1;
                s->rest=m[st+0x370];
            } else s->repeated=1;
            *(H72Half *)(m+p+0x310)|=held;
        } else s->gathering=0;
    } else s->gathering=s->repeated=0;
    const int flex=h72_flex && a==0x57, sharp=h72_sharpen && a==0x5a;
    if (mode || !(flex||sharp)) return;
    u32 held=h72r(m,p+0x8c), edge=h72r(m,p+0x94), stick=held&0xff0000;
    if (!(flex ? stick || (!(held&0x100) && (edge&0xf000)) : (edge&0x4000))) return;
    if (!h72heap(((u32 *)ctx)[13]-8) || ((u32 *)ctx)[13]>0x10000000) return;
    if (stick && h72heap(h72r(m,h+0xa29c))) gear_call_game(ctx,0xb25eac,&h,1);
    if (!h72neutral(ctx,m,h,m[st+0x370])) return;
    gear_call_game(ctx,0xb4fd90,&h,1);
    /* The JPN hunter update calls this pair at afd714 and afd720. */
    if (sharp && !gear_call_game(ctx,0xb013b0,&h,1)) gear_call_game(ctx,0xaf6538,&h,1);
}
static int h72draw(u32 a) { return a==0x569 || a==0x505; }
static int h72shot(u32 a) { return a==0x573 || a==0x56c || a==0x576; }
static void h72face(u8 *m,u32 hunter,int yaw) {
    *(H72Half *)(m+hunter+0xa350)=yaw;
    *(H72Half *)(m+hunter+0xd24)=yaw;
    *(H72Half *)(m+hunter+0xe5c)=yaw;
}
static void h72bow(u8 *m,u32 c,u32 h,u32 st,u32 held) {
    H72 *s=&hunter72;
    const u32 action=h72h(m,h+0x244);
    const H72Time now=gear_steady_now();
    if (s->last!=action) {
        if (action==0x565 && !h72draw(s->last) && !h72shot(s->last)) s->aiming=1;
        else if (action!=0x565 && !h72draw(action) && !h72shot(action)) s->aiming=0;
        const int new_draw=h72draw(action) && !h72draw(s->last);
        if (new_draw) s->drawn=now;
        if (new_draw || (!h72draw(action) && !h72shot(action))) {
            s->released=s->chosen=0;
            s->target=0;
            s->aim=-1;
        }
        s->ticks=h72shot(action) && !s->aiming ? 10 : 0;
        s->last=action;
    }
    if (s->aiming) return;
    u32 button=m[c+0x78]==1 ? 0x200 : 0x1000;
    int release=h72draw(action) && !s->released && !(held&button);
    if (release) s->released=1;
    if (s->ticks) --s->ticks;
    else if (!h72draw(action) || !s->released || (!release && (held&0xff0000))) return;
    const H72Time camera=__atomic_load_n(&h72_camera,__ATOMIC_RELAXED);
    const int look=camera && now-camera<300000000 ? (h72_yaw+0x8000)&0xffff : h72h(m,h+0xa350);
    const int manual=h72_hand && h72_hand+300000000>=s->drawn;
    /* 0xbe56f8: JP Target Cam remains selected without continuous follow.
     * A new HUD choice may precede the next update of the follow solver. */
    const u32 camera_ptr=h72r(m,0x01037c1c);
    const u32 selected=h72heap(camera_ptr) ? m[camera_ptr+0xed5] : jpn_camera_target;
    const u32 locked=__atomic_load_n(&gear_lock_on,__ATOMIC_RELAXED) ? h72_locked : 0;
    u32 enemies=h72r(m,0xf12214), table=h72r(m,0xf1a230), area=h72r(m,c+0xc90);
    float hx=h72f(m,st+0x10), hz=h72f(m,st+0x18);
    if (!h72heap(enemies) || !h72data(table) || !__builtin_isfinite(hx+hz)) return;
    float best=6000.f*6000.f;
    int best_yaw=-1, priority=0;
    u32 chosen=0, ordinal=0;
    for (u32 i=0;i<32;++i) {
        u32 unit=h72r(m,enemies+0x18+4*i);
        if (!h72heap(unit) || (s->chosen && unit!=s->target)) continue;
        u32 info=h72r(m,unit+0xe28);
        if (!h72heap(info)) continue;
        u32 row=h72r(m,table+4*m[info+0x1c0]);
        if (!h72data(row) || !h72data(row=h72r(m,row)) || !(h72r(m,row)&1)) continue;
        ++ordinal;
        u8 state=m[info+0x1ca];
        if (m[info+0x14c]!=area || state==11 || state==14 || (state==12 && m[info+0x1cb]==255)) continue;
        float dx=h72f(m,unit+0xd00)-hx, dz=h72f(m,unit+0xd08)-hz, dist=dx*dx+dz*dz;
        if (!(dist>=1 && dist<6000.f*6000.f)) continue;
        float units=h72_atan2(dx,dz)*65536.f/6.28318531f;
        int yaw=((int)(units+(units>=0 ? .5f : -.5f)))&65535;
        int off=(short)(yaw-look);
        if (off<0) off=-off;
        if (!s->chosen && manual && off>0x1000) continue;
        int rank=s->chosen || (selected<=2 && ordinal==selected) ? 3 : unit==locked ? 2 : off<=0x2000 ? 1 : 0;
        if (rank>priority || (rank && rank==priority && dist<best)) {
            priority=rank; chosen=unit; best_yaw=yaw; best=dist;
            if (rank==3) break;
        }
    }
    if (!s->chosen) {
        s->chosen=1;
        s->target=chosen;
        s->aim=!chosen && manual ? look : -1;
    }
    if (best_yaw>=0) h72face(m,h,best_yaw);
    else if (s->aim>=0) h72face(m,h,s->aim);
}
void mh4g_hunter_pad(void *ctx,u32 p,u32 held) {
    H72 *s=&hunter72;
    u8 *m=*(u8 **)((u8 *)ctx+0xf8);
    if (gear_hunt_enemy_address!=0xf12214 || !h72data(p)) return;
    const u32 c=h72r(m,0xf976b8);
    int weapon=-1;
    const u32 h=h72heap(c) && m[c+0x2b]==1 ? gear_local_hunter(ctx,&weapon) : 0;
    const u32 st=h72heap(h) ? h72r(m,h+0xe30) : 0;
    if (!h72heap(st) || m[st+0x33]!=m[c+0x2f]) {
        s->hunter=0;
        return;
    }
    if (s->hunter!=h) {
        s->gathering=s->repeated=0;
        s->last=s->ticks=s->aiming=s->released=s->chosen=0;
        s->hunter=h;
    }
    h72qol(ctx,m,h,st,p);
    if (h72_bow && weapon==10 && st==h+0xe38 && h72r(m,h+0xa29c)==h+0xa2a0) h72bow(m,c,h,st,held);
    else s->last=s->ticks=s->aiming=s->released=s->chosen=0;
}
