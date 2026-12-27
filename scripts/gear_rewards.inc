/* Only for the pinned 1.0.2.5 host's JPN 1.2 frame. See verify_jp.py for the
 * independently checked guest call sites. No US address translation here. */
extern u8 reward_no_limit, reward_send_all;
extern u32 gear_hunt_enemy_address;
extern u32 gear_call_game(void *, u32, const u32 *, unsigned long long);
extern void jpn_run_paced_frame(void *, void (*)(void *));
typedef struct {
    u32 held_screen, held_ticks, sent_screen, sent_list;
} JpnRewardState;
extern JpnRewardState reward_state;
_Static_assert(sizeof(JpnRewardState) <= 96, "reward state exceeds its reserved slot");

static int rw_heap(u32 p, u32 size) {
    return (p & 0xf8000003u) == 0x08000000u && p <= 0x10000000u - size;
}
static u32 rw_get(const u8 *m, u32 p) {
    return *(const u32 *)(m + p);
}
static u32 rw_screen(const u8 *m) {
    const u32 p = rw_get(m, 0x00ed36a8);
    /* The constructor at 0xabb93c installs this vtable before initializing state. */
    return rw_heap(p, 0x1f30) && rw_get(m, p) == 0x00e4b010 ? p : 0;
}
static u32 rw_call(void *ctx, u32 addr, u32 n, u32 a, u32 b, u32 c, u32 d) {
    const u32 args[] = {a, b, c, d};
    return gear_call_game(ctx, addr, args, n);
}

static void rw_send(void *ctx, u8 *m, u32 screen) {
    JpnRewardState *s = &reward_state;
    const u32 phase = screen ? m[screen+4] : 0;
    if (!reward_send_all || phase < 1 || phase > 4 || m[screen+5] != 3) {
        s->sent_screen = s->sent_list = 0;
        return;
    }
    if (s->sent_screen == screen && s->sent_list == phase) return;
    const u32 box = rw_get(m, 0x00fb02a8), holder = rw_get(m, 0x00f9fb1c);
    const u32 player = rw_get(m, 0x00f98f08);
    u32 *regs = (u32 *)ctx;
    const u32 sp = regs[13];
    if (!rw_heap(box, 0x1b8) || !rw_heap(holder, 0xdd4a) ||
        sp < 0x08000200u || sp > 0x10000000u || (sp & 3)) return;
    if (phase != 4 && (!player || !rw_call(ctx, 0x00ae08bc, 1, player, 0, 0, 0))) return;
    s->sent_screen = screen;
    s->sent_list = phase;

    const u32 base = phase == 1 ? screen + 0x4a : phase == 2 ? screen + 0x10a :
                     phase == 3 ? holder + 0xdade : holder + 0xdb7e;
    const u32 count = phase < 3 ? 48 : phase == 3 ? 8 : 32;
    const u32 out = (sp - 0x200) & ~7u;
    regs[13] = out;
    int played = 0;
    for (u32 i = 0; i < count; ++i) {
        const u32 slot = base + i*4;
        unsigned short *item = (unsigned short *)(m + slot);
        const u32 id = item[0];
        if (!id || (short)item[1] <= 0) continue;
        /* JPN 0xab68bc / 0xab68d8 and both Palico steps. */
        const u32 room = rw_call(ctx, 0x00c02ce8, 2, box, box + 0x58, 0, 0);
        const u32 fits = rw_call(ctx, 0x00c0570c, 4, box, id, box + 0x1b6, room);
        if (m[0x00ee2c04 + id*20 + 2] & 0x10) {
            rw_call(ctx, 0x00aa8b40, 2, screen, slot, 0, 0);
        } else {
            if (!fits) continue;
            if (phase != 3) rw_call(ctx, 0x00aa1ae0, 2, screen, id, 0, 0);
            const u32 left = rw_call(ctx, 0x00c03d28, 4, box, id, item[1], out);
            if (!left) item[0] = 0;
            item[1] = (unsigned short)left;
        }
        played = 1;
    }
    regs[13] = sp;
    const u32 audio = rw_get(m, 0x00fad88c);
    if (played && audio) rw_call(ctx, 0x0030d544, 2, audio, 0x1f, 0, 0);
    int empty = 1;
    if (phase < 3)
        empty = rw_call(ctx, 0x00a9da28, 2, screen, phase - 1, 0, 0) != 0;
    else
        for (u32 i = 0; i < count; ++i)
            if (*(const unsigned short *)(m + base + i*4)) { empty = 0; break; }
    if (empty) {
        m[screen+5] = 1;
        m[screen+6] = 2;
        s->sent_screen = s->sent_list = 0;
    }
    m[screen+9] = 1;
}

void mh4g_reward_frame(void *ctx, void (*original)(void *)) {
    JpnRewardState *s = &reward_state;
    /* The registration already checks title and text CRC. Older partial profiles
       without the hunting address table keep their original frame unchanged. */
    if (gear_hunt_enemy_address != 0x00f12214 || (!reward_no_limit && !reward_send_all)) {
        s->held_screen = s->sent_screen = 0;
        jpn_run_paced_frame(ctx, original);
        return;
    }
    u8 *m = *(u8 **)((u8 *)ctx + 0xf8);
    const u32 p = reward_no_limit ? rw_screen(m) : 0;
    const u32 phase = p ? m[p+4] : 0;
    u32 left = 0, part = 0;
    if (phase == 1 || phase == 2) {
        const u32 now = rw_get(m, p+0x14);
        if ((int)now > 0) {
            left = s->held_screen == p && now <= s->held_ticks ? s->held_ticks :
                   now >= 90 ? now - now%60 - 30 : now;
            if (now != left) *(u32 *)(m+p+0x14) = left;
            part = rw_get(m, p+0x18);
        }
    }
    s->held_screen = 0;
    jpn_run_paced_frame(ctx, original);
    const u32 next = rw_screen(m);
    if (left && next == p && m[p+4] == phase && (int)rw_get(m,p+0x14) <= (int)left) {
        *(u32 *)(m+p+0x14) = left;
        *(u32 *)(m+p+0x18) = part;
        s->held_screen = p;
        s->held_ticks = left;
    }
    rw_send(ctx, m, next);
}