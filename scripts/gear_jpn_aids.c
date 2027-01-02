/* Gear 1.0.2's Android adapters for the MH4G 1.2 hunting and picture options. */
typedef unsigned int u32;
typedef unsigned char u8;
typedef void (*GuestFunction)(void *);
typedef void (*Hook)(void *, GuestFunction);

extern void gear_projection(void *, GuestFunction);
extern void gear_filter(void *, GuestFunction);
extern void gear_quest_playing(void *, GuestFunction);
extern void gear_pad_update(void *, GuestFunction);
extern void stock_projection(void *, u32 camera, u32 matrix);
extern void stock_hunt_frame(void *);
extern void stock_gather_before(void *);
extern void stock_gather_after(void *);
extern u32 gear_hunt_enemy_address, gear_render_set, gear_render_clear;
extern void gear_update_frame_timing(void *, GuestFunction);
extern u32 gear_sleep_address, gear_sleep_return_address;
extern float gear_fps_cap, gear_refresh_rate, jpn_last_refresh_rate;
extern u8 gear_dither, gear_stereo, gear_antialiasing;
extern u32 gear_skip_buttons, gear_host_triggers, jpn_pad_buttons;
extern float gear_skip_hold, gear_end_fraction;
extern double gear_end_since;
extern u8 gear_skip_offered, gear_end_requested, gear_end_cut;
extern void *gear_platform;
extern u8 jpn_roster_visible, jpn_overlay_saved, gear_bottom_touch, gear_bottom_pad;
extern _Bool gear_touch_bottom_wanted(void);
#ifdef GEAR_MENU_LOCALE
extern u8 gear_one_screen;
extern _Bool stock_touch_editing(void);
extern void jpn_lock_input(void *, u32, u32);
extern void mh4g_hunter_pad(void *, u32, u32);
#define LOCALE_CODE __attribute__((section(".text.gear_hud"), noinline))
#else
#define LOCALE_CODE
#endif

static u8 *memory(void *ctx) { return *(u8 **)((u8 *)ctx + 0xf8); }
static u32 r32(const u8 *m, u32 a) { return *(const u32 *)(m + a); }

LOCALE_CODE _Bool jpn_lobby_bottom_wanted(int display_mode) {
#ifdef GEAR_MENU_LOCALE
    extern void scene_world_bottom(int);
    scene_world_bottom(display_mode == 0 && gear_one_screen && !stock_touch_editing() &&
                       !__atomic_load_n(&jpn_roster_visible, __ATOMIC_ACQUIRE));
    if (display_mode == 1 || display_mode == 2 ||
        (display_mode == 0 && (!gear_one_screen || stock_touch_editing())))
        return 1;
#endif
    const _Bool roster_in_overlay = display_mode == 0 && /* DisplayOptions::Overlay */
        __atomic_load_n(&jpn_roster_visible, __ATOMIC_ACQUIRE);
    if (roster_in_overlay && !jpn_overlay_saved) {
        jpn_overlay_saved = 4 | gear_bottom_touch | (gear_bottom_pad << 1);
        gear_bottom_touch = gear_bottom_pad = 0;
    } else if (!roster_in_overlay && jpn_overlay_saved) {
        gear_bottom_touch = jpn_overlay_saved & 1;
        gear_bottom_pad = (jpn_overlay_saved >> 1) & 1;
        jpn_overlay_saved = 0;
    }
    return gear_touch_bottom_wanted();
}

static void vote_end(_Bool on) {
    void **vtable = *(void ***)gear_platform;
    void (*vote)(void *, _Bool) = (void (*)(void *, _Bool))vtable[18];
    vote(gear_platform, on);
}

static void clear_wait(void) {
    if (__atomic_exchange_n(&gear_end_requested, 0, __ATOMIC_RELAXED)) vote_end(0);
    __atomic_store_n(&gear_skip_offered, 0, __ATOMIC_RELAXED);
    float zero = 0;
    __atomic_store(&gear_end_fraction, &zero, __ATOMIC_RELAXED);
    gear_end_since = 0;
    gear_end_cut = 0;
}

/* The 1.2 guest calls its limiter just inside sMhMain::frame. Run the original
 * port's pacing ahead of that call through the existing per-frame entry. The
 * guest still measures its delta and owns the rest of the frame exactly once. */
static void timing_noop(void *ctx) { (void)ctx; }

void jpn_run_paced_frame(void *ctx, GuestFunction original) {
    u8 *m = memory(ctx);
    const u32 main = ((u32 *)ctx)[0];
    if (!main || main != r32(m, 0x01037bbc)) {
        original(ctx);
        return;
    }
    const float hz = gear_refresh_rate > 0 ? gear_refresh_rate : gear_fps_cap > 60 ? gear_fps_cap : 0;
    if (hz != jpn_last_refresh_rate && gear_platform) {
        void **vtable = *(void ***)gear_platform;
        void (*set_refresh)(void *, double) = (void (*)(void *, double))vtable[5];
        set_refresh(gear_platform, hz);
        jpn_last_refresh_rate = hz;
    }
    gear_sleep_address = 0x0010d934;
    gear_sleep_return_address = 0x0062d8c0;

    float *cap = (float *)(m + main + 0x30);
    const float native_cap = *cap;
    const _Bool native_limit = gear_fps_cap <= 0;
    gear_update_frame_timing(ctx, timing_noop);
    const float timed_cap = *cap;
    original(ctx);
    // At the game's own limit, keep the temporary pacing cap from becoming
    // the input to the next frame. Respect any cap the game changes itself.
    if (native_limit && *cap == timed_cap) *cap = native_cap;
}

void jpn_before_aids(void *ctx) {
    u8 *m = memory(ctx);
    const u32 render = r32(m, 0x01037c38);
    const u32 clear = gear_render_clear | (gear_dither ? 0 : 0x300000) |
                      (gear_stereo ? 0 : 0x40) | (gear_antialiasing ? 0 : 0x4400);
    if (render && (clear || gear_render_set)) {
        u32 *flags = (u32 *)(m + render + 0x6ba8);
        *flags = (*flags & ~clear) | gear_render_set;
    }
    if (gear_hunt_enemy_address == 0x00f12214) stock_gather_before(ctx);
}

void jpn_after_aids(void *ctx) {
    /* v24-v26 support the frame entry, but lack the hunting address table. */
    if (gear_hunt_enemy_address == 0x00f12214) {
        stock_gather_after(ctx);
        stock_hunt_frame(ctx);
    }
    if (__atomic_load_n(&gear_skip_offered, __ATOMIC_RELAXED)) {
        const u8 *m = memory(ctx);
        const u32 control = r32(m, 0x00f976b8);
        if (!control || m[control + 0x2b] != 1) clear_wait();
    }
}

static LOCALE_CODE void jpn_projection(void *ctx, GuestFunction original) {
    const u32 matrix = ((u32 *)ctx)[0], camera = ((u32 *)ctx)[1];
    original(ctx);
#ifdef GEAR_MENU_LOCALE
    /* Only the verified 1.0.2.5 host exports these settings and libm stubs.
     * Japan's uMhCamera always renders 400x240, even with wide_render enabled.
     * Correct the 3D projection rather than scaling input rectangles or HUD. */
    extern float gear_top_aspect __attribute__((weak));
    extern float gear_vertical_fov __attribute__((weak));
    extern float gear_fov_atanf(float) __attribute__((weak));
    extern float gear_fov_tanf(float) __attribute__((weak));
    if (gear_one_screen && &gear_top_aspect && &gear_vertical_fov && matrix &&
        !(matrix & 3) && matrix <= 0xffffffc0u) {
        float *m = (float *)(memory(ctx) + matrix);
        if (m[15] == 0.f && m[0] > 0.f && m[5] > 0.f) {
            const float aspect = gear_top_aspect;
            if (aspect >= 1.f && aspect <= 4.f && aspect != 400.f / 240.f)
                m[0] *= (400.f / 240.f) / aspect;
            /* Match the host slider: multiply the vertical angle, preserving
             * the off-centre frustum. The disabled/1x cases are exact no-ops. */
            const float fov = gear_vertical_fov;
            if (fov >= .5f && fov <= 2.f && fov != 1.f &&
                gear_fov_atanf && gear_fov_tanf) {
                const float half = gear_fov_atanf(1.f / m[5]);
                const float wanted = half * fov;
                const float limited = wanted < .025f ? .025f : wanted > 1.5f ? 1.5f : wanted;
                const float k = gear_fov_tanf(half) / gear_fov_tanf(limited);
                m[0] *= k;
                m[5] *= k;
            }
        }
    }
#endif
    /* Hit numbers must see precisely the same matrix as the hunter. */
    stock_projection(ctx, camera, matrix);
}

static LOCALE_CODE void jpn_pad(void *ctx, GuestFunction original) {
    const u32 pad = ((u32 *)ctx)[0];
    original(ctx);
    jpn_pad_buttons = r32(memory(ctx), pad + 0x8c);
#ifdef GEAR_MENU_LOCALE
    mh4g_hunter_pad(ctx, pad, jpn_pad_buttons |
            __atomic_load_n(&gear_host_triggers, __ATOMIC_RELAXED));
    jpn_lock_input(ctx, pad, jpn_pad_buttons |
            __atomic_load_n(&gear_host_triggers, __ATOMIC_RELAXED));
#endif
}

/* Match 4U's hold timer and vote mechanism. The stock QuestPlaying checks
 * whether the local request has everyone's agreement before setting the timer. */
static void jpn_wait(void *ctx, GuestFunction original) {
    const u32 quest = ((u32 *)ctx)[0], state = ((u32 *)ctx)[1];
    const u8 *m = memory(ctx);
    const u32 buttons = gear_skip_buttons;
    const int offered = buttons && m[state + 0x24] == 1 && r32(m, quest + 0x48) == 0 &&
                        (int)r32(m, quest + 0x3c) > 0;
    if (!offered) {
        clear_wait();
        gear_quest_playing(ctx, original);
        return;
    }
    __atomic_store_n(&gear_skip_offered, 1, __ATOMIC_RELAXED);
    const int requested = __atomic_load_n(&gear_end_requested, __ATOMIC_RELAXED);
    float fraction = requested ? 1 : 0;
    if (!requested && ((jpn_pad_buttons | __atomic_load_n(&gear_host_triggers, __ATOMIC_RELAXED)) & buttons) == buttons) {
        void **vtable = *(void ***)gear_platform;
        double (*seconds)(void *) = (double (*)(void *))vtable[7];
        const double now = seconds(gear_platform);
        if (gear_end_since == 0) gear_end_since = now;
        fraction = (float)((now - gear_end_since) / gear_skip_hold);
        if (fraction >= 1) {
            fraction = 1;
            __atomic_store_n(&gear_end_requested, 1, __ATOMIC_RELAXED);
            vote_end(1);
        }
    } else {
        gear_end_since = 0;
    }
    __atomic_store(&gear_end_fraction, &fraction, __ATOMIC_RELAXED);
    gear_quest_playing(ctx, original);
}

Hook jpn_select_aid(u32 pc, Hook original) {
    switch (pc) {
    case 0x00c2b2d0: return original == gear_projection ? jpn_projection : (Hook)0;
    case 0x00645664: return original == gear_quest_playing ? jpn_wait : (Hook)0;
    case 0x0067e264: return original == gear_pad_update ? jpn_pad : (Hook)0;
    case 0x003a4270:
    case 0x002ce3c8: return original == gear_filter ? original : (Hook)0;
    default: return (Hook)0;
    }
}
