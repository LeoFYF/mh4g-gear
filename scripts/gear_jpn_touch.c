/* Native touch adapters for the Gear host and the verified Japanese update. */
typedef unsigned int u32;
typedef unsigned short u16;
typedef unsigned char u8;
typedef unsigned long long u64;

typedef struct { float x, y, w, h; } Rect;
typedef struct { float scale, x, y; } Move;
typedef struct {
    u64 id;
    int kind, control, part;
    float x, y, down_x, down_y;
    u64 down_at;
    float swipe_x, swipe_y;
    u8 moved, done;
} Finger;
typedef struct {
    u32 type, reserved;
    u64 timestamp, touch_id, finger_id;
    float x, y;
} TouchEvent;
typedef struct {
    int shown, seen;
    float rect[4], offset[2], scale, anchor[2];
    int hidden;
} HudPart;
typedef struct {
    int place, town_panel, menu, front_end, weapon, drawn, action, ranged, bow_type, item_bar_shown;
    float item_bar[4];
    int top_width, items_slot, items_wide, touch_items_slot, touch_items_wide;
    u32 frame;
    HudPart hud[7];
} GameState;
typedef struct {
    Move drawn[5], visible[5];
    u32 item_info_open;
    int tap_x, tap_y;
    u8 item_bar_drawn, navigation_drawn, tap_pending;
    u8 town_from_subpanel, town_busy_stale, item_bar_seen, item_ammo_drawn;
    u8 map_drawn, map_seen, lock_held;
    u8 quick_slots_drawn, world_overlay;  /* formerly padding, SDL thread only */
    u32 quick_panels;
    u8 skip_held, scene, r3_request, world_down;
    u32 world_start, scene_frame;
} TouchState;

_Static_assert(sizeof(TouchState) <= 0xa0, "the Gear ELF reserves 160 bytes for touch state");
_Static_assert(__builtin_offsetof(Finger, moved) == 56, "Gear finger ABI");
_Static_assert(__builtin_offsetof(TouchEvent, finger_id) == 24, "SDL touch event ABI");
_Static_assert(__builtin_offsetof(GameState, item_bar) == 40, "Gear game state ABI");
_Static_assert(__builtin_offsetof(GameState, items_slot) == 60, "Gear shortcut panel ABI");
_Static_assert(__builtin_offsetof(GameState, frame) == 76, "Gear game state frame ABI");
_Static_assert(__builtin_offsetof(GameState, hud[6]) == 368 && sizeof(GameState) == 416,
               "Gear game HUD ABI");

extern TouchState jpn_touch_data;
extern GameState gear_game_state;
extern u8 game_state_mutex, gear_one_screen, gear_item_open_asked;
extern u32 layout_manager_address;
extern int gear_item_steps;
extern u64 gear_item_steps_at;
extern Rect gear_top_rect;

extern void gear_lock_mutex(void *);
extern void gear_unlock_mutex(void *);
extern u64 gear_steady_now(void);
extern u64 gear_ticks_ns(void);
extern u32 gear_local_hunter(void *, int *);
extern u32 gear_call_game(void *, u32, const u32 *, u64);
extern _Bool gear_apply_move(void *, u32, u32, const Move *);
extern _Bool gear_touch_event(const TouchEvent *, const void *);
extern Finger *gear_find_finger(u64);
extern int gear_town_touch(int *, int *);

#ifdef GEAR_MENU_LOCALE
#define LOCALE_CODE __attribute__((section(".text.gear_hud"), noinline))
#else
#define LOCALE_CODE
#endif
static int japanese(void) { return layout_manager_address == 0x01037ea0; }
static int heap(u32 p) { return (p & 0xf8000003u) == 0x08000000u; }
static u8 *memory(void *ctx) { return *(u8 **)((u8 *)ctx + 0xf8); }
static u32 read32(const u8 *m, u32 a) { return *(const u32 *)(m + a); }
static u16 read16(const u8 *m, u32 a) { return *(const u16 *)(m + a); }
static u32 call(void *ctx, u32 address, u32 a, u32 b, u32 c, u64 count) {
    const u32 args[] = {a, b, c};
    return gear_call_game(ctx, address, args, count);
}

#ifdef GEAR_MENU_LOCALE
extern _Bool mh4g_screen_touch(const TouchEvent *);
extern u32 jpn_camera_target, gear_target_button, gear_hunt_enemy_address;
extern u8 gear_lock_on;

__attribute__((section(".text.gear_hud"), noinline))
static int data_pointer(u32 p) {
    return (p & 3) == 0 && ((p >= 0x00100000 && p < 0x01100000) || heap(p) ||
           (p >= 0x14000000 && p < 0x1c000000) || (p >= 0x30000000 && p < 0x38000000));
}

#include "gear_jpn_buttons.inc"
#include "gear_jpn_scene72.inc"
#ifdef GEAR_LOAD74
#include "dial_game.inc"
#endif

__attribute__((section(".text.gear_hud")))
void jpn_lock_input(void *ctx, u32 pad, u32 buttons) {
    const u8 *m = memory(ctx);
    const int held = (buttons & gear_target_button) != 0;
    const int r3 = __atomic_exchange_n(&jpn_touch_data.r3_request, 0, __ATOMIC_ACQUIRE);
    const int pressed = (held && !jpn_touch_data.lock_held) || (r3 && scene_current() == 2);
    jpn_touch_data.lock_held = held;
    const int target = jpn_three_buttons(ctx, pad, buttons, pressed);
    if (!__atomic_load_n(&gear_lock_on, __ATOMIC_RELAXED) || gear_hunt_enemy_address != 0xf12214) {
        jpn_camera_target = 0;
        return;
    }
    /* The JP HUD can already have a selection when follow is switched
     * on. Keep the edge prediction below until the HUD consumes +0x27e.
     * A tap on the native panel also updates camera+0xed5. */
    const u32 camera = read32(m, 0x01037c1c);
    u32 selected = 0;
    if (!target) {
        if (m[0x01062ed4 + 0x27e] || !heap(camera)) return;
        selected = m[camera + 0xed5];
        if (!selected || selected > 2) {
            jpn_camera_target = 0;
            return;
        }
    }
    const u32 enemies = read32(m, 0xf12214), table = read32(m, 0xf1a230), control = read32(m, 0xf976b8);
    if (!heap(enemies) || !data_pointer(table) || !heap(control)) return;
    const u32 area = read32(m, control + 0xc90);
    u32 ordinal = 0;
    for (u32 i = 0; i < 32; ++i) {
        const u32 monster = read32(m, enemies + 0x18 + 4 * i);
        const u32 info = heap(monster) ? read32(m, monster + 0xe28) : 0;
        if (!heap(info)) continue;
        const u32 entry = read32(m, table + 4 * m[info + 0x1c0]);
        const u32 row = data_pointer(entry) ? read32(m, entry) : 0;
        if (!data_pointer(row) || !(read32(m, row) & 1)) continue;
        ++ordinal;
        const u8 state = m[info + 0x1ca];
        const int dead = state == 0xb || state == 0xe || (state == 0xc && m[info + 0x1cb] == 0xff);
        const int match = target ? ordinal > jpn_camera_target : ordinal == selected;
        if (match && m[info + 0x14c] == area && !dead) {
            jpn_camera_target = ordinal;
            return;
        }
    }
    jpn_camera_target = 0;  // (the stock solver chooses the nearest one)
}
/* The editor writes hud_items through the stock options parser. The Japanese
 * layout callback uses the same values for the art, the editor box and swipes. */
extern float gear_item_hud_dx, gear_item_hud_dy, gear_item_hud_size, gear_hud_size;
extern u8 gear_item_hud_hidden;
extern float gear_map_hud_dx, gear_map_hud_dy, gear_map_hud_size;
extern u8 gear_map_hud_hidden;
extern const u32 gear_map_area[], gear_map_whole[], gear_map_icons[];
extern const u32 gear_map_area_count, gear_map_whole_count, gear_map_icons_count;
extern const u8 gear_map_presence[];

__attribute__((section(".text.gear_hud"), noinline))
static int contains(u32 hash, const u32 *values, u32 count) {
    u32 first = 0, last = count;
    while (first < last) {
        const u32 middle = first + (last - first) / 2;
        if (values[middle] < hash) first = middle + 1;
        else last = middle;
    }
    return first < count && values[first] == hash;
}

#ifdef GEAR_LOAD74
extern float gear_top_aspect;
extern void one_object(void *, u32, u32, u32, u32);

/* JP 1.2 uses a 400 x 240 top target even with wide_render set. The 3D
 * projection is handled separately. Never enlarge the original UI beyond
 * its canvas, or apply the change to the physical lower screen. */
static LOCALE_CODE float menu78_width(void) {
    const float a = gear_top_aspect;
    return gear_one_screen && japanese() && a > 400.f / 240.f && a <= 4.f
        ? (400.f / 240.f) / a : 1.f;
}

enum { UI78_AUTO, UI78_LEFT, UI78_RIGHT, UI78_CENTRE, UI78_EDITABLE };
static LOCALE_CODE int menu78_hud(u32 h) {
    /* HUD_OBJECTS and HUD_GROUPS in hooks.cpp. A unit is a group, not an
     * individual sprite: stamina fills, weapons and party markers stay aligned. */
    static const u32 ids[] = {
        0x2e7fa61d,0xd07f4aa2,0x8293d551,0xbd56507d,0xff5a1702,0xb2da1296,0x138be89e,
        0x8ac1ccc4,0xfdc6fc52,0x64cfade8,0x13c89d7e,0x4639c2c3,0x60497133,0x174e41a5,
        0x892ad406,
        0x8d5c9685,0x74edbe16,0x836f2760,0x33733fb2,0x7f2f0061,0xed4909b6,0x9a4e3920,
        0x363b1363,0x60e2cd34,0xaf07386b,0x506257b6,0x4c5c38e3,0xfbc91cf3,0x81f165c8,0xffc7e011,
        0xee8ca3bf,0x4273292c, /* ui204_virus, ui222_point */
        0xd2cb6311,0xa5cc5387,0x3cc5023d,0x4bc232ab,0xd5a6a708,0x7b56fb37 /* ui005 talk/chat */
    };
    static const u32 centred[] = {
        0x8878d042,0xa8c69976,0x07e3ccfc,0x107c81aa, /* grab, fish, mount, stamp */
        0xa4d1419a,0x3ad85dab,0xf87f1b04,0x4ddf6d3d, /* ui220 yes/no */
        0x3f740df5,0xf6725d35,0x39f1c4c4,0x81756da3  /* ui221 yes/no */
    };
    for (u32 i=0; i<sizeof(ids)/sizeof(ids[0]); ++i) if (h==ids[i]) return UI78_LEFT;
    for (u32 i=0; i<sizeof(centred)/sizeof(centred[0]); ++i) if (h==centred[i]) return UI78_CENTRE;
    if (h==0x42a3e03d) return UI78_RIGHT; /* target */
    if (h==0x1833e2c8 || h==0x3c598c15 || h==0x18afcc8c || h==0xd329c787 || h==0x68dbff2a)
        return UI78_EDITABLE;
    if ((gear_map_presence[(h & 0xffff) >> 3] & (1u << (h & 7))) &&
        (contains(h,gear_map_area,gear_map_area_count) ||
         contains(h,gear_map_whole,gear_map_whole_count) ||
         contains(h,gear_map_icons,gear_map_icons_count))) return UI78_EDITABLE;
    return UI78_AUTO;
}

static LOCALE_CODE void copy78_layout(void *ctx,u32 object,u32 draw,u32 constants,
                                     float k,float anchor,const Move *editor) {
    u8 *m = memory(ctx);
    /* Restore a previous group's private constants via OneScreen's original
     * no-placement path. This never writes the screen selector in cDraw. */
    one_object(ctx,object,draw,constants,7);
    const u32 block = read32(m,draw+0x824);
    const u32 shader = read32(m,draw+8);
    const u32 layout = shader ? read32(m,shader+0x614) : 0;
    if (!block || (block&3) || block>0xffffff80u || !layout || read16(m,layout+0x14)<32) {
        one_object(ctx,object,draw,constants,0);
        if (editor && editor->scale!=1.f) gear_apply_move(ctx,object,draw,editor);
        return;
    }
    /* sLayout's 3DS projection is rotated. Width is row 1 of the second
     * matrix, including its translation. Let OneScreen copy and cache this
     * projection with the ORIGINAL authored scale/offset, then restore the
     * source before returning. No accumulating rescale across groups. */
    float *row = (float *)(m+block)+17;
    float saved[4];
    for (int i=0;i<4;++i) { saved[i]=row[4*i]; row[4*i]=saved[i]*k; }
    if (!editor) one_object(ctx,object,draw,constants,0);
    if (editor || read32(m,draw+0x824)==block) {
        /* The native copy cache keys on scale/tx/ty. Include the anchor
         * correction in tx to keep left, right and centred copies distinct. */
        Move move=editor ? *editor : (Move){1.f,0.f,0.f};
        move.x+=(1.f/k-1.f)*anchor;
        gear_apply_move(ctx,object,draw,&move);
    }
    for (int i=0;i<4;++i) row[4*i]=saved[i];
}

LOCALE_CODE void jpn_layout78(void *ctx, u32 object, u32 draw, u32 constants, u32 screen) {
    const float k=screen ? 1.f : menu78_width();
    const int kind=k==1.f ? UI78_AUTO : menu78_hud(read32(memory(ctx),object));
    if (k==1.f || kind==UI78_EDITABLE ||
        (kind==UI78_AUTO && gear_game_state.place>0 && gear_game_state.menu!=1 &&
         !jpn_touch_data.navigation_drawn)) {
        one_object(ctx,object,draw,constants,screen);
        return;
    }
    const float anchor=kind==UI78_LEFT ? -200.f : kind==UI78_RIGHT ? 200.f : 0.f;
    copy78_layout(ctx,object,draw,constants,k,anchor,(const Move*)0);
}
#else
static float menu78_width(void) { return 1.f; }
#endif

__attribute__((section(".text.gear_hud")))
void jpn_move_hud(void *ctx, u32 object, u32 draw, u32 constants, u32 screen) {
    if (screen != 0) return;
    u8 *m = memory(ctx);
    const u32 hash = read32(m, object);
    int map = 0;
    switch (hash) {
    case 0x1833e2c8: /* selection pane */
    case 0x3c598c15: /* item name */
    case 0xd329c787: /* count */
    case 0x18afcc8c: /* bow coating */
    case 0x68dbff2a: /* bowgun ammo */
        break;
    default:
        if (gear_game_state.place != 2 ||
            !(gear_map_presence[(hash & 0xFFFF) >> 3] & (1u << (hash & 7)))) return;
        if (contains(hash, gear_map_whole, gear_map_whole_count)) map = 2;
        else if (contains(hash, gear_map_area, gear_map_area_count)) map = 1;
        else if (contains(hash, gear_map_icons, gear_map_icons_count)) map = 3;
        else return;
        if (map < 3 && map > jpn_touch_data.map_drawn) jpn_touch_data.map_drawn = map;
    }
    float *position = (float *)(m + constants);
    const float dx = map ? gear_map_hud_dx : gear_item_hud_dx;
    const float dy = map ? gear_map_hud_dy : gear_item_hud_dy;
    position[0] -= dx;
    position[1] -= dy;
    if (map ? gear_map_hud_hidden : gear_item_hud_hidden) {
        position[1] += 2000.0f;
        return;
    }
    const float scale = gear_hud_size * (map ? gear_map_hud_size : gear_item_hud_size);
    const float k = menu78_width();
    if (scale != 1.0f || k != 1.f) {
        const Move move = {scale, (1.0f - scale) * (200.0f + dx),
                          (1.0f - scale) * ((map ? -120.0f : 120.0f) + dy)};
#ifdef GEAR_LOAD74
        if (k!=1.f) {
            copy78_layout(ctx,object,draw,constants,k,200.f+dx,&move);
            return;
        }
#endif
        gear_apply_move(ctx, object, draw, &move);
    }
}

static float unit(float v) { return v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v; }

enum { QUICK_PANEL_TYPES = 0x7a, QUICK_PANEL_HIDDEN = 0xb1,
       QUICK_PANEL_NARROW = 16, QUICK_PANEL_WIDE = 17 };

static LOCALE_CODE u32 quick_panels_address(const u8 *m) {
    /* The Japanese shift table maps getQuestPanels from 0x001287a4 to
     * 0x001288f4. Read its static address only if it is an ARM literal getter. */
    const u32 getter = 0x001288f4;
    const u32 load = read32(m, getter);
    if ((load & 0xff7ff000u) != 0xe51f0000u || read32(m, getter + 4) != 0xe12fff1eu)
        return 0;
    const u32 offset = load & 0xfff;
    const u32 literal = getter + 8 + ((load & (1u << 23)) ? offset : -offset);
    if (literal & 3) return 0;
    const u32 panels = read32(m, literal);
    return !(panels & 3) && panels >= 0x00ea0000 && panels < 0x010fc4b8 - QUICK_PANEL_HIDDEN ? panels : 0;
}

static LOCALE_CODE int quick_items_slot(const u8 *m, int *wide) {
    if (!jpn_touch_data.quick_panels) jpn_touch_data.quick_panels = quick_panels_address(m);
    const u32 panels = jpn_touch_data.quick_panels;
    if (!panels) return -1;
    const u8 drawn = jpn_touch_data.quick_slots_drawn & ~m[panels + QUICK_PANEL_HIDDEN];
    for (int slot = 0; slot < 6; ++slot) {
        if (!(drawn & (1u << slot))) continue;
        const u16 type = read16(m, panels + QUICK_PANEL_TYPES + 2 * slot);
        if (type == QUICK_PANEL_NARROW || (type == QUICK_PANEL_WIDE && slot < 3)) {
            *wide = type == QUICK_PANEL_WIDE;
            return slot;
        }
    }
    return -1;
}

static LOCALE_CODE void note_quick_slot(const u8 *m, u32 constants) {
    /* Panel objects are drawn at one of the six slot origins (columns of
     * three). Checking the draw also excludes the other bottom-screen pages. */
    const float *position = (const float *)(m + constants);
    const float x = position[0] + 160.0f;
    const int column = x > -0.5f && x < 0.5f ? 3 : 0;
    const float left = position[0];
    if (!column && !(left > -0.5f && left < 0.5f)) return;
    for (int row = 0; row < 3; ++row) {
        const float y = position[1] + (36 + 68 * row);
        if (y > -0.5f && y < 0.5f) {
            jpn_touch_data.quick_slots_drawn |= 1u << (column + row);
            return;
        }
    }
}

__attribute__((section(".text.gear_hud"), noinline))
static void publish_map_hud(int hunting) {
    const int drawn = jpn_touch_data.map_drawn;
    if (drawn) jpn_touch_data.map_seen = drawn;
    const int whole = jpn_touch_data.map_seen == 2;
    const float dx = gear_map_hud_dx, dy = gear_map_hud_dy;
    const float scale = gear_hud_size * gear_map_hud_size;
    const float width_scale = scale * menu78_width();
    const float right = 400 + dx;
    HudPart *part = &gear_game_state.hud[4];
    part->seen = jpn_touch_data.map_seen != 0;
    part->shown = hunting && drawn && !gear_map_hud_hidden;
    part->hidden = gear_map_hud_hidden;
    part->offset[0] = dx;
    part->offset[1] = dy;
    part->scale = scale;
    part->anchor[0] = right / 400;
    part->anchor[1] = dy / 240;
    part->rect[0] = (right - (whole ? 128 : 100) * width_scale) / 400;
    part->rect[1] = (dy + (whole ? 16 : 44) * scale) / 240;
    part->rect[2] = (right - (whole ? 0 : 33) * width_scale) / 400;
    part->rect[3] = (dy + (whole ? 144 : 121) * scale) / 240;
}

__attribute__((section(".text.gear_hud"), noinline))
static void publish_item_hud(int bar) {
    const float dx = gear_item_hud_dx, dy = gear_item_hud_dy;
    const float scale = gear_hud_size * gear_item_hud_size;
    const float width_scale = scale * menu78_width();
    // jpn_frame uses the native 400x240 layout. The frontend maps the
    // normalized coordinates to the selected display aspect ratio.
    const float width = 400.0f, right = width + dx, bottom = 240.0f + dy;
    const int ammo = jpn_touch_data.item_ammo_drawn;
    HudPart *part = &gear_game_state.hud[6];
    jpn_touch_data.item_bar_seen |= jpn_touch_data.item_bar_drawn;
    part->shown = bar;
    part->seen = jpn_touch_data.item_bar_seen;
    part->hidden = gear_item_hud_hidden;
    part->offset[0] = dx;
    part->offset[1] = dy;
    part->scale = scale;
    part->anchor[0] = right / width;
    part->anchor[1] = bottom / 240.0f;
    part->rect[0] = (right - (ammo ? 131.0f : 127.0f) * width_scale) / width;
    part->rect[1] = (bottom - (ammo ? 61.0f : 47.0f) * scale) / 240.0f;
    part->rect[2] = (right - (ammo ? 10.0f : 22.0f) * width_scale) / width;
    part->rect[3] = (bottom - scale) / 240.0f;
    gear_game_state.top_width = 400;
    gear_game_state.item_bar_shown = bar;
    gear_game_state.item_bar[0] = unit((right - 127.0f * width_scale) / width);
    gear_game_state.item_bar[1] = unit((bottom - 47.0f * scale) / 240.0f);
    gear_game_state.item_bar[2] = unit((right - 22.0f * width_scale) / width);
    gear_game_state.item_bar[3] = unit(part->rect[3]);
}
#endif

/* The navigable groups can be rendered on either display. Only the item bar
 * needs to be on the top display for the port's swipe target. */
void jpn_note_layout(void *ctx, u32 object, u32 screen, u32 constants) {
    const u8 *m = memory(ctx);
    const u32 hash = read32(m, object);
    if (screen == 0 && hash == 0x1833e2c8) { /* ui205_shita_ita */
        jpn_touch_data.item_bar_drawn = 1;
    }
#ifdef GEAR_MENU_LOCALE
    if (screen == 7 && gear_game_state.place == 2)
        note_quick_slot(m, constants);
    if (screen == 0 && (hash == 0x18afcc8c || hash == 0x68dbff2a))
        jpn_touch_data.item_ammo_drawn = 1;
#endif
    if (!(read32(m, object + 0x44) & 0x400)) return;
    switch (hash) {
    case 0xddcef529: /* ui400_boxwaku00: item and equipment box grid */
    case 0x8696a9f5: /* ui401_koumoku_carsor: equipment/box action selection */
    case 0x1d91c604: /* ui417_p_cursor: equipment sets */
    case 0xa98b3f04: /* ui409_list: quest counter */
    case 0x351037a0: /* ui409_q_menu: quest counter choices */
    case 0x3138bb2e: /* ui413_questboad: quest board */
    case 0x046ce912: /* ui407_cursor00: shop list */
    case 0x8ff0bc5d: /* ui405_l_topmenu: Smithy actions */
    case 0xa4eef02d: /* ui419_l_list: canteen choices */
        jpn_touch_data.navigation_drawn = 1;
        break;
    }
}

static void item_input(void *ctx, u8 *m, u32 hunter, int enabled) {
    const u32 items = hunter ? read32(m, hunter + 0xa29c) : 0;
    u32 previous = jpn_touch_data.item_info_open;
    const u32 open = enabled && heap(items) && __atomic_load_n(&gear_item_open_asked, __ATOMIC_RELAXED) ? items : 0;
    if (heap(previous) && previous == items && previous != open)
        *(u32 *)(m + previous + 0xec) &= ~0x100000u;
    if (open)
        *(u32 *)(m + open + 0xec) |= 0x100000u;
    jpn_touch_data.item_info_open = open;

    const int steps = __atomic_load_n(&gear_item_steps, __ATOMIC_RELAXED);
    if (!steps) return;
    const u32 holder = enabled ? read32(m, 0x00f9fb1c) : 0;
    const u32 state = hunter ? read32(m, hunter + 0xe30) : 0;
    if (heap(items) && heap(holder) && heap(state)) {
        const u8 mode = m[state + 0x371];
        const u16 action = read16(m, state + 0x372);
        if (mode != 8 && mode != 9 && !(mode == 6 && action == 0x1a) &&
            !(mode == 0 && (action == 0x78 || action == 0x79)) &&
            call(ctx, 0x00ce7890, hunter, 0, 0, 1) &&
            !call(ctx, 0x0069d624, holder, 5, 0, 2) && !call(ctx, 0x0069d2c8, holder, 0, 0, 1)) {
            const u16 slot = read16(m, items + 0x584);
            const u32 next = call(ctx, 0x00b1ad4c, hunter, slot, steps < 0, 3);
            *(u16 *)(m + items + 0x584) = (u16)next;
            m[items + 0x589] |= steps > 0 ? 2 : 4;
            __atomic_fetch_sub(&gear_item_steps, steps > 0 ? 1 : -1, __ATOMIC_RELAXED);
            return;
        }
    }
    if (gear_steady_now() - __atomic_load_n(&gear_item_steps_at, __ATOMIC_RELAXED) > 600000000)
        __atomic_store_n(&gear_item_steps, 0, __ATOMIC_RELAXED);
}

/* UpdateGameState in hooks.cpp reads the same cLbMain fields in 4U. The
 * three town panels can leave the busy byte set upon returning to the map.
 * A fresh interaction from the map, such as opening a box, is still busy. */
static int town_navigation(const u8 *m, u32 lobby, int *panel) {
    if (!heap(lobby) || read32(m, lobby) != 0x00e4aff0) return 0;
    *panel = m[lobby + 0x172d5];
    const int busy = m[lobby + 0x225] != 0;
    const int rest = *panel == 2 || *panel == 18;
    if (*panel == 5 || *panel == 8 || *panel == 11)
        jpn_touch_data.town_from_subpanel = 1;
    if (!busy || !rest) jpn_touch_data.town_busy_stale = 0;
    if (rest) {
        if (busy && jpn_touch_data.town_from_subpanel) jpn_touch_data.town_busy_stale = 1;
        jpn_touch_data.town_from_subpanel = 0;
    }
    return busy && !jpn_touch_data.town_busy_stale;
}

LOCALE_CODE void jpn_frame_state(void *ctx) {
    u8 *m = memory(ctx);
    const u32 control = read32(m, 0x00f976b8);
    const u8 mode = heap(control) ? m[control + 0x2b] : 0;
    const u32 areas = read32(m, 0x01037c18);
    const u32 count = heap(areas) ? read32(m, areas + 0x3818) : 0;
    const u32 area = count && count <= 8 ? read32(m, areas + 0x3820 + (count - 1)*4) : 0;
    const u32 scene = heap(area) ? read32(m, area) : 0;
    int place = -1, front = 0, menu = -1, panel = -1;
    const int loading = scene == 0x00e44840 || scene == 0x00e4bbac;
    switch (scene) {
    case 0x00e44808: /* aDemo */
    case 0x00e4bbe4: /* aNewGame */
    case 0x00e4c1d0: /* aContinue */
        front = 1;
        /* fall through: all three use the front-end controls. */
    case 0x00e44b68: /* aArena */
        place = 0;
        menu = 1;
        break;
    case 0x00e4bc1c: /* aVillage */
        place = 1;
        break;
    case 0x00e45074: /* aQuest */
        place = 2;
        break;
    case 0:
        if (mode == 2) place = 1;
        else if (mode == 1 || mode == 5) place = 2;
        else if (mode == 3) place = 0, menu = 1;
        break;
    }
    int weapon = -1, drawn = 1, action = -1, ranged = 0, bow = 0;
    u32 hunter = 0;
    if (place == 1 || place == 2)
        menu = m[0x0106c228] || (read16(m, 0x0106c242) & 15) ||
               ((mode == 1 || mode == 2) && m[0x01064120]);
    if (place == 1) {
        menu |= town_navigation(m, read32(m, 0x00ebc240), &panel);
        drawn = 0;
    } else if (!loading) {
        jpn_touch_data.town_from_subpanel = 0;
        jpn_touch_data.town_busy_stale = 0;
    }
    if (place == 2) {
        const u8 hud = m[0x0106317c];
        const u32 end = scene == 0x00e45074 ? read32(m, area + 0x48) : 0;
        menu |= mode == 5 || (end >= 3 && end < 0x100) ||
                hud == 3 || hud == 4 || (hud >= 9 && hud <= 12);
        hunter = gear_local_hunter(ctx, &weapon);
        if (hunter) {
            const u32 state = read32(m, hunter + 0xe30);
            drawn = !heap(state) || m[state + 0x6f9] != 0;
            action = read16(m, hunter + 0x244);
            ranged = weapon == 10 ? 1 : weapon == 4 ? 2 : 0;
            bow = heap(control) && m[control + 0x78] == 1;
        }
    }
    if (jpn_touch_data.navigation_drawn) menu = 1;
    for (int i = 0; i < 5; ++i)
        if (jpn_touch_data.drawn[i].scale > 0) menu = 1;
    int bar = place == 2 && menu == 0 && hunter && jpn_touch_data.item_bar_drawn;
#ifdef GEAR_MENU_LOCALE
    bar = bar && !gear_item_hud_hidden;
    int quick_wide = 0, quick_slot = -1;
    if (place == 2 && !menu && m[0x0106317c] == 2 && jpn_touch_data.quick_slots_drawn)
        quick_slot = quick_items_slot(m, &quick_wide);
    jpn_touch_data.quick_slots_drawn = 0;
#endif
    item_input(ctx, m, hunter, bar);

    gear_lock_mutex(&game_state_mutex);
    if (!loading) {
        gear_game_state.place = place;
        gear_game_state.menu = menu;
        gear_game_state.front_end = front;
    }
    gear_game_state.town_panel = panel;
    gear_game_state.frame = read32(m, 0x01037bfc);
    gear_game_state.drawn = drawn;
    gear_game_state.weapon = weapon;
    gear_game_state.action = action;
    gear_game_state.ranged = ranged;
    gear_game_state.bow_type = bow;
#ifdef GEAR_MENU_LOCALE
    gear_game_state.items_slot = gear_game_state.touch_items_slot = quick_slot;
    gear_game_state.items_wide = gear_game_state.touch_items_wide = quick_wide;
    publish_item_hud(bar);
    publish_map_hud(place == 2 && !menu);
    scene_publish(!loading && !menu, mode, place, panel);
    if (place == 0 || place == 1) {
        __atomic_store_n(&gear_lock_on, 0, __ATOMIC_RELAXED);
        jpn_camera_target = 0;
    }
#else
    gear_game_state.item_bar_shown = bar;
    gear_game_state.item_bar[0] = 273.0f / 400.0f;
    gear_game_state.item_bar[1] = 193.0f / 240.0f;
    gear_game_state.item_bar[2] = 378.0f / 400.0f;
    gear_game_state.item_bar[3] = 239.0f / 240.0f;
#endif
    for (int i = 0; i < 5; ++i) {
        jpn_touch_data.visible[i] = jpn_touch_data.drawn[i];
        jpn_touch_data.drawn[i].scale = 0;
    }
    jpn_touch_data.item_bar_drawn = 0;
    jpn_touch_data.item_ammo_drawn = 0;
    jpn_touch_data.map_drawn = 0;
    jpn_touch_data.navigation_drawn = 0;
    gear_unlock_mutex(&game_state_mutex);
#ifdef GEAR_LOAD74
    publish92(ctx,drawn);
    extern void load74_scene(int, int, int, int, int, int, int, int);
    const u32 finish = scene == 0x00e45074 ? read32(m, area + 0x48) : 0;
    load74_scene(place, loading, !!hunter, !menu, panel, mode,
                 place == 2 && m[0x0106317c] == 2, finish > 0 && finish < 0x100);
#endif
}

/* Keep the move actually applied by the renderer, including the active layout rule. */
_Bool jpn_menu_projection(void *ctx, u32 object, u32 draw, const Move *move) {
    const _Bool applied = gear_apply_move(ctx, object, draw, move);
    if (applied && japanese()) {
        const u32 hash = read32(memory(ctx), object);
        switch (hash) {
        case 0xa98b3f04: jpn_touch_data.drawn[0] = *move; break; /* ui409_list */
        case 0x3138bb2e: jpn_touch_data.drawn[1] = *move; break; /* ui413_questboad */
        case 0x5547dcd4: jpn_touch_data.drawn[2] = *move; break; /* ui006_button00 */
        case 0x2240ec42: jpn_touch_data.drawn[3] = *move; break; /* ui006_button01 */
        case 0xbb49bdf8: jpn_touch_data.drawn[4] = *move; break; /* ui006_button02 */
        }
    }
    return applied;
}

/* Only a tap on a finger already assigned to the game picture becomes a stylus
 * press. Swipes and button touches stay in the stock controller. */
LOCALE_CODE _Bool jpn_touch_event(const TouchEvent *event, const void *screens) {
#ifdef GEAR_MENU_LOCALE
    if (mh4g_screen_touch(event)) return 1;
#endif
    if (event->type != 0x701 || !gear_one_screen || !japanese())
        return gear_touch_event(event, screens);
    const Finger *finger = gear_find_finger(event->finger_id);
    if (finger && finger->kind == 3 && !finger->moved && !finger->done &&
        gear_ticks_ns() - finger->down_at < 300000000 && gear_top_rect.w > 0 && gear_top_rect.h > 0) {
        float x = 400 * (finger->down_x - gear_top_rect.x) / gear_top_rect.w;
#ifdef GEAR_LOAD74
        /* Undo the outer projection before undoing the group's placement. */
        x = 200.f + (x - 200.f) / menu78_width();
#endif
        const float y = 240 * (finger->down_y - gear_top_rect.y) / gear_top_rect.h;
        /* Native bottom-screen bounds of the quest lists and the three buttons. */
        static const float bounds[5][4] = {
            {1, 28, 239, 240}, {0, 22, 277, 240}, {262, 170, 318, 203},
            {262, 205, 318, 238}, {262, 135, 318, 168},
        };
        gear_lock_mutex(&game_state_mutex);
        if (x >= 0 && x < 400 && y >= 0 && y < 240 && gear_game_state.menu == 1) {
            const int first = jpn_touch_data.visible[2].scale > 0 || jpn_touch_data.visible[3].scale > 0 ||
                              jpn_touch_data.visible[4].scale > 0 ? 2 : 0;
            for (int i = 4; i >= first; --i) {
                const Move move = jpn_touch_data.visible[i];
                if (move.scale <= 0) continue;
                const float bx = 160 + (x - 200 - move.x) / move.scale;
                const float by = 120 + (y - 120 - move.y) / move.scale;
                if (bx >= bounds[i][0] && bx < bounds[i][2] && by >= bounds[i][1] && by < bounds[i][3]) {
                    jpn_touch_data.tap_x = (int)bx;
                    jpn_touch_data.tap_y = (int)by;
                    jpn_touch_data.tap_pending = 1;
                    break;
                }
            }
        }
        gear_unlock_mutex(&game_state_mutex);
    }
    return gear_touch_event(event, screens);
}

int jpn_town_touch(int *x, int *y) {
    int original = gear_town_touch(x, y);
#ifdef GEAR_MENU_LOCALE
    if (jpn_touch_data.tap_pending) jpn_touch_data.world_down = 0;
    original = scene_world_touch(x, y, original);
#endif
    if (jpn_touch_data.tap_pending) {
        jpn_touch_data.tap_pending = 0;
        if (original != 1 && gear_one_screen && japanese()) {
            *x = jpn_touch_data.tap_x;
            *y = jpn_touch_data.tap_y;
            return 1;
        }
    }
    return original;
}
