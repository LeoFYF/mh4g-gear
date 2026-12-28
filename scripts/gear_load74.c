/* Load diagnostics for the pinned ARM64 Android port. No game writes, no
 * allocation, no input capture. Each producer adds anonymous counters. The
 * JP game thread drains the counters on transitions and coarse intervals.
 * Interval totals count work ending there, possibly in parallel; they are
 * NOT additive wall time. Timing the gates is separate from timing pread.
 */
typedef unsigned long long U;
typedef unsigned int W;
typedef unsigned char B;
extern int *load74_errno(void);
extern int load74_clock(int, long *);
extern int load74_print(char *, unsigned long, const char *, ...);
extern long load74_write(int, const void *, unsigned long);
extern long load74_pread(int, void *, unsigned long, long, unsigned long);
extern const char *load74_time(void);
extern U load74_steady(void);
extern _Bool load74_show(void *);
extern void load74_poll(void);
extern void load74_check(B *);

#define GET(p) __atomic_load_n(&(p), __ATOMIC_RELAXED)
#define SET(p,v) __atomic_store_n(&(p), (v), __ATOMIC_RELAXED)
#define ADD(p,v) __atomic_fetch_add(&(p), (v), __ATOMIC_RELAXED)
#define DRAIN(p) __atomic_exchange_n(&(p), 0, __ATOMIC_RELAXED)

typedef struct { U count, us, longest; } Meter;
typedef struct { B *gate; U start, first; } Sample;
typedef struct {
    /* Read by multiple threads. Times are monotonic, in microseconds. */
    W screen;
    U epoch, last_game, last_show;
    Meter files, other, present, pipe, async_hd, sync_hd;
    U bytes, other_bytes, bad, extra;
    Meter deadline, model_tail, host_tail, schedule;
    U dropped, flags, blocked, blocked_at;
    /* Gate operations run on one scheduler thread. No addresses logged. */
    Sample gates[32];
    /* Game thread. */
    U last_emit, n_frames, max_gap, long_gaps, route, fast_until, changed_at;
    int origin, previous, hunter, ready, clear, stable, loading;
    /* SDL thread. */
    U checked, warned, foreground, show_seen, events[3];
} Stats;
extern Stats load74_data;
#define S load74_data
_Static_assert(__builtin_offsetof(Stats,screen)==0, "screen must be at offset zero");
_Static_assert(sizeof(Stats) <= 0xab0, "diagnostic state exceeds reserved bss");

static U now(void) {
    long t[2];
    if (load74_clock(1,t)) return 0;
    return (U)t[0]*1000000 + (U)t[1]/1000;
}
static U elapsed(U a, U b) { return a && b >= a ? b-a : 0; }
static U stamp(U at) {
    U first=GET(S.epoch);
    if(!first && __atomic_compare_exchange_n(&S.epoch,&first,at,0,0,0)) first=at;
    return elapsed(first,at)/1000;
}
static void add(Meter *m, U value) {
    ADD(m->count,1);
    ADD(m->us,value);
    U was=GET(m->longest);
    while (was<value && !__atomic_compare_exchange_n(&m->longest,&was,value,0,0,0)) {}
}
/* fd 2 is the runtime's existing line-buffered log.txt. A single bounded
 * write per line. No new files or channels. Don't retry or block on error. */
#define LINE(...) do { \
    char line[816]; int n=load74_print(line,sizeof line,__VA_ARGS__); \
    if (n>0 && (unsigned)n<sizeof line) (void)load74_write(2,line,(unsigned)n); \
} while (0)

static long read_time(int f, void *p, unsigned long n, long off, unsigned long cap, int other) {
    U start=now();
    long r=load74_pread(f,p,n,off,cap);
    int *e=load74_errno(), saved=*e;
    U dt=elapsed(start,now());
    if(other){ add(&S.other,dt); if(r>0) ADD(S.other_bytes,(U)r); }
    else { add(&S.files,dt); if(r>0) ADD(S.bytes,(U)r); }
    if(r<0) ADD(S.bad,1);
    *e=saved;
    return r;
}
long load74_read(int f,void *p,unsigned long n,long off,unsigned long cap) {
    return read_time(f,p,n,off,cap,0);
}
long load74_other(int f,void *p,unsigned long n,long off,unsigned long cap) {
    return read_time(f,p,n,off,cap,1);
}

/* services/fs/io.cpp StartIo. x23 = gate, x25 = kernel NowTicks.
 * Arm only for operations with a nonzero emulated delay. Preserve the
 * original schedule and its clock; tail-call the original C++ function. */
#ifndef LOAD74_TEST
/* Same third channel as the existing "one screen" diagnostic. Store
 * presence only. Keep x0..x3 and the indirect result in x8 intact. */
__attribute__((naked)) void load74_screen_entry(void) {
    __asm__("ldr w9,[x3,#32]\n adrp x10,load74_data\n add x10,x10,:lo12:load74_data\n"
            "cmp w9,#0\n cset w9,ge\n str w9,[x10]\n b load74_screen_orig\n");
}
__attribute__((naked)) void load74_schedule_entry(void) {
    __asm__("stp x29,x30,[sp,#-48]!\n mov x29,sp\n stp x0,x1,[sp,#16]\n"
            "str x2,[sp,#32]\n mov x0,x23\n sub x1,x1,x25\n bl load74_arm\n"
            "ldp x0,x1,[sp,#16]\n ldr x2,[sp,#32]\n ldp x29,x30,[sp],#48\n b load74_schedule\n");
}
#endif
void load74_arm(B *gate, U ticks) {
    U at=now();
    add(&S.schedule, ticks/268111856*1000000 + ticks%268111856*1000000/268111856);
    for(W i=0;i<32;i++){
        Sample *s=S.gates+i;
        if(!s->gate){
            s->start=at;
            s->first=gate[0x31] ? at : 0;  /* no outstanding file work */
            s->gate=gate;
            return;
        }
    }
    ADD(S.dropped,1);
}
static void mark(B *gate, int due) {
    for(W i=0;i<32;i++){
        Sample *s=S.gates+i;
        if(s->gate!=gate)continue;
        U at=now();
        if(due) add(&S.deadline,elapsed(s->start,at));
        if(gate[0x30] && gate[0x31]){
            /* If the clock arrived last, this is the interval after the
             * worker's completion was dispatched. Otherwise the host
             * (including the scheduler queue) arrived after the clock. */
            if(s->first) add(due ? &S.model_tail : &S.host_tail,elapsed(s->first,at));
            s->gate=0;
        }else s->first=at;
        return;
    }
}
void load74_due(B *gate) { mark(gate,1); load74_check(gate); }
void load74_done(B *gate) { mark(gate,0); load74_check(gate); }

/* The stock HD loader already measures read/decode with steady_clock.
 * Return that same end time without wrapping the decoder or looking at
 * any filename, encoded or decoded pixels. x22 holds the original t0. */
#ifndef LOAD74_TEST
__attribute__((naked)) void load74_hd_sync(void) {
    __asm__("mov x0,x22\n mov w1,#0\n b load74_hd_end\n");
}
__attribute__((naked)) void load74_hd_async(void) {
    __asm__("mov x0,x22\n mov w1,#1\n b load74_hd_end\n");
}
__attribute__((naked)) void load74_pipeline_entry(void) {
    __asm__("mov x6,x9\n b load74_pipeline\n");
}
#endif
U load74_hd_end(U start, int async) {
    U end=load74_steady();
    add(async ? &S.async_hd : &S.sync_hd,elapsed(start,end)/1000);
    return end;
}
typedef int (*Create)(void *,void *,W,const void *,const void *,void *);
int load74_pipeline(void *d,void *c,W n,const void *ci,const void *a,void *p,Create fn) {
    U t=now();
    int r=fn(d,c,n,ci,a,p);
    add(&S.pipe,elapsed(t,now()));
    return r;
}
_Bool load74_present(void *r) {
    U t=now();
    _Bool ok=load74_show(r);
    U end=now();
    if(ok)SET(S.last_show,end);
    add(&S.present,elapsed(t,end));
    return ok;
}
_Bool load74_extra(void *r) {
    _Bool ok=load74_show(r);
    if(ok) ADD(S.extra,1);
    return ok;
}

/* SDL loop. Measure menu/background as a union. Focus is context, not
 * a pause. Report loop activity even if the game callbacks have stopped. */
static const char *edge(const char *name,int index,int on) {
    const char *clock=load74_time();
    U at=now(), mask=GET(S.flags), bit=1u<<index;
    U next=on ? mask|bit : mask&~bit;
    U span=0;
    if(on && !(mask&bit))S.events[index]=at;
    if(!on && (mask&bit))span=elapsed(S.events[index],at);
    if(!(mask&3) && (next&3))SET(S.blocked_at,at);
    if((mask&3) && !(next&3)){
        ADD(S.blocked,elapsed(GET(S.blocked_at),at));
        SET(S.blocked_at,0);
    }
    SET(S.flags,next);
    if(index==1 || index==2) {
        if(!on && !(next&6)) { S.foreground=at; S.show_seen=0; S.warned=0; }
        if(on) S.foreground=0;
    }
    LINE("[load74] t=%llu event=%s span_ms=%llu mask=%llu\n",stamp(at),name,span/1000,next);
    return clock;
}
const char *load74_pause(void){return edge("menu_open",0,1);}
const char *load74_resume(void){return edge("menu_close",0,0);}
const char *load74_back(void){return edge("background",1,1);}
const char *load74_front(void){return edge("foreground",1,0);}
const char *load74_loss(void){return edge("focus_lost",2,1);}
const char *load74_gain(void){return edge("focus_gain",2,0);}
void load74_pulse(void) {
    load74_poll();
    U at=now();
    if(elapsed(S.checked,at)<250000 && S.checked)return;
    S.checked=at;
    U game=GET(S.last_game), show=GET(S.last_show), fg=S.foreground;
    if(!fg || (GET(S.flags)&7))return;
    if(!S.show_seen && game>=fg && show>=fg){
        S.show_seen=1;
        LINE("[load74] t=%llu event=return_both_seen after_ms=%llu\n",stamp(at),elapsed(fg,at)/1000);
    }
    U g=elapsed(game>fg?game:fg,at)/1000, p=elapsed(show>fg?show:fg,at)/1000;
    if(g<2000 && p<2000){S.warned=0;return;}
    if(!S.warned || elapsed(S.warned,at)>=5000000){
        S.warned=at;
        LINE("[load74] t=%llu event=gap game_ms=%llu present_ms=%llu\n",stamp(at),g,p);
    }
}

#define TRIPLE(m) DRAIN(m.count),DRAIN(m.us),DRAIN(m.longest)
static void emit(const char *name,U at) {
    U block=GET(S.blocked_at);
    LINE("[load74] t=%llu to=%s run=%llu win_ms=%llu mask=%llu paused_total_ms=%llu "
         "game=%llu gap_us=%llu over100=%llu show=%llu/%llu/%llu extra=%llu "
         "read=%llu/%llu/%llu bytes=%llu other=%llu/%llu/%llu other_bytes=%llu err=%llu "
         "plan=%llu/%llu/%llu due=%llu/%llu/%llu clock_last=%llu/%llu/%llu "
         "host_last=%llu/%llu/%llu miss=%llu hd=%llu/%llu/%llu hd_bg=%llu/%llu/%llu "
         "pipe=%llu/%llu/%llu\n",
         stamp(at),name,S.route,elapsed(S.last_emit ? S.last_emit : GET(S.epoch),at)/1000,GET(S.flags),
         (GET(S.blocked)+elapsed(block,at))/1000,S.n_frames,S.max_gap,S.long_gaps,
         TRIPLE(S.present),DRAIN(S.extra),TRIPLE(S.files),DRAIN(S.bytes),TRIPLE(S.other),
         DRAIN(S.other_bytes),DRAIN(S.bad),TRIPLE(S.schedule),TRIPLE(S.deadline),
         TRIPLE(S.model_tail),TRIPLE(S.host_tail),DRAIN(S.dropped),
         TRIPLE(S.sync_hd),TRIPLE(S.async_hd),TRIPLE(S.pipe));
    S.n_frames=S.max_gap=S.long_gaps=0;
    S.last_emit=at;
}
static void step(const char *name,U at){
    S.fast_until=at+20000000;
    emit(name,at);
}
void load74_scene(int place,int loading,int hunter,int clear,int panel,int mode,int hud,int end) {
    U at=now(), gap=elapsed(GET(S.last_game),at);
    SET(S.last_game,at);
    S.n_frames++;
    if(gap>S.max_gap)S.max_gap=gap;
    if(gap>=100000)S.long_gaps++;
    if(!S.last_emit){step("first_tick",at);return;}
    /* Scene changes can lag behind the screen channel by many seconds.
     * Start a new high-resolution window before that marker, without
     * inferring a button press or claiming the player can already move. */
    int visible=GET(S.screen)!=0;
    if(!S.origin || S.previous==visible)S.changed_at=0;
    else if(!S.changed_at)S.changed_at=at;
    else if(elapsed(S.changed_at,at)>=80000){
        S.previous=visible;
        S.changed_at=0;
        step(visible ? "screen_back" : "screen_hidden",at);
    }
    if(loading && !S.loading){
        S.loading=1;
        step("load_scene",at);
    }else if(!loading && (place==1 || place==2)){
        int entered=S.origin!=place;
        if(entered){
            S.origin=place; S.hunter=S.ready=S.clear=S.stable=0;
            S.previous=visible; S.changed_at=0;
            if(place==2){ S.route++;step("quest",at); }
            else step("town",at);
        } else if(S.loading)step("area_back",at);
        S.loading=0;
        if(place==2 && hunter && !S.hunter){S.hunter=1;step("hunter",at);}
        if(place==2 && end && !S.clear){S.clear=1;step("end_stage",at);}
        /* Hints only. Neither a scene nor a HUD flag proves that a button
         * was consumed or that a save prompt has already closed. */
        int ready=clear && (place==2 ? mode==1 && hud && hunter && !end : mode==2 && panel==2);
        if(!S.ready){
            if(!ready)S.stable=0;
            else if(++S.stable>=3){
                S.ready=1;
                if(place==2)step("quest_hud_hint",at);else step("town_panel_hint",at);
            }
        }
    }else if(!loading && place==0 && S.origin){
        S.origin=0; S.loading=0;
        step("front_or_arena",at);
    }
    if(elapsed(S.last_emit,at)>=(at<S.fast_until?1000000:15000000))emit("window",at);
}
