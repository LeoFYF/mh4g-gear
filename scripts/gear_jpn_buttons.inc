/* MH4G 1.2 (ABC3B6DB). The linked Gear Options fields flank target_button.
 * Include only inside the Japanese locale adapter, after the guest helpers.
 * Keep the original pad bits intact, including host ZL/ZR and C-stick mode. */
extern u32 gear_kick_button, gear_skip_button, gear_skip_buttons;

static LOCALE_CODE void jpn_skip_camera(void *ctx, const u8 *m) {
    /* 0x291818 publishes slot 2 = 11 with subtype 1 only for a skippable
     * camera. Subtype 2 is a different event. Respect the input blocks
     * checked by 0x28844c and 0x28e9a0 before dispatching the panel. */
    const u32 panels = 0x01079548;
    if (m[panels + 0xb6] != 11 || m[panels + 0xcf] != 1 ||
        m[panels + 0xb1] >= 2 || m[panels + 0xb3] ||
        ((read16(m, panels + 0xc2) | read16(m, panels + 0xc4)) & (1u << 11))) return;
    /* Follow 0x28c458, including its fresh camera check. Never change
     * the quest timer, peer vote or any camera internals ourselves. */
    const u32 camera = read32(m, 0x01037c1c);
    if (heap(camera) && call(ctx, 0x00cef1dc, camera, 0, 0, 1))
        call(ctx, 0x00be3338, camera, 0, 0, 1);
}

/* Return one only on a target edge accepted by the Japanese hunt HUD.
 * Track edges even outside hunts so a held key cannot skip on transition. */
static LOCALE_CODE int jpn_three_buttons(void *ctx, u32 pad, u32 buttons, int target) {
    u8 *m = memory(ctx);
    const int held = (buttons & gear_skip_button) != 0;
    const int skip = held && !jpn_touch_data.skip_held;
    jpn_touch_data.skip_held = held;
    if (gear_hunt_enemy_address != 0x00f12214 || gear_game_state.place != 2 ||
        gear_game_state.menu || !data_pointer(pad)) return 0;
    const u32 control = read32(m, 0x00f976b8), holder = read32(m, 0x00f9fb1c);
    if (!heap(control) || m[control + 0x2b] != 1 || !heap(holder)) return 0;
    /* aQuest::playing at 0x645690 and status test at 0x68f64c. As in
     * UpdateSkip, 3 and 7 are completion, 4 is already past the wait. */
    const u8 status = m[holder + 0xad22];
    if (status == 3 || status == 7) {
        const u32 rest = gear_skip_buttons & ~gear_skip_button;
        if (skip && (!rest || (buttons & rest) != rest) && !m[control + 0x2ee5])
            jpn_skip_camera(ctx, m);
        return 0;
    }
    if (status >= 4 || m[0x0106317c] != 2) return 0;
    /* sMhPad::update consumes and clears +0x3f0 on the next update.
     * Preserve pending panel commands. The quest HUD itself cycles the
     * target at 0xb77158, even when continuous lock-on is disabled. */
    if (buttons & gear_kick_button)
        *(u32 *)(m + pad + 0x3f0) |= 1;
    if (target) m[0x01062ed4 + 0x27e] = 1;
    return target;
}
