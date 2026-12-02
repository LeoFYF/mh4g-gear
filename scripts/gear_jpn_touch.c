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
} TouchEvent;
typedef struct {
    int place, town_panel, menu, front_end, weapon, drawn, action, ranged, bow_type, item_bar_shown;
    float item_bar[4];
    int top_width, items_slot, items_wide, touch_items_slot, touch_items_wide;
    u32 frame;
} GameState;
typedef struct {
    Move drawn[5], visible[5];
    u32 item_info_open;
    int tap_x, tap_y;
    u8 item_bar_drawn, navigation_drawn, tap_pending;
    u8 town_from_subpanel, town_busy_stale;
} TouchState;

_Static_assert(sizeof(TouchState) <= 0xa0, "the Gear ELF reserves 160 bytes for touch state");
_Static_assert(__builtin_offsetof(Finger, moved) == 56, "Gear finger ABI");
_Static_assert(__builtin_offsetof(TouchEvent, finger_id) == 24, "SDL touch event ABI");
_Static_assert(__builtin_offsetof(GameState, item_bar) == 40, "Gear game state ABI");
_Static_assert(__builtin_offsetof(GameState, frame) == 76, "Gear game state frame ABI");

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

static int japanese(void) { return layout_manager_address == 0x01037ea0; }
static int heap(u32 p) { return (p & 0xf8000003u) == 0x08000000u; }
static u8 *memory(void *ctx) { return *(u8 **)((u8 *)ctx + 0xf8); }
static u32 read32(const u8 *m, u32 a) { return *(const u32 *)(m + a); }
static u16 read16(const u8 *m, u32 a) { return *(const u16 *)(m + a); }
static u32 call(void *ctx, u32 address, u32 a, u32 b, u32 c, u64 count) {
    const u32 args[] = {a, b, c};
    return gear_call_game(ctx, address, args, count);
}

/* The navigable groups can be rendered on either display. Only the item bar
 * needs to be on the top display for the port's swipe target. */
void jpn_note_layout(void *ctx, u32 object, u32 screen) {
    const u8 *m = memory(ctx);
    const u32 hash = read32(m, object);
    if (screen == 0 && hash == 0x1833e2c8) { /* ui205_shita_ita */
        jpn_touch_data.item_bar_drawn = 1;
    }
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

void jpn_frame_state(void *ctx) {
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
    const int bar = place == 2 && menu == 0 && hunter && jpn_touch_data.item_bar_drawn;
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
    gear_game_state.item_bar_shown = bar;
    gear_game_state.item_bar[0] = 273.0f / 400.0f;
    gear_game_state.item_bar[1] = 193.0f / 240.0f;
    gear_game_state.item_bar[2] = 378.0f / 400.0f;
    gear_game_state.item_bar[3] = 239.0f / 240.0f;
    for (int i = 0; i < 5; ++i) {
        jpn_touch_data.visible[i] = jpn_touch_data.drawn[i];
        jpn_touch_data.drawn[i].scale = 0;
    }
    jpn_touch_data.item_bar_drawn = 0;
    jpn_touch_data.navigation_drawn = 0;
    gear_unlock_mutex(&game_state_mutex);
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
_Bool jpn_touch_event(const TouchEvent *event, const void *screens) {
    if (event->type != 0x701 || !gear_one_screen || !japanese())
        return gear_touch_event(event, screens);
    const Finger *finger = gear_find_finger(event->finger_id);
    if (finger && finger->kind == 3 && !finger->moved && !finger->done &&
        gear_ticks_ns() - finger->down_at < 300000000 && gear_top_rect.w > 0 && gear_top_rect.h > 0) {
        const float x = 400 * (finger->down_x - gear_top_rect.x) / gear_top_rect.w;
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
