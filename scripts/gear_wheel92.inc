/* MH4G JP 1.2, GEAR_MENU_LOCALE. Include after gear_jpn_scene72.inc in
 * gear_jpn_touch.c. Called on the game thread after jpn_frame_state publishes.
 * 'out' is a persistent, zero-initialised 114-int block, private to this thread.
 * Snapshot [0..49]: length, current slot, successful request # (else 0),
 * visible, 46 entries {slot:8,count:8,id:16}. 255 means inexhaustible.
 * Preserve [50..113] for cache and replay protection, never export it.
 * Only release-to-use sends a nonzero serial. Deliver Y only on matching ack. */
static LOCALE_CODE int wheel92_infinite(u32 id) {
    return (id >= 0x4d5 && id <= 0x4d8) || id == 0x6bd || (id >= 0x715 && id <= 0x718);
}

LOCALE_CODE void gear_wheel_tick(void *ctx, int *out, int packed, int serial) {
    if (!out) return;
    int weapon = -1;
    out[2] = 0;
    const int request = serial != 0 && serial != out[55];
    if (serial) out[55] = serial;
    if (!ctx || !japanese() || gear_hunt_enemy_address != 0xf12214 ||
        gear_game_state.place != 2 || gear_game_state.menu ||
        !gear_game_state.item_bar_shown || scene_current() != 2)
        goto closed;
    u8 *m = memory(ctx);
    if (!m) goto closed;
    const u32 hunter = gear_local_hunter(ctx, &weapon);
    if (!heap(hunter) || hunter > 0x0fff5d60) goto closed;
    const u32 state = read32(m, hunter + 0xe30);
    const u32 items = read32(m, hunter + 0xa29c);
    const u32 holder = read32(m, 0x00f9fb1c);
    if (!heap(state) || state > 0x0ffff900 || !heap(items) || items > 0x0ffffa70 ||
        !heap(holder)) goto closed;
    const u32 current = read16(m,items + 0x584);
    if (current >= 46) goto closed;
    const int same = out[3] == 1 && (u32)out[50] == hunter && (u32)out[51] == state &&
                     (u32)out[52] == items && (u32)out[53] == holder;
    int refresh = !same || out[54] <= 0 || out[54] > 30 || request;
    out[50] = (int)hunter; out[51] = (int)state;
    out[52] = (int)items; out[53] = (int)holder;
    out[1] = (int)current;
    out[3] = 1;

    /* +0x236 is 2-byte aligned, not 4. Check the entire table before calling
     * the game's iterator, which indexes its item metadata directly by ID. */
    for (u32 i = 0; i < 46; ++i) {
        const u32 at = state + 0x236 + 4*i;
        const u32 id = read16(m,at);
        if (id > 0x790) goto closed;
        const int cell = (int)(id | ((u32)read16(m,at+2) << 16));
        if (out[56+i] != cell) refresh = 1;
        out[56+i] = cell;
    }
    if (!refresh) { --out[54]; return; }
    out[54] = 29;
    out[0] = 0;
    for (int i = 4; i < 50; ++i) out[i] = 0;
    /* The game chooses the first allowed slot (0 or 8), handles special
     * monster states, and skips non-selectable material/ammo. Keep its order.
     * Slot 44 is "(No Item)"; an empty cycle may return 0 instead of wrapping. */
    u64 visited = 0;
    u32 slot = 45;
    int found = 0;
    for (int i = 0; i < 46; ++i) {
        slot = call(ctx,0x00b1ad4c,hunter,slot,0,3);
        if (slot >= 46) goto closed;
        const u64 flag = (u64)1 << slot;
        if (visited & flag) break;
        visited |= flag;
        const u32 cell = (u32)out[56+slot];
        const u32 id = cell & 0xffff;
        if (slot == 44 || !id || id >= 0x790) continue;
        int count = (short)(cell >> 16);
        if (wheel92_infinite(id) || (m[0xee2c04 + id*20 + 2] & 0x40)) count=255;
        else if (count <= 0) continue;
        else if (count > 254) count = 254;
        const int entry = (int)((slot << 24) | ((u32)count << 16) | id);
        out[4 + out[0]++] = entry;
        if (entry == packed) found = 1;
    }
    if (!request || !same || !found || __atomic_load_n(&gear_item_steps,__ATOMIC_RELAXED))
        return;
    /* Use the original JP item_input guard. Match the same exact entry,
     * not a potentially shifted index within a filtered page. */
    const u8 mode = m[state + 0x371];
    const u16 action = read16(m,state + 0x372);
    if (mode == 8 || mode == 9 || (mode == 6 && action == 0x1a) ||
        (mode == 0 && (action == 0x78 || action == 0x79)) ||
        !call(ctx,0x00ce7890,hunter,0,0,1) ||
        call(ctx,0x0069d624,holder,5,0,2) || call(ctx,0x0069d2c8,holder,0,0,1)) return;
    const u32 target = (u32)packed >> 24;
    if (target >= 46 || read32(m,hunter+0xe30) != state ||
        read32(m,hunter+0xa29c) != items || read32(m,0x00f9fb1c) != holder ||
        read16(m,state+0x236+4*target) != (u16)packed ||
        read16(m,state+0x238+4*target) != (u16)((u32)out[56+target] >> 16)) return;
    /* Same selected-slot field as item_input. Never write the pouch. */
    *(u16 *)(m + items + 0x584) = (u16)target;
    out[1] = (int)target;
    out[2] = serial;
    return;
closed:
    for (int i = 0; i < 50; ++i) out[i] = 0;
    out[1] = -1;
}
