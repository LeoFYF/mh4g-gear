/* Released 1.0.2.5 arm64 host, MH4G JP. Keep this state in the existing
 * TouchState reservation. The UI posts one edge, the game consumes it. */
extern _Bool stock_touch_editing(void), scene_settings_open(void), scene_town_available(void);
extern void scene_map_toggle(void);
extern int scene_r3_binding, scene_town_binding;
typedef struct { float x, y; } ScenePoint;
extern void section_polyline(void *,const ScenePoint *,int,u32,int,float);
extern void scene_stock_icon(void *,int,float,float,float,u32,u32);

static LOCALE_CODE u8 scene_current(void) {
    return __atomic_load_n(&jpn_touch_data.scene, __ATOMIC_ACQUIRE);
}
static LOCALE_CODE void scene_publish(int free_play, int mode, int place, int panel) {
    u8 next = 0;
    if (free_play && japanese()) {
        if (place == 1 && mode == 2 && panel == 2) next = 1;
        if (place == 2 && mode == 1 && gear_hunt_enemy_address == 0xf12214) next = 2;
    }
    /* A map takes the lobby controls (+0x225) or leaves the resting
     * panel. Only an actual map shortcut arms the temporary display. */
    if (place == 1 && panel >= 0 && (!free_play || panel != 2)) next = 3;
    if (next != 2) __atomic_store_n(&jpn_touch_data.r3_request, 0, __ATOMIC_RELAXED);
    __atomic_store_n(&jpn_touch_data.scene_frame, gear_game_state.frame, __ATOMIC_RELAXED);
    __atomic_store_n(&jpn_touch_data.scene, next, __ATOMIC_RELEASE);
}
LOCALE_CODE int scene_map_available(void) {
    return scene_current() == 1 && scene_town_available();
}
/* SDL thread only. Keep the stock overlay rectangle and input mapping.
 * These are the host's two in-memory toggles, not the saved startup option.
 * Preserve both because a controller or finger can take over mid-map. */
extern u8 gear_bottom_touch, gear_bottom_pad, jpn_overlay_saved;
enum { REQUEST = 1, ENTERED = 2, REVEALED = 4, HIDDEN_TOUCH = 8, HIDDEN_PAD = 16 };
LOCALE_CODE void scene_world_bottom(int overlay) {
    u8 flags = jpn_touch_data.world_overlay;
    if (!flags) return;
    const u8 state = scene_current();
    const u32 frame = __atomic_load_n(&jpn_touch_data.scene_frame, __ATOMIC_RELAXED);
    const int manual = (flags & REVEALED) && (!gear_bottom_touch || !gear_bottom_pad);
    /* A rejected native tap gets a short grace period. Once the lobby
     * acknowledges opening, only exiting the page ends the display. */
    if (!overlay || state == 0 || state == 2 || manual || scene_settings_open() ||
        (state == 1 && ((flags & ENTERED) || frame - jpn_touch_data.world_start >= 30))) {
        if (flags & HIDDEN_TOUCH) gear_bottom_touch = 0;
        if (flags & HIDDEN_PAD) gear_bottom_pad = 0;
        jpn_touch_data.world_overlay = 0;
        return;
    }
    if (state == 3) flags |= ENTERED;
    if (!(flags & REVEALED) && !jpn_overlay_saved) {
        if (!gear_bottom_touch) flags |= HIDDEN_TOUCH;
        if (!gear_bottom_pad) flags |= HIDDEN_PAD;
        gear_bottom_touch = gear_bottom_pad = 1;
        flags |= REVEALED;
    }
    jpn_touch_data.world_overlay = flags;
}
static LOCALE_CODE int scene_world_request(void) {
    if (!scene_map_available() || stock_touch_editing() || scene_settings_open()) return 0;
    scene_world_bottom(0);  /* finish a preceding visit before re-entry */
    jpn_touch_data.world_overlay = REQUEST;
    jpn_touch_data.world_start = __atomic_load_n(&jpn_touch_data.scene_frame, __ATOMIC_RELAXED);
    jpn_touch_data.world_down = 1;
    return 1;
}
/* The stock UI calls touch_pad_button only after combined bindings, the
 * smithy tree, TownMenu and non-default R3 actions have had first refusal.
 * Do not synthesize a ZL press: users may have assigned it another action. */
LOCALE_CODE int scene_press(void) {
    if (scene_r3_binding || stock_touch_editing() || scene_settings_open()) return 0;
    if (scene_current() == 2) {
        __atomic_store_n(&jpn_touch_data.r3_request, 1, __ATOMIC_RELEASE);
        return 1;
    }
    return scene_town_binding != 2 && scene_world_request();
}
#define SCENE_ASM __attribute__((naked, section(".text.gear_hud")))
SCENE_ASM void scene_r3_gate(void) {
    __asm__("adrp x9, layout_manager_address\n"
            "ldr w9, [x9, :lo12:layout_manager_address]\n"
            "mov w10, #0x7ea0\nmovk w10, #0x103, lsl #16\n"
            "cmp w9,w10\nb.ne 1f\nb scene_press\n"
            "1: stp x29,x30,[sp,#-32]!\nb scene_r3_original\n");
}
/* C_MAPTOG already has the approved left-column slot (.065, .19), scaling,
 * profile, hidden bit, hit-testing, alpha and editor. Extend only this case.
 * w8 is show_map_button. w1 is the menu argument to the stock mode check. */
SCENE_ASM void scene_visible_gate(void) {
    __asm__("cbz w8, 1f\ntbnz w1,#0,2f\n"
            "bl scene_map_available\ncbz w0,2f\nmov w8,#1\n"
            "1: b scene_mode_result\n2: b scene_mode_original\n");
}
LOCALE_CODE void scene_map_press(void) {
    if (!japanese() || gear_game_state.place == 2) scene_map_toggle();
    else scene_world_request();
}
static LOCALE_CODE int scene_world_touch(int *x, int *y, int original) {
    if (!jpn_touch_data.world_down) return original;
    const u32 frame = __atomic_load_n(&jpn_touch_data.scene_frame, __ATOMIC_RELAXED);
    /* Same eight game-frame tap as town.cpp. Never steal a scripted town
     * tap, release on a changed scene or panel, even when the bottom is hidden. */
    if (original != -1 || !scene_map_available() || stock_touch_editing() ||
        scene_settings_open() || frame - jpn_touch_data.world_start >= 8) {
        jpn_touch_data.world_down = 0;
        return original;
    }
    *x = 291;
    *y = 204;
    return 1;
}
SCENE_ASM void scene_icon_gate(void) {
    __asm__("cmp w20, #32\nb.ne 1f\nsub x4,x29,#0x70\nb scene_map_icon\n1: b scene_stock_icon\n");
}
LOCALE_CODE void scene_map_icon(void *dl,int icon,float x,float y,float r,u32 ink,u32 deep,char *letter) {
    if (scene_current() != 1) {
        scene_stock_icon(dl,icon,x,y,r,ink,deep);
        return;
    }
    /* Keep the stock disc, badge and controller-specific transparency.
     * A four-character label uses the stock plate centered below the disc. */
    if (!scene_r3_binding && scene_town_binding != 2) {
        letter[0]=' '; letter[1]='R'; letter[2]='3'; letter[3]=' '; letter[4]=0;
    }
    const float a = r*.46f, w = r*.048f;
    ScenePoint line[25];
    for (int k=0;k<2;k++) {
        float u=1.f, v=0.f, wide=k ? a*.47f : a;
        for (int i=0;i<24;i++) {
            line[i]=(ScenePoint){x+u*wide,y+v*a};
            float t=u*.965925826f-v*.258819045f;
            v=v*.965925826f+u*.258819045f;u=t;
        }
        line[24]=line[0];
        section_polyline(dl,line,25,ink,0,w);
    }
    for (int i=-1;i<=1;i++) {
        float row=a*.48f*i, width=i ? a*.87f : a;
        line[0]=(ScenePoint){x-width,y+row};
        line[1]=(ScenePoint){x,y+row*.83f};
        line[2]=(ScenePoint){x+width,y+row};
        section_polyline(dl,line,3,ink,0,w);
    }
}
#undef SCENE_ASM
