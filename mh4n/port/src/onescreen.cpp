// One screen (single_screen in mh4u.ini): the game's touch-screen menus drawn on the top screen, by the game.
//
// The game draws both screens with one GUI manager (sMhLayout's uLayout): each root group of a layout carries the
// screen it is drawn on (bits 14-17 of group + 0x44: 0 the top one, 7 the touch one), and the layout pass of each
// screen draws the groups of its own. So a group of a touch-screen menu sent to the top screen is drawn there, at the
// game's own resolution, by the game's own code; this file only says where (docs/research/onescreen.md):
//
//  * once a frame, before the game's frame (Frame), it walks the manager's groups, finds the screen of Heavenfall's
//    arrangement in force from the groups shown (port/src/onescreen_table.h, made by tools/onescreen_table.py from
//    config/onescreen.json and the layouts of the player's game), and writes each placed group's screen (and its draw
//    priority); what it changes it keeps a note of, and gives back as the game had it when the group is no longer
//    placed or the option goes off;
//  * as each group is drawn on the top screen (ObjectConstants, from nLayout::objectConstants), a placed group gets a
//    copy of the layout pass's constants whose projection scales and moves it: the group's every pane, animated or set
//    by the game's code, follows, and nothing of the game's own state (positions, layouts, files) changes.
//
// Nothing is read from or written to the game's files: the layouts are the player's own, in any language, as the game
// loads them. The arrangement is Heavenfall's (popzol and BlitzWOLF, GPL-3.0), without its gameplay changes.
#include "onescreen.h"

#include "game_addr.h"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <fmt/format.h>

extern "C" {
#include "recomp.h"
}

namespace Port::OneScreen {

namespace Table {
struct Name {
    u32 hash;
    u16 block;
};
struct Place {
    u8 flags;
    s16 priority;  // set, or added to the game's (a negative one sends a group back)
    float scale;
    float tx[2];  // by the group's own screen (0 the top one, 1 the touch one)
    float ty;
};
struct Screen {
    u8 channel;
    u16 all_first, all_count, any_first, any_count, none_first, none_count, entry_first, entry_count;
};
struct Entry {
    u16 block;
    Place place;
};
struct Hide {
    u32 group, pane;  // name hashes
};
}  // namespace Table
}  // namespace Port::OneScreen

#include "onescreen_table.h"

namespace Port::OneScreen {

namespace {

using Table::Place;

// Place flags (tools/onescreen_table.py)
constexpr u8 F_TOP = 1, F_HIDDEN = 2, F_KEEP = 4, F_PRIORITY_SET = 8, F_PRIORITY_ADD = 16, F_COMPOSE = 32, F_BOTTOM = 64;
constexpr int kChannels = 3;
constexpr u32 PSEUDO_PROMPT = 1, PSEUDO_QUEST = 2;  // kNames' pseudo names: a yes / no prompt is open, a quest's scene

// (game addresses: GameAddr, port/src/game_addr.h and config/port_addresses.txt; USA v1.3.0's values)
GameAddr SMHLAYOUT_INSTANCE{0x01057534};        // sMhLayout*
constexpr u32 SMHLAYOUT_MAIN = 0x100;           // uLayout*: the one that holds every loaded layout
constexpr u32 ULAYOUT_GROUPS = 0x154;           // group*[]
constexpr u32 ULAYOUT_GROUP_COUNT = 0x160;
constexpr u32 GROUP_ORDER = 0x18;               // bits 19-26 the draw priority
constexpr u32 GROUP_FLAGS = 0x44;               // 0x400 shown, bits 14-17 the screen (view)
constexpr u32 GROUP_SHOWN = 0x400;
constexpr u32 VIEW_SHIFT = 14, VIEW_MASK = 0xFu << VIEW_SHIFT;
constexpr u32 VIEW_TOP = 0, VIEW_TOUCH = 7, VIEW_NONE = 15;  // (15: a view no camera draws)
constexpr u32 PRIORITY_SHIFT = 19, PRIORITY_MASK = 0xFFu << PRIORITY_SHIFT;
GameAddr FN_GROUP_CHANGED{0x00ae655c};          // (group): the draw list and its caches follow a new priority
// The yes / no box: ui006's owner (static), its button slots' kinds (u8, two apart; 3 "Yes", 6 "No") and whether its
// groups are bound (Heavenfall's single_screen_prompt.s, FUN_002921cc)
GameAddr PROMPT_OWNER{0x0109cdc8};
constexpr u32 PROMPT_KIND0 = 0x1f8, PROMPT_KIND1 = 0x1fa, PROMPT_BOUND = 0x21f;
GameAddr GAME_CONTROL{0x00fb6b7c};              // sGameControl*
constexpr u32 GAME_CONTROL_MODE = 0x2b;           // u8: 1 a quest, 5 its results
// The layout pass's constants (sLayout::beginViewport 0x00af3d60 makes them, cDraw + 0x824 points at them): its view
// and projection matrices, column by column; the projection's first two rows map layout units to the rotated target's
// x (the screen's height) and y (its width). The draw's constant room: cDraw + 0x14 the next free byte, + 0x18 the end.
constexpr u32 CDRAW_SHADER = 0x08, CDRAW_ROOM = 0x14, CDRAW_ROOM_END = 0x18, CDRAW_VIEWPORT = 0x824,
              CDRAW_DIRTY = 0x188;
// (draw, size): a new room for the draw's constants when its own has less than size bytes left, from the game's frame
// allocator (nLayout::objectConstants calls it so for the object's own constants before it takes them)
GameAddr FN_ROOM_MORE{0x005deb68};
constexpr u32 SHADER_VIEWPORT_LAYOUT = 0x614;   // the shader's description of that block: its size in words at + 0x14
constexpr u32 PROJ = 16;                        // the projection's first float in the block
// The draw's render state (0x005e560c copies cDraw + 0x120 .. + 0x15f into the draw's packet when + 0x128 has bit 3,
// and clears it): + 0x12c the viewport, + 0x13c the scissor, each (x0, y0, x1, y1) in the rotated target's pixels
// (x the screen's height, y its width, from its right edge). uLayout::draw's 0x00b048b8 sets the scissor to the
// viewport at the start of each pass.
constexpr u32 CDRAW_STATE = 0x128, CDRAW_STATE_SCISSOR = 8, CDRAW_VIEWPORT_RECT = 0x12c, CDRAW_SCISSOR = 0x13c;
constexpr u32 CONSOLE_ROWS = 400;               // the console's top screen: 400 pixels wide (the target's rows)
// A group's panes (Heavenfall's game_gui.h): + 0x08 the group's first; a pane's + 0x00 name hash, + 0x08 its kind's data,
// + 0x0C its draw node (+ 0x12 = 3 redraws it), + 0x10 its kind (0 sprite, 1 null, 2 text), + 0x14 the next, + 0x20 its
// first child. Shown: a sprite's data + 0x58 bit 7, a null's + 0x24 bit 0, a text's + 0x5C bit 28.
constexpr u32 GROUP_FIRST_PANE = 0x08, PANE_DATA = 0x08, PANE_NODE = 0x0c, PANE_KIND = 0x10, PANE_NEXT = 0x14,
              PANE_CHILD = 0x20;
GameAddr FN_PANE_REDRAW{0x00ae6b78};            // (group, pane): a pane with no draw node redrawn

float F(RCtx* ctx, u32 a) {
    const u32 v = rd32(ctx, a);
    float f;
    std::memcpy(&f, &v, 4);
    return f;
}
void WF(RCtx* ctx, u32 a, float f) {
    u32 v;
    std::memcpy(&v, &f, 4);
    wr32(ctx, a, v);
}

/// A game function, called from the hook's context (as hooks.cpp's CallGame).
u32 CallGame(RCtx* ctx, u32 function, u32 arg, u32 arg1 = 0) {
    u32 regs[16];
    std::copy(std::begin(ctx->r), std::end(ctx->r), regs);
    const u32 flags[4] = {ctx->fn, ctx->fz, ctx->fc, ctx->fv};
    const u32 expect_next = ctx->expect_next;
    ctx->expect_next = 0;
    ctx->r[0] = arg;
    ctx->r[1] = arg1;
    ctx->r[14] = function;
    rc_call(ctx, function);
    const u32 result = ctx->r[0];
    std::copy(std::begin(regs), std::end(regs), ctx->r);
    ctx->fn = flags[0];
    ctx->fz = flags[1];
    ctx->fc = flags[2];
    ctx->fv = flags[3];
    ctx->expect_next = expect_next;
    return result;
}

/// What this file changed of a group: its screen and priority as the game last had them, and what was written.
struct Note {
    u32 hash = 0;  // the group's name: another layout's group at the same address starts a note of its own
    u32 game_view = 0, written_view = 0;
    u32 game_priority = 0, written_priority = 0;
    bool view = false, priority = false;
};
std::unordered_map<u32, Note> notes;  // group address -> note

/// The move of a group drawn on the top screen this frame.
struct Move {
    float scale, tx, ty;
};
std::unordered_map<u32, Move> moves;  // group address -> move (this frame's)

/// The layout pass's constants a moved group was given (ObjectConstants), to be given back for the next group.
struct Swap {
    u32 draw = 0, game = 0, ours = 0;
} swap;

/// This frame's copies of the pass's constants, one per (draw, pass constants, move): the groups that share a place
/// (a layout's groups, a frame's, ui006's) share one copy. Each copy takes 0xa0 bytes of the draw's constant room,
/// which the game fills with its own; with a copy a group, the room ran out in a full menu (the quest counter with its
/// yes / no box: seen on the PC runner and the phones) and the groups after were drawn where the game puts them
/// (unscaled, unmoved: the quest card at the game's size under the yes / no plates).
struct Copy {
    u32 draw, game, end;  // (end: the room's end when it was made; another room, another copy)
    float scale, tx, ty;
    u32 at, check;        // where it is, and the xor of its words (still ours: nothing wrote over it)
};
std::vector<Copy> copies;  // (this frame's)

/// In a picture wider than the console's screen, the groups placed on the top screen this frame: each is drawn with the
/// scissor cut to the console's 400 pixels (the game parks some panels just off the screen it made them for, and a
/// wider picture showed them at its sides), and the next group gets the game's scissor back.
std::unordered_set<u32> cuts;  // group addresses (this frame's)
struct ScissorSwap {
    u32 draw = 0;
    u32 game[4] = {}, ours[4] = {};
    bool on = false;
} scissor;

bool was_on = false;
u32 frames_on = 0;
std::string last_screens;
bool cut_logged = false;  // (the first cut goes to the log, from the next Frame)
std::string cut_line;
std::unordered_set<u32> unmoved;  // groups once drawn unmoved (for the log)
MoveObserver move_observer = nullptr;  // SetMoveObserver (MH4G's tap-to-select)
bool roster_kept = false;              // LobbyRosterKept: this frame's
// (MH4G) The Gathering Hall's player list, ui500_PL_list: its table block (onescreen_table.h), and sGameControl's mode in
// a town
constexpr u32 LOBBY_ROSTER_HASH = 0xF5D23813u;
// (MH4G) The START menu's Settings in a town: the touch screen's three buttons beside the top screen's list (Panel
// customisation, My panel sets, the hunter search's place), not in Heavenfall's table. While one is shown they go to the
// top screen's left, at 3/4 (the touch screen's 320 x 240 to 0,60 - 240,240 there; the list is at its right, ui006's
// description panel at its foot from x 186), clicked there as the stylus (Hooks' menu mouse)
constexpr u32 TOWN_SETTINGS_GROUPS[] = {0xB386A59Eu /* ui002_custum */, 0x31E7A2CAu /* ui002_myset */,
                                        0xA901EFD9u /* ui002_seach */};
constexpr int TOWN_SETTINGS_BLOCK = -1;  // (their own place, in Frame, not a table block)
// (MH4G) Touch-screen pages of a town that are the touch screen's whole picture and only the stylus drives (the World
// Map, the panel customisation and the panel sets the Settings' buttons open): while one is shown every group the game
// draws on the touch screen goes to the top screen as it is (unscaled, the touch screen's 320 x 240 at its middle, over
// the game's picture), clicked there as the stylus. Heavenfall's table leaves them on the touch screen (ui430 is touch
// only there).
constexpr u32 TOUCH_PAGE_GROUPS[] = {0x0A4A3626u /* ui430_l_worldmap */, 0x4DCD4A94u /* ui004_customize */,
                                     0x523797F0u /* ui004_myset */};
constexpr int TOUCH_PAGE_BLOCK = -2;
// (MH4G, out of quests: the town, the save select) The yes / no box's buttons (OK, Back: ui006_button00 / 01) go with the touch screen's content: while
// any of it is drawn on the top screen (the last frame's), they are too, at the top screen's bottom right (their own
// place when the table puts them there: 3/4 size, 311,210 - 397,235). The ui006 family and the touch screen's frame
// (ui002) are not content
constexpr u32 OK_BACK_BUTTONS[] = {0x5547DCD4u /* ui006_button00 */, 0x2240EC42u /* ui006_button01 */};
constexpr u32 NOT_CONTENT[] = {0xEEBBF9F7u, 0x5547DCD4u, 0x2240EC42u, 0xBB49BDF8u, 0x3A59C5D9u, 0xAA4CB539u, 0xDD4B85AFu,
                               0x5969BF97u, 0x58F49C97u, 0x8C55CD13u, 0xA45BBB3Fu, 0x688A1837u, 0x0FC2D1CBu};
bool touch_content_up = false;
// (MH4G) The quest lists' page arrows under them (ui036_yazi00, "<< 1/3 >>"): not drawn while a quest list shows (the
// player's ask; L / R turn the pages)
constexpr u32 QUEST_PAGE_ARROWS = 0xC84E6EBEu;
constexpr u32 QUEST_LISTS[] = {0xA98B3F04u /* ui409_list */, 0x3138BB2Eu /* ui413_questboad */};
// (MH4G) The combining screen (ui021_listwaku00 and ui027_listwaku00 shown): its touch screen's Reset order button
// (ui002_custum, the village Settings' too) and the Y / X keys' help (ui006_key_assign) small inside the black message
// box at the top screen's bottom left (ui006_help00's, 4,196 - 196,234), one column at its left as the player marked it:
// the button small at the top (8,194 - 64,210), the keys' help under it (8,212 - 63,233)
constexpr u32 COMBINE_LISTS[] = {0xDE1AC958u, 0x31276CB8u, 0x43E1A880u /* ui021_sort: the list's order, top right */};
constexpr u32 RESET_ORDER = 0xB386A59Eu, KEY_ASSIGN = 0xA45BBB3Fu;
// (MH4G) The guild quest info's held quests (ui532: the list's board, its rows, their check boxes, its cursor, its arrows
// and buttons), on the touch screen alone in the table: at the top screen's left, beside the info sheet (0.72: the touch
// screen's 0,38 - 320,203 to 4,44 - 234,163)
constexpr u32 HELD_QUESTS[] = {0xB2EA78EDu /* ui532_hozonquest */, 0x0A208193u /* ui532_hozon_p */,
                               0xABB44C97u /* ui532_box */, 0x5665B927u /* ui532_sel */, 0x1A78EA84u /* ui532_kyotsu */};
constexpr int HELD_QUESTS_BLOCK = -3;  // (kept on the touch screen: a place of their own, F_KEEP)
// (MH4G, 2026-12-17) The game writes the held quests' screen (ui532) again each frame (the guild quest menu's own code,
// 0x005e9ac8 and others: sMhLayout + 0x24a), so they can't be drawn on the top screen by their screen bits; the app
// draws a picture of them there (touch.cpp: the guild list, 0.72 of the touch screen's 0,38 - 320,205 at the top
// screen's 4,60) and the info sheet (ui510_levelquest_info) goes beside it at the same size
constexpr u32 GUILD_SHEET = 0xFD8508E7u;
std::atomic<bool> guild_list_shown{false};
std::atomic<bool> prompt_open{false};  // (the last Frame's: the yes / no box is up - PromptOpen)  // (the last Frame's: one of HELD_QUESTS shown, drawn or not - GuildListShown)
constexpr float GUILD_SCALE = 0.72f, GUILD_SHEET_LEFT = 238.0f;
// (MH4G) The canteen's cost sheet (ui418_kami_p): with it shown the yes / no box's Yes keeps the order's place, left of
// No (the prompt's places it over No, under the sheet)
constexpr u32 CANTEEN_COST = 0xEDB00E3Eu;  // (the last frame's: some touch-screen content on the top screen)  // (a group of no block, moved only while a touch page is shown)
constexpr u32 MODE_TOWN = 2;
std::string unmoved_line;
// (MH4G, the player's ask of 2026-12-17) The keys' help the touch screen shows under its D-pad (ui006_key_assign: "(Y)
// Skill list, (X) Sort, START Camera"): while a menu's description panel shows (ui006_help00 / 01) and the table leaves
// it on the touch screen (the item box's lists, the pouch, the combining from the pouch, the box's own menu) or puts it
// over the box's top middle ("box with panels": the equipment box), it goes to the top screen's bottom left at 3/4, as
// the game's My Set screen has it; the top screen's left column (its groups left of the middle, narrower than half the
// screen) is drawn smaller about its top left so its foot clears the help (the player's picture of the equipment box)
constexpr u32 HELP_PANELS[] = {0xAA4CB539u /* ui006_help00 */, 0xDD4B85AFu /* ui006_help01 */};
constexpr u32 BOX_PANELS_WHEN = 0x1218BDA0u;  // ui034_b_waku00: the table's "box with panels" rule's one name
constexpr float KEY_HELP_SCALE = 0.75f, KEY_HELP_LEFT = 4.0f, KEY_HELP_FOOT = 238.0f, KEY_HELP_GAP = 2.0f;
constexpr float LEFT_COLUMN_RIGHT = 215.0f, LEFT_COLUMN_MIN_SCALE = 0.6f;
std::string key_help_said;
constexpr u32 TOWN_MINI_MAP = 0x5D9B7607u;  // ui422_map (the town's rest: the touch screen's map page)
constexpr float RESET_ORDER_SCALE = 0.32f;
std::mutex reset_box_mutex;  // (the Reset order button's place on the top screen, for the app: ResetOrderBox)
float reset_box[4] = {};
bool reset_box_ok = false;
/// Each group's own place (its constants' first two floats, layout units), as the last frame's draw had them
/// (ObjectConstants): the root of its panes is the screen's middle less it
struct GroupPlace {
    float x = 0, y = 0;
};
std::unordered_map<u32, GroupPlace> places_seen, places;  // group address -> place (this frame's draws, the last's)

/// A box in a screen's pixels (x0 == x1: none)
struct Extent {
    float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    bool ok = false;
    void add(float a0, float b0, float a1, float b1) {
        if (!ok) x0 = a0, y0 = b0, x1 = a1, y1 = b1, ok = true;
        else x0 = std::min(x0, a0), y0 = std::min(y0, b0), x1 = std::max(x1, a1), y1 = std::max(y1, b1);
    }
};
float PlaceFloat(RCtx* ctx, u32 a) {
    const float f = F(ctx, a);
    return f == f && f > -8192.0f && f < 8192.0f ? f : 0.0f;
}
bool PanePointer(u32 p) {  // (as hooks.cpp's DataPointer)
    return (p & 3) == 0 && ((p >= 0x00100000 && p < 0x01200000) || (p >= 0x08000000 && p < 0x10000000) ||
                            (p >= 0x14000000 && p < 0x1c000000) || (p >= 0x30000000 && p < 0x38000000));
}
/// The shown sprites' box of the panes from `pane` on (its siblings and their children), in the screen's pixels
/// (`centre` its middle's x), as hooks.cpp's WalkPanes reads them (MH4G 1.2's panes: a sprite's data + 0x10 place, + 0x20
/// size, + 0x28 scale, + 0x40 colours, + 0x54 alpha, + 0x58 flags (bit 7 shown, bits 0-3 origin); a null's + 0x00
/// place, + 0x10 scale, + 0x20 alpha; a text's + 0x18 place; places are layout units from the parent's, x to the left, y
/// up, a null's scale its children's)
void PanesExtent(RCtx* ctx, u32 pane, float x, float y, float sx, float sy, bool shown, int depth, float centre,
                 Extent& box) {
    for (int n = 0; PanePointer(pane) && n < 512; ++n, pane = rd32(ctx, pane + PANE_NEXT)) {
        const u32 data = rd32(ctx, pane + PANE_DATA);
        const u8 kind = static_cast<u8>(rd8(ctx, pane + PANE_KIND));
        const bool sprite = kind == 0, null = kind == 1, text = kind == 2;
        float px = 0, py = 0, scx = 1, scy = 1, w = 0, h = 0;
        u32 origin = 0;
        bool own = true;
        if (PanePointer(data) && (sprite || null || text)) {
            const u32 at = text ? 0x18 : sprite ? 0x10 : 0x00;
            px = PlaceFloat(ctx, data + at), py = PlaceFloat(ctx, data + at + 4);
            if (sprite) {
                w = PlaceFloat(ctx, data + 0x20), h = PlaceFloat(ctx, data + 0x24);
                scx = PlaceFloat(ctx, data + 0x28), scy = PlaceFloat(ctx, data + 0x2c);
                const u32 flags = rd32(ctx, data + 0x58);
                origin = flags & 0x0f;
                bool clear = true;
                for (u32 i = 0; i < 4 && clear; ++i) clear = rd8(ctx, data + 0x40 + 4 * i + 3) == 0;
                own = (flags & 0x80) && !clear && !(F(ctx, data + 0x54) <= 0.0f);
            } else if (null) {
                scx = PlaceFloat(ctx, data + 0x10), scy = PlaceFloat(ctx, data + 0x14);
                own = !(F(ctx, data + 0x20) <= 0.0f);
            }
        }
        const bool on = shown && own;
        const float cx = x + sx * px, cy = y + sy * py;
        if (sprite && on && w > 0 && h > 0) {
            const float ww = w * scx * sx, hh = h * scy * sy;
            const float fx = origin > 8 ? 0.0f : static_cast<float>(origin / 3) / 2.0f;
            const float fy = origin > 8 ? 0.0f : static_cast<float>(origin % 3) / 2.0f;
            const float ax = centre - cx - fx * ww, ay = 120.0f - cy - fy * hh;
            const float a0 = std::min(ax, ax + ww), a1 = std::max(ax, ax + ww), b0 = std::min(ay, ay + hh),
                        b1 = std::max(ay, ay + hh);
            if (a1 - a0 >= 1 && b1 - b0 >= 1) box.add(a0, b0, a1, b1);
        }
        const u32 child = rd32(ctx, pane + PANE_CHILD);
        if (on && PanePointer(child) && depth < 12)
            PanesExtent(ctx, child, cx, cy, null ? sx * scx : sx, null ? sy * scy : sy, on, depth + 1, centre, box);
    }
}
/// A group's shown box in its own screen's pixels (`centre` that screen's middle)
Extent GroupExtent(RCtx* ctx, u32 group, float centre) {
    Extent box;
    const auto it = places.find(group);
    const GroupPlace p = it != places.end() ? it->second : GroupPlace{};
    PanesExtent(ctx, rd32(ctx, group + GROUP_FIRST_PANE), p.x, p.y, 1.0f, 1.0f, true, 0, centre, box);
    return box;
}

int NameIndex(u32 hash) {
    const auto* begin = std::begin(Table::kNames);
    const auto* end = std::end(Table::kNames);
    const auto* it = std::lower_bound(begin, end, hash, [](const Table::Name& n, u32 h) { return n.hash < h; });
    return it != end && it->hash == hash ? static_cast<int>(it - begin) : -1;
}

bool Has(const std::vector<bool>& shown, u16 first, u16 count, bool all) {
    for (u16 i = 0; i < count; ++i) {
        const bool on = shown[Table::kTerms[first + i]];
        if (all && !on) return false;
        if (!all && on) return true;
    }
    return all;
}

/// `entry` on top of `base`: the entry's map after the base's (a frame or a shift of a place already placed).
Place Compose(const Place& entry, const Place& base) {
    Place p = base;
    if (entry.flags & (F_TOP | F_HIDDEN | F_BOTTOM)) {
        p.flags = static_cast<u8>((p.flags & ~(F_TOP | F_HIDDEN | F_BOTTOM | F_KEEP)) | (entry.flags & (F_TOP | F_HIDDEN | F_BOTTOM)));
    }
    if (entry.flags & (F_PRIORITY_SET | F_PRIORITY_ADD)) {
        p.flags = static_cast<u8>((p.flags & ~(F_PRIORITY_SET | F_PRIORITY_ADD)) |
                                  (entry.flags & (F_PRIORITY_SET | F_PRIORITY_ADD)));
        p.priority = entry.priority;
    }
    p.scale = entry.scale * base.scale;
    for (int own = 0; own < 2; ++own) p.tx[own] = entry.scale * base.tx[own] + entry.tx[own];
    p.ty = entry.scale * base.ty + entry.ty;
    return p;
}

/// Gives back `group`'s screen as the game last had it, if it is still what was written.
void GiveBackView(RCtx* ctx, u32 group, Note& note) {
    if (!note.view) return;
    const u32 flags = rd32(ctx, group + GROUP_FLAGS);
    if ((flags & VIEW_MASK) == note.written_view << VIEW_SHIFT) {
        wr32(ctx, group + GROUP_FLAGS, (flags & ~VIEW_MASK) | note.game_view << VIEW_SHIFT);
        wr8(ctx, group + 0x42, 3);
    }
    note.view = false;
}

/// The same for its draw priority.
void GiveBackPriority(RCtx* ctx, u32 group, Note& note) {
    if (!note.priority) return;
    const u32 order = rd32(ctx, group + GROUP_ORDER);
    if ((order & PRIORITY_MASK) >> PRIORITY_SHIFT == note.written_priority) {
        wr32(ctx, group + GROUP_ORDER, (order & ~PRIORITY_MASK) | note.game_priority << PRIORITY_SHIFT);
        CallGame(ctx, FN_GROUP_CHANGED, group);
    }
    note.priority = false;
}

/// A pane hidden while its group is placed (kHides), to be shown again after.
struct Hidden {
    u32 group = 0, hash = 0;
    bool seen = false;  // its group was walked this frame
    bool kept = false;  // and it is still to be hidden
};
std::unordered_map<u32, Hidden> hidden;  // pane address -> note

/// A pane's "shown" bit: where it is in its data, and the bit (0: a kind that has none).
u32 ShownBit(RCtx* ctx, u32 pane, u32* at) {
    const u32 data = rd32(ctx, pane + PANE_DATA);
    if (data == 0) return 0;
    switch (rd8(ctx, pane + PANE_KIND)) {
    case 0: *at = data + 0x58; return 0x80;        // a sprite
    case 1: *at = data + 0x24; return 0x1;         // a null
    case 2: *at = data + 0x5c; return 1u << 28;    // a text
    default: return 0;
    }
}

void Redraw(RCtx* ctx, u32 group, u32 pane) {
    if (const u32 node = rd32(ctx, pane + PANE_NODE)) {
        wr8(ctx, node + 0x12, 3);
    } else {
        CallGame(ctx, FN_PANE_REDRAW, group, pane);
    }
}

void ShowAgain(RCtx* ctx, u32 pane, const Hidden& h) {
    u32 at = 0;
    if (rd32(ctx, pane) != h.hash) return;
    if (const u32 bit = ShownBit(ctx, pane, &at); bit != 0 && !(rd32(ctx, at) & bit)) {
        wr32(ctx, at, rd32(ctx, at) | bit);
        Redraw(ctx, h.group, pane);
    }
}

/// The panes of `group` the table hides while it is placed: hidden (each frame: the game may show one again).
void HidePanes(RCtx* ctx, u32 group) {
    const u32 hash = rd32(ctx, group);
    const auto* first = std::lower_bound(std::begin(Table::kHides), std::end(Table::kHides), hash,
                                         [](const Table::Hide& h, u32 g) { return h.group < g; });
    if (first == std::end(Table::kHides) || first->group != hash) return;
    u32 stack[8];
    int depth = 0;
    u32 pane = rd32(ctx, group + GROUP_FIRST_PANE);
    for (int walked = 0; pane != 0 && walked < 4096; ++walked) {
        const u32 name = rd32(ctx, pane);
        for (const auto* h = first; h != std::end(Table::kHides) && h->group == hash; ++h) {
            if (h->pane != name) continue;
            u32 at = 0;
            const u32 bit = ShownBit(ctx, pane, &at);
            if (bit == 0) break;
            Hidden& note = hidden[pane];
            note.group = group, note.hash = name, note.seen = note.kept = true;
            if (rd32(ctx, at) & bit) {
                wr32(ctx, at, rd32(ctx, at) & ~bit);
                Redraw(ctx, group, pane);
            }
            break;
        }
        // depth first: its children, then the next pane, then the next of a parent
        if (const u32 child = rd32(ctx, pane + PANE_CHILD); child != 0 && depth < 8) {
            stack[depth++] = rd32(ctx, pane + PANE_NEXT);
            pane = child;
            continue;
        }
        pane = rd32(ctx, pane + PANE_NEXT);
        while (pane == 0 && depth > 0) pane = stack[--depth];
    }
}

/// Every group back as the game had it (the option went off).
void GiveAllBack(RCtx* ctx) {
    const u32 layout = rd32(ctx, SMHLAYOUT_INSTANCE);
    const u32 main = layout ? rd32(ctx, layout + SMHLAYOUT_MAIN) : 0;
    const u32 list = main ? rd32(ctx, main + ULAYOUT_GROUPS) : 0;
    const u32 count = main ? std::min<u32>(rd32(ctx, main + ULAYOUT_GROUP_COUNT), 0x2000) : 0;
    for (u32 i = 0; list != 0 && i < count; ++i) {
        const u32 group = rd32(ctx, list + 4 * i);
        auto it = notes.find(group);
        if (it != notes.end()) {
            GiveBackView(ctx, group, it->second);
            GiveBackPriority(ctx, group, it->second);
        }
        for (const auto& [pane, h] : hidden) {
            if (h.group == group) ShowAgain(ctx, pane, h);
        }
    }
    notes.clear();
    moves.clear();
    cuts.clear();
    copies.clear();
    hidden.clear();
}

/// The scissor of the draw's next group: the console's 400 pixels in the middle of a wider picture (`cut`), or the
/// game's own back after a group that had them. What the game set in between (a list's own scissor) is left as it is.
void Cut(RCtx* ctx, u32 draw, bool cut) {
    u32 now[4];
    for (u32 i = 0; i < 4; ++i) now[i] = rd32(ctx, draw + CDRAW_SCISSOR + 4 * i);
    const bool ours = scissor.on && scissor.draw == draw && std::equal(now, now + 4, scissor.ours);
    if (!cut) {
        if (ours) {
            for (u32 i = 0; i < 4; ++i) wr32(ctx, draw + CDRAW_SCISSOR + 4 * i, scissor.game[i]);
            wr32(ctx, draw + CDRAW_STATE, rd32(ctx, draw + CDRAW_STATE) | CDRAW_STATE_SCISSOR);
        }
        if (scissor.draw == draw) scissor.on = false;
        return;
    }
    if (!ours) std::copy(now, now + 4, scissor.game);  // (the game's: kept while the next groups are cut too)
    const u32* game = scissor.game;
    // the console's rows: centred in the viewport's (the picture's width), within the game's scissor
    const u32 v0 = rd32(ctx, draw + CDRAW_VIEWPORT_RECT + 4), v1 = rd32(ctx, draw + CDRAW_VIEWPORT_RECT + 12);
    if (v1 <= v0 + CONSOLE_ROWS || v1 > 0x1000) {
        scissor.on = false;
        return;
    }
    const u32 first = v0 + (v1 - v0 - CONSOLE_ROWS) / 2;
    const u32 lo = std::max(game[1], first), hi = std::max(lo, std::min(game[3], first + CONSOLE_ROWS));
    const u32 want[4] = {game[0], lo, game[2], hi};
    scissor.draw = draw;
    scissor.on = true;
    std::copy(want, want + 4, scissor.ours);
    if (!std::equal(now, now + 4, want)) {
        for (u32 i = 0; i < 4; ++i) wr32(ctx, draw + CDRAW_SCISSOR + 4 * i, want[i]);
        wr32(ctx, draw + CDRAW_STATE, rd32(ctx, draw + CDRAW_STATE) | CDRAW_STATE_SCISSOR);
    }
    if (!cut_logged) {
        cut_logged = true;
        cut_line = fmt::format("one screen: the menus cut to the console's {} pixels of a {}-pixel picture",
                               CONSOLE_ROWS, v1 - v0);
    }
}

/// (the key help at the bottom left) The top screen's left column drawn smaller about its top left, so that its foot
/// clears the help's top (`top`; the help reaches `right`): each group drawn on the top screen this frame (its screen
/// as written, shown, not the help) whose box there is left of LEFT_COLUMN_RIGHT and narrower than it is in the column;
/// their moves (this frame's, or none) get the column's scale on top. Says so in the log when it changes
std::string LeftColumnClear(RCtx* ctx, u32 list, u32 count, u32 key_help, u32 reset_order, float top, float right,
                            bool first) {
    struct Member {
        u32 group;
        float centre;
        Move move;
    };
    std::vector<Member> column;
    Extent all;
    bool under = false;  // (one of them reaches down past the help's top, over its width)
    for (u32 i = 0; i < count; ++i) {
        const u32 group = rd32(ctx, list + 4 * i);
        if (group == 0 || group == key_help || group == reset_order) continue;
        const u32 flags = rd32(ctx, group + GROUP_FLAGS);
        if (!(flags & GROUP_SHOWN) || ((flags & VIEW_MASK) >> VIEW_SHIFT) != VIEW_TOP) continue;
        const auto n = notes.find(group);
        const bool from_touch = n != notes.end() && n->second.hash == rd32(ctx, group) && n->second.view &&
                                n->second.game_view == VIEW_TOUCH;
        const float centre = from_touch ? 160.0f : 200.0f;
        const Extent b = GroupExtent(ctx, group, centre);
        if (!b.ok) continue;
        const auto mv = moves.find(group);
        const Move m = mv != moves.end() ? mv->second : Move{1.0f, 0.0f, 0.0f};
        // (on the top screen: s * (b - centre) + 200 + tx, s * (b - 120) + 120 + ty)
        const float x0 = m.scale * (b.x0 - centre) + 200 + m.tx, x1 = m.scale * (b.x1 - centre) + 200 + m.tx;
        const float y0 = m.scale * (b.y0 - 120) + 120 + m.ty, y1 = m.scale * (b.y1 - 120) + 120 + m.ty;
        if (x1 > LEFT_COLUMN_RIGHT || x1 - x0 > LEFT_COLUMN_RIGHT || y1 - y0 > 236.0f) continue;
        if (x1 <= 0 || y1 <= 0 || x0 >= 400 || y0 >= 240) continue;  // (parked off the screen)
        column.push_back(Member{group, centre, m});
        all.add(x0, y0, x1, y1);
        under |= y1 > top - KEY_HELP_GAP && x0 < right;
    }
    float k = 1.0f;
    if (all.ok && under && all.y1 > all.y0) k = std::clamp((top - KEY_HELP_GAP - all.y0) / (all.y1 - all.y0),
                                                          LEFT_COLUMN_MIN_SCALE, 1.0f);
    if (k < 0.999f) {
        // p' = left + k * (p - left): scale k * s, 200 + tx' = k * (200 + tx) + (1 - k) * left (y the same about the top)
        for (const Member& c : column) {
            const Move& m = c.move;
            moves[c.group] = Move{k * m.scale, k * (200.0f + m.tx) + (1.0f - k) * all.x0 - 200.0f,
                                  k * (120.0f + m.ty) + (1.0f - k) * all.y0 - 120.0f};
        }
    }
    // (the log: when the help's size or the column's scale changes, the first 100 times)
    static int logged = 0;
    const std::string said = fmt::format("{:.0f} {:.0f} {:.2f}", top, right, k);
    if (said == key_help_said || logged >= 100) return {};
    key_help_said = said;
    ++logged;
    return fmt::format("{}one screen: the keys' help at the bottom left (its top {:.0f}, right {:.0f}); the left column "
                       "{} group(s) at {:.0f},{:.0f}-{:.0f},{:.0f}, drawn at {:.2f}",
                       first ? "" : "; ", top, right, column.size(), all.x0, all.y0, all.x1, all.y1, k);
}

}  // namespace

std::string Frame(RCtx* ctx, bool on, bool wide) {
    guild_list_shown.store(false, std::memory_order_relaxed);  // (set again below, once the groups are read)
    copies.clear();
    roster_kept = false;  // (a new frame's: ScaleObject makes them with the mode off too)
    places.swap(places_seen), places_seen.clear();
    if (!on) {
        if (was_on) {
            GiveAllBack(ctx);
            was_on = false;
            return "one screen: off, the touch screen's menus back on it";
        }
        return {};
    }
    const u32 layout = rd32(ctx, SMHLAYOUT_INSTANCE);
    const u32 main = layout ? rd32(ctx, layout + SMHLAYOUT_MAIN) : 0;
    const u32 list = main ? rd32(ctx, main + ULAYOUT_GROUPS) : 0;
    const u32 count = main ? rd32(ctx, main + ULAYOUT_GROUP_COUNT) : 0;
    moves.clear();
    cuts.clear();
    copies.clear();
    if (list == 0 || count == 0 || count > 0x2000) return {};
    std::string line;
    if (!was_on) {
        was_on = true;
        line = fmt::format("one screen: on ({} groups placed by {} rules)", Table::kBlockCount, std::size(Table::kScreens));
    }
    ++frames_on;

    // The Japanese 1.2 layout table differs from the common table in one
    // arrow group and three weapon-guide pages (tools/onescreen_table.py).
    const bool jpn = SMHLAYOUT_INSTANCE.Known() && static_cast<u32>(SMHLAYOUT_INSTANCE) == 0x01037EA0u;
    // the names shown, and the pseudo names
    std::vector<bool> shown(Table::kNameCount, false);
    std::vector<std::pair<u32, int>> placed;  // (group, block)
    placed.reserve(256);
    bool town_settings = false;  // (one of TOWN_SETTINGS_GROUPS shown)
    bool touch_page = false;     // (one of TOUCH_PAGE_GROUPS shown)
    std::vector<u32> unplaced;   // (MH4G: the groups of no block, for a touch page)
    bool quest_list = false;     // (one of QUEST_LISTS shown)
    bool held_quests = false;    // (one of HELD_QUESTS shown)
    bool canteen_cost = false;   // (CANTEEN_COST shown)
    u32 key_help = 0;            // (MH4G: ui006_key_assign, shown)
    bool help_panel = false;     // (one of HELP_PANELS shown)
    int combine = 0;             // (how many of COMBINE_LISTS shown: 3 the combining screen (from the pouch: no sort, 2
                                 // lines of words in the box, left alone))
    for (u32 i = 0; i < count; ++i) {
        const u32 group = rd32(ctx, list + 4 * i);
        if (group == 0) continue;
        // ui540_yajirushi uses ui540_help's identical default placement.
        // Neither participates in a rule; state remains per actual group.
        const u32 hash = rd32(ctx, group);
        if (jpn && (rd32(ctx, group + GROUP_FLAGS) & GROUP_SHOWN)) {
            quest_list |= std::find(std::begin(QUEST_LISTS), std::end(QUEST_LISTS), hash) != std::end(QUEST_LISTS);
            combine += std::find(std::begin(COMBINE_LISTS), std::end(COMBINE_LISTS), hash) != std::end(COMBINE_LISTS);
            held_quests |= std::find(std::begin(HELD_QUESTS), std::end(HELD_QUESTS), hash) != std::end(HELD_QUESTS);
            canteen_cost |= hash == CANTEEN_COST;
            if (hash == KEY_ASSIGN) key_help = group;
            help_panel |= std::find(std::begin(HELP_PANELS), std::end(HELP_PANELS), hash) != std::end(HELP_PANELS);
        }
        if (jpn && std::find(std::begin(HELD_QUESTS), std::end(HELD_QUESTS), hash) != std::end(HELD_QUESTS)) {
            placed.emplace_back(group, HELD_QUESTS_BLOCK);
            continue;
        }
        if (jpn && (rd32(ctx, group + GROUP_FLAGS) & GROUP_SHOWN) &&
            std::find(std::begin(TOUCH_PAGE_GROUPS), std::end(TOUCH_PAGE_GROUPS), hash) != std::end(TOUCH_PAGE_GROUPS))
            touch_page = true;
        if (jpn && std::find(std::begin(TOWN_SETTINGS_GROUPS), std::end(TOWN_SETTINGS_GROUPS), hash) !=
                       std::end(TOWN_SETTINGS_GROUPS)) {
            placed.emplace_back(group, TOWN_SETTINGS_BLOCK);
            town_settings |= (rd32(ctx, group + GROUP_FLAGS) & GROUP_SHOWN) != 0;
            continue;
        }
        const int n = NameIndex(jpn && hash == 0x0202B801u ? 0xFA2EEEF5u : hash);
        if (n < 0 || Table::kNames[n].block == 0xFFFF) {
            if (jpn) unplaced.push_back(group);  // (moved only on a touch page)
            if (n < 0) continue;
        }
        if (rd32(ctx, group + GROUP_FLAGS) & GROUP_SHOWN) shown[n] = true;
        if (Table::kNames[n].block != 0xFFFF) placed.emplace_back(group, Table::kNames[n].block);
    }
    {
        const bool yes_no = rd8(ctx, PROMPT_OWNER + PROMPT_BOUND) != 0 && rd8(ctx, PROMPT_OWNER + PROMPT_KIND0) == 3 &&
                            rd8(ctx, PROMPT_OWNER + PROMPT_KIND1) == 6;
        if (const int n = NameIndex(PSEUDO_PROMPT); n >= 0) shown[n] = yes_no;
        // (2026-12-17, the player's picture: the Delete's message - a black box with its words mid-screen, the game's
        // top-screen window, not the yes / no box - came under the list's picture) While the guild quest list shows,
        // any other top-screen group drawing over the picture's place (4,60 - 234,180) counts as a box up too
        bool covered = false;
        if (jpn && held_quests) {
            static const u32 kNotBox[] = {
                0x6025639Fu, 0x6AE3E885u, 0x41947633u, 0x4FE7D074u, 0x537D5602u, 0xFD8508E7u, 0xD0E3AF63u,  // ui510
                0xEEBBF9F7u, 0x5547DCD4u, 0x2240EC42u, 0x3A59C5D9u, 0xAA4CB539u, 0xDD4B85AFu, 0x5969BF97u,
                0x58F49C97u, 0x8C55CD13u, 0xA45BBB3Fu, 0xBB49BDF8u,                                        // ui006
                QUEST_PAGE_ARROWS, 0x0FB36EDEu /* ui411_ticket_0 */, 0x44C3F6EBu /* ui014 */};
            static u32 said_hash = 0;
            u32 cover_hash = 0;
            Extent cover_box;
            for (u32 i = 0; i < count && !covered; ++i) {
                const u32 group = rd32(ctx, list + 4 * i);
                if (group == 0) continue;
                const u32 flags = rd32(ctx, group + GROUP_FLAGS);
                if (!(flags & GROUP_SHOWN) || ((flags & VIEW_MASK) >> VIEW_SHIFT) != VIEW_TOP) continue;
                const u32 hash = rd32(ctx, group);
                if (std::find(std::begin(kNotBox), std::end(kNotBox), hash) != std::end(kNotBox)) continue;
                if (std::find(std::begin(HELD_QUESTS), std::end(HELD_QUESTS), hash) != std::end(HELD_QUESTS)) continue;
                if (const auto it = notes.find(group); it != notes.end() && it->second.view &&
                                                       it->second.game_view != VIEW_TOP)
                    continue;  // (a touch-screen group this file sent up)
                const Extent e = GroupExtent(ctx, group, 200.0f);
                if (!e.ok || (e.x1 - e.x0 >= 360 && e.y1 - e.y0 >= 200)) continue;  // (none, or a whole-screen backdrop)
                const float w = std::min(e.x1, 234.0f) - std::max(e.x0, 4.0f), h = std::min(e.y1, 180.0f) - std::max(e.y0, 60.0f);
                if (w >= 40 && h >= 30) covered = true, cover_hash = hash, cover_box = e;
            }
            if (cover_hash != said_hash) {
                said_hash = cover_hash;
                static int logged = 0;
                if (logged++ < 50)
                    line += cover_hash ? fmt::format("{}one screen: over the guild quest list's picture: group {:08X} at "
                                                     "{:.0f},{:.0f}-{:.0f},{:.0f} (the picture hidden)",
                                                     line.empty() ? "" : "; ", cover_hash, cover_box.x0, cover_box.y0,
                                                     cover_box.x1, cover_box.y1)
                                       : fmt::format("{}one screen: nothing over the guild quest list's picture",
                                                     line.empty() ? "" : "; ");
            }
        }
        prompt_open.store(yes_no || covered, std::memory_order_relaxed);
        // (the log: the yes / no box's coming and going while the guild quest list shows, the first 50 times)
        static bool said = false;
        static int logged = 0;
        if (held_quests && yes_no != said && logged < 50) {
            ++logged;
            line += fmt::format("{}one screen: the guild quest list's yes / no box {}", line.empty() ? "" : "; ",
                                yes_no ? "up" : "gone");
        }
        if (held_quests) said = yes_no;
    }
    // (MH4N_ONESCREEN_TRACE=1: the log says when ui006's button kinds or their binding change, for the PC runner)
    static const bool trace = std::getenv("MH4N_ONESCREEN_TRACE") != nullptr;
    if (trace) {
        static u32 last_kinds = ~0u;
        const u32 kinds = rd8(ctx, PROMPT_OWNER + PROMPT_BOUND) << 16 | rd8(ctx, PROMPT_OWNER + PROMPT_KIND0) << 8 |
                          rd8(ctx, PROMPT_OWNER + PROMPT_KIND1);
        if (kinds != last_kinds) {
            last_kinds = kinds;
            line += fmt::format("{}one screen: ui006 kinds {} {} bound {}", line.empty() ? "" : "; ", kinds >> 8 & 0xFF,
                                kinds & 0xFF, kinds >> 16);
        }
    }
    if (const int n = NameIndex(PSEUDO_QUEST); n >= 0) {
        const u32 control = rd32(ctx, GAME_CONTROL);
        const u32 mode = control ? rd8(ctx, control + GAME_CONTROL_MODE) : 0;
        shown[n] = mode == 1 || mode == 5;
    }

    // the screen in force on each channel: the first whose rule holds
    int chosen[kChannels] = {-1, -1, -1};
    for (int s = 0; s < static_cast<int>(std::size(Table::kScreens)); ++s) {
        const Table::Screen& sc = Table::kScreens[s];
        if (sc.channel >= kChannels || chosen[sc.channel] >= 0) continue;
        if (Has(shown, sc.all_first, sc.all_count, true) &&
            (sc.any_count == 0 || Has(shown, sc.any_first, sc.any_count, false)) &&
            !Has(shown, sc.none_first, sc.none_count, false)) {
            chosen[sc.channel] = s;
        }
    }
    // (the log says which screens are in force when they change: the first 200 times, so a menu that goes back and forth
    // can't fill it)
    const std::string screens = fmt::format("{} {} {}", chosen[0], chosen[1], chosen[2]);
    if (screens != last_screens) {
        last_screens = screens;
        static int logged = 0;
        if ((line.empty() || trace) && logged < 200) {
            line += (line.empty() ? "" : "; ") + ("one screen: screens " + screens) +
                    (++logged == 200 ? " (no more of these)" : "");
        }
    }

    // (a group of no block placed on a touch page, and given back once it is gone: it stays in `placed` while a note of
    // ours is on it)
    for (const u32 group : unplaced) {
        const auto it = notes.find(group);
        if (touch_page || (it != notes.end() && (it->second.view || it->second.priority)))
            placed.emplace_back(group, TOUCH_PAGE_BLOCK);
    }
    // (the key help's rule: the table's "box with panels" in force on the description panel's channel)
    bool box_panels = false;
    if (chosen[2] >= 0) {
        const Table::Screen& sc = Table::kScreens[chosen[2]];
        box_panels = sc.any_count == 1 && Table::kNames[Table::kTerms[sc.any_first]].hash == BOX_PANELS_WHEN;
    }
    // (in a menu: its description panel shows, or the town's mini map does not - the pouch of the room's box has no
    // description panel; at the town's rest the touch screen is the map's page)
    const int map_name = NameIndex(TOWN_MINI_MAP);
    const bool map_shown = map_name >= 0 && shown[map_name];
    const bool key_help_wanted = jpn && key_help != 0 && (help_panel || !map_shown) && !touch_page;
    // its place, from its box on the touch screen (its own: ui006's groups are the touch screen's)
    Extent key_help_box;
    if (key_help_wanted) key_help_box = GroupExtent(ctx, key_help, 160.0f);
    const bool key_help_fits = key_help_wanted && key_help_box.ok && key_help_box.x1 - key_help_box.x0 < 320 &&
                               key_help_box.y1 - key_help_box.y0 < 200;
    const float key_help_top =
        key_help_fits ? KEY_HELP_FOOT - KEY_HELP_SCALE * (key_help_box.y1 - key_help_box.y0) : KEY_HELP_FOOT;
    const float key_help_right =
        key_help_fits ? KEY_HELP_LEFT + KEY_HELP_SCALE * (key_help_box.x1 - key_help_box.x0) : KEY_HELP_LEFT;
    bool key_help_moved = false;
    float column_top = key_help_top;  // (what the left column clears: the help's top, or the Reset order button's)
    u32 reset_order = 0;              // (the combining screen's Reset order button, placed over the help)
    {
        std::lock_guard lock(reset_box_mutex);
        reset_box_ok = false;
    }
    {
        static std::string said;
        const std::string now = key_help == 0 ? std::string()
                                : fmt::format("{} {} {} {} {} {}", help_panel, map_shown, touch_page, combine,
                                              key_help_box.ok, key_help_fits);
        if (now != said) {
            static int logged = 0;
            if (!now.empty() && logged++ < 100)
                line += fmt::format("{}one screen: keys' help shown (description panel {}, mini map {}, touch page {}, "
                                    "combining lists {}, its box {:.0f},{:.0f}-{:.0f},{:.0f}{})",
                                    line.empty() ? "" : "; ", help_panel, map_shown, touch_page, combine,
                                    key_help_box.x0, key_help_box.y0, key_help_box.x1, key_help_box.y1,
                                    key_help_fits ? "" : ", not moved");
            said = now;
        }
    }
    bool content_now = false;
    const u32 town_control = jpn ? rd32(ctx, GAME_CONTROL) : 0;
    // (out of quests: the town, and the save select before it - no game control there yet)
    const u32 town_mode = town_control != 0 ? rd8(ctx, town_control + GAME_CONTROL_MODE) : 0;
    const bool in_town = jpn && town_mode != 1 && town_mode != 5;
    for (const auto& [group, block] : placed) {
        const u32 hash = rd32(ctx, group);
        const bool own = block < 0;
        Place place = !own ? Table::kDefaults[block]
                      : block == TOWN_SETTINGS_BLOCK && town_settings
                          ? Place{static_cast<u8>(F_TOP | F_PRIORITY_ADD), 40, 0.75f, {-80.0f, -80.0f}, 30.0f}
                          : Place{F_KEEP, 0, 1.0f, {0.0f, 0.0f}, 0.0f};
        for (int c = 0; c < kChannels && !own; ++c) {
            if (chosen[c] < 0) continue;
            const Table::Screen& sc = Table::kScreens[chosen[c]];
            const Table::Entry* first = Table::kEntries + sc.entry_first;
            const Table::Entry* last = first + sc.entry_count;
            const auto* it = std::lower_bound(first, last, block,
                                              [](const Table::Entry& e, int b) { return e.block < b; });
            if (it != last && it->block == block) {
                place = it->place.flags & F_COMPOSE ? Compose(it->place, place) : it->place;
                if (jpn && chosen[c] == Table::kWeaponGuideScreen) {
                    switch (hash) {
                    case 0x0E5A039Eu: place.tx[0] = place.tx[1] = -86.7f; break;  // ui239_gaxe
                    case 0xA7C7750Cu: place.ty = -39.4f; break;                  // ui241_rod200
                    case 0x0398A3EDu: place.tx[0] = place.tx[1] = -87.4f; break;  // ui242_bowgun
                    }
                }
            }
        }
        // (MH4G: scripts/gear_jpn_menu.S's keep_lobby_player_panel) In a town the Gathering Hall's player list, while
        // the game shows it, stays on the touch screen at its own size and priority: the online hall's roster is read
        // there (the app closes the touch screen's corner over it: Hooks::Mh4gRosterVisible)
        if (jpn && hash == LOBBY_ROSTER_HASH && (rd32(ctx, group + GROUP_FLAGS) & GROUP_SHOWN)) {
            const u32 control = rd32(ctx, GAME_CONTROL);
            if (control != 0 && rd8(ctx, control + GAME_CONTROL_MODE) == MODE_TOWN) {
                place.flags = F_BOTTOM;
                roster_kept = true;
            }
        }
        Note& note = notes[group];
        if (note.hash != hash) note = Note{hash};
        const u32 flags = rd32(ctx, group + GROUP_FLAGS);
        const u32 view = (flags & VIEW_MASK) >> VIEW_SHIFT;
        if (!note.view || view != note.written_view) note.game_view = view;  // (the game's own, or it set it again)
        if (touch_page && note.game_view == VIEW_TOUCH)  // (a touch page: the touch screen's whole picture on the top one)
            place = Place{static_cast<u8>(F_TOP | F_PRIORITY_ADD), 60, 1.0f, {0.0f, 0.0f}, 0.0f};
        if (jpn && hash == QUEST_PAGE_ARROWS && quest_list) place = Place{F_HIDDEN, 0, 1.0f, {0.0f, 0.0f}, 0.0f};
        if (jpn && combine == 3 && hash == RESET_ORDER && !key_help_fits)
            place = Place{static_cast<u8>(F_TOP | F_PRIORITY_ADD), 80, 0.32f, {-142.7f, -142.7f}, 102.2f};
        if (jpn && combine == 3 && hash == KEY_ASSIGN && !key_help_fits)
            place = Place{static_cast<u8>(F_TOP | F_PRIORITY_ADD), 80, 0.5f, {-215.0f, -215.0f}, 89.0f};
        if (key_help_fits && group == key_help && (!(place.flags & F_TOP) || box_panels || combine == 3) &&
            !(place.flags & F_HIDDEN)) {
            // (top: s * (p - 160) + 200 + tx, s * (p - 120) + 120 + ty; its left at KEY_HELP_LEFT, its foot at
            // KEY_HELP_FOOT)
            const Extent& b = key_help_box;
            const float s = KEY_HELP_SCALE;
            const float tx = KEY_HELP_LEFT - 200.0f - s * (b.x0 - 160.0f);
            const float ty = KEY_HELP_FOOT - 120.0f - s * (b.y1 - 120.0f);
            place = Place{static_cast<u8>(F_TOP | F_PRIORITY_ADD), 80, s, {tx, tx}, ty};
            key_help_moved = true;
        }
        // (the combining screen: its Reset order button small just over the help, at its left)
        if (key_help_fits && combine == 3 && hash == RESET_ORDER && (flags & GROUP_SHOWN)) {
            const Extent b = GroupExtent(ctx, group, 160.0f);
            if (b.ok && b.x1 - b.x0 < 320 && b.y1 - b.y0 < 200) {
                const float s = RESET_ORDER_SCALE;
                const float foot = key_help_top - KEY_HELP_GAP;
                const float tx = KEY_HELP_LEFT - 200.0f - s * (b.x0 - 160.0f);
                const float ty = foot - 120.0f - s * (b.y1 - 120.0f);
                place = Place{static_cast<u8>(F_TOP | F_PRIORITY_ADD), 80, s, {tx, tx}, ty};
                reset_order = group;
                column_top = std::min(column_top, foot - s * (b.y1 - b.y0));
                std::lock_guard lock(reset_box_mutex);
                reset_box[0] = KEY_HELP_LEFT, reset_box[1] = foot - s * (b.y1 - b.y0);
                reset_box[2] = KEY_HELP_LEFT + s * (b.x1 - b.x0), reset_box[3] = foot;
                reset_box_ok = true;
            }
        }
        // (the held quests themselves stay on the touch screen: the game sets their screen again every frame, so the
        // app draws their picture on the top screen's left instead - touch.cpp's guild list. The info sheet beside it,
        // the top screen's own, drawn at the list's size at its right: its left edge at GUILD_SHEET_LEFT)
        if (jpn && held_quests && hash == GUILD_SHEET && (rd32(ctx, group + GROUP_FLAGS) & GROUP_SHOWN) &&
            note.game_view == VIEW_TOP) {
            const Extent b = GroupExtent(ctx, group, 200.0f);
            const bool fits = b.ok && b.x1 - b.x0 > 100 && b.x1 - b.x0 <= 400 && b.y1 - b.y0 > 100;
            const float x0 = fits ? b.x0 : 179.0f, ym = fits ? (b.y0 + b.y1) * 0.5f : 122.0f;
            const float s = GUILD_SCALE;
            const float tx = GUILD_SHEET_LEFT - 200.0f - s * (x0 - 200.0f), ty = -s * (ym - 120.0f);
            place = Place{static_cast<u8>(F_TOP | F_PRIORITY_ADD), 0, s, {tx, tx}, ty};
        }
        if (jpn && canteen_cost && hash == 0x5547DCD4u && (place.flags & F_TOP))
            place.tx[0] = place.tx[1] = 35.0f, place.ty = 52.3f;
        const bool ok_back =
            jpn && std::find(std::begin(OK_BACK_BUTTONS), std::end(OK_BACK_BUTTONS), hash) != std::end(OK_BACK_BUTTONS);
        if (ok_back && in_town && touch_content_up && !(place.flags & (F_TOP | F_HIDDEN)))
            place = Place{static_cast<u8>(F_TOP | F_PRIORITY_ADD), 59, 0.75f, {79.0f, 79.0f}, 26.0f};
        // (on the top screen over everything there: the canteen's cost sheet hid the Yes button)
        if (ok_back && (place.flags & F_TOP) && !(place.flags & F_PRIORITY_SET))
            place.flags |= F_PRIORITY_ADD, place.priority = std::max<int>(place.priority, 120);
        u32 want = note.game_view;
        if (place.flags & F_HIDDEN) {
            want = VIEW_NONE;
        } else if (place.flags & F_TOP) {
            want = VIEW_TOP;
            if (note.game_view == VIEW_TOUCH && (flags & GROUP_SHOWN) &&
                std::find(std::begin(NOT_CONTENT), std::end(NOT_CONTENT), hash) == std::end(NOT_CONTENT))
                content_now = true;
        } else if (place.flags & F_BOTTOM) {
            want = VIEW_TOUCH;
        }
        if (want != note.game_view) {
            if (view != want) {
                wr32(ctx, group + GROUP_FLAGS, (flags & ~VIEW_MASK) | want << VIEW_SHIFT);
                wr8(ctx, group + 0x42, 3);
            }
            note.view = true;
            note.written_view = want;
        } else {
            GiveBackView(ctx, group, note);
        }
        // the draw priority: the place's, or the game's plus the place's
        const u32 order = rd32(ctx, group + GROUP_ORDER);
        const u32 priority = (order & PRIORITY_MASK) >> PRIORITY_SHIFT;
        if (!note.priority || priority != note.written_priority) note.game_priority = priority;
        if (want == VIEW_TOP && (place.flags & (F_PRIORITY_SET | F_PRIORITY_ADD))) {
            const int wanted = place.flags & F_PRIORITY_SET ? place.priority
                                                            : static_cast<int>(note.game_priority) + place.priority;
            const u32 target = static_cast<u32>(std::clamp(wanted, 0, 0xFF));
            if (priority != target) {
                wr32(ctx, group + GROUP_ORDER, (order & ~PRIORITY_MASK) | target << PRIORITY_SHIFT);
                CallGame(ctx, FN_GROUP_CHANGED, group);
            }
            note.priority = true;
            note.written_priority = target;
        } else {
            GiveBackPriority(ctx, group, note);
        }
        // (MH4N_ONESCREEN_UNMOVED=<name hash>: that group is not moved, as when the draw has no room left for its
        // constants, for the PC runner)
        static const u32 unmoved_test = [] {
            const char* v = std::getenv("MH4N_ONESCREEN_UNMOVED");
            return v ? static_cast<u32>(std::strtoul(v, nullptr, 16)) : 0u;
        }();
        if (want == VIEW_TOP && (place.scale != 1.0f || place.tx[0] != 0 || place.tx[1] != 0 || place.ty != 0) &&
            (unmoved_test == 0 || rd32(ctx, group) != unmoved_test)) {
            const int own = note.game_view == VIEW_TOUCH ? 1 : 0;
            moves[group] = Move{place.scale, place.tx[own], place.ty};
        }
        if (want == VIEW_TOP && wide) cuts.insert(group);
        for (auto& [pane, h] : hidden) {
            if (h.group == group) h.seen = true;
        }
        if (want == VIEW_TOP) HidePanes(ctx, group);
    }
    touch_content_up = content_now;
    guild_list_shown.store(jpn && held_quests, std::memory_order_relaxed);
    if (key_help_moved)
        line += LeftColumnClear(ctx, list, count, key_help, reset_order, column_top, key_help_right, line.empty());
    else if (!key_help_said.empty()) key_help_said.clear();
    // the panes hidden before: shown again once their group is no longer on the top screen (forgotten if it is gone)
    for (auto it = hidden.begin(); it != hidden.end();) {
        Hidden& h = it->second;
        if (h.seen && h.kept) {
            h.seen = h.kept = false;
            ++it;
            continue;
        }
        if (h.seen) ShowAgain(ctx, it->first, h);
        it = hidden.erase(it);
    }
    if (line.empty() && !cut_line.empty()) line = std::move(cut_line), cut_line.clear();
    if (!unmoved_line.empty()) line += (line.empty() ? "" : "; ") + unmoved_line, unmoved_line.clear();
    return line;
}

void ObjectScissor(RCtx* ctx, u32 object, u32 draw, u32 screen) {
    Cut(ctx, draw, screen == 0 && cuts.count(object) != 0);
}

namespace {

/// `object` drawn with a copy of the pass's constants whose projection scales and moves it (`m`); false when there was
/// no room for one (it is then drawn where the game puts it).
bool Apply(RCtx* ctx, u32 object, u32 draw, const Move& m) {
    const u32 block = rd32(ctx, draw + CDRAW_VIEWPORT);
    const u32 game = swap.draw == draw && swap.ours != 0 && block == swap.ours ? swap.game : block;
    const u32 shader = rd32(ctx, draw + CDRAW_SHADER);
    const u32 layout = shader ? rd32(ctx, shader + SHADER_VIEWPORT_LAYOUT) : 0;
    const u32 size = layout ? ((rd32(ctx, layout + 0x14) & 0xFFFF) * 4 + 15) & ~15u : 0;
    u32 at = rd32(ctx, draw + CDRAW_ROOM);
    u32 end = rd32(ctx, draw + CDRAW_ROOM_END);
    const auto words_xor = [&](u32 from) {
        u32 x = 0;
        for (u32 i = 0; i < size; i += 4) x ^= rd32(ctx, from + i) * (i + 1);
        return x;
    };
    // a copy made this frame for the same pass constants and the same move: shared (it lies below the room's next
    // free byte, in the same room, and nothing wrote over it)
    for (const Copy& c : copies) {
        if (c.draw == draw && c.game == game && c.end == end && c.scale == m.scale && c.tx == m.tx && c.ty == m.ty &&
            c.at + size <= at && size >= (PROJ + 16) * 4 && size <= 0x400 && words_xor(c.at) == c.check) {
            wr32(ctx, draw + CDRAW_VIEWPORT, c.at);
            wr32(ctx, draw + CDRAW_DIRTY, rd32(ctx, draw + CDRAW_DIRTY) | 1);
            swap = Swap{draw, game, c.at};
            return true;
        }
    }
    // (only where the library knows the function's address: a library of another version made before the port listed
    // it has none, and USA v1.3.0's would be another function there)
    const auto& table = GameAddressTable();
    const bool room_more_known =
        table.empty() || std::binary_search(table.begin(), table.end(),
                                            std::make_pair(FN_ROOM_MORE.Usa(), GameAddress(FN_ROOM_MORE.Usa())));
    if (room_more_known && game != 0 && size >= (PROJ + 16) * 4 && size <= 0x400 && at + size > end) {
        // the room is full: a new one, as the game takes one for its own constants (the copies of this frame in the
        // full room stay where they are; this room's are made anew)
        CallGame(ctx, FN_ROOM_MORE, draw, size);
        at = rd32(ctx, draw + CDRAW_ROOM);
        end = rd32(ctx, draw + CDRAW_ROOM_END);
        static bool refill_logged = false;
        if (!refill_logged) {
            refill_logged = true;
            unmoved_line = fmt::format("one screen: the draw's constant room was full: a new one from the game's "
                                       "allocator, {:08X}..{:08X}", at, end);
        }
    }
    if (game == 0 || size < (PROJ + 16) * 4 || size > 0x400 || at == 0 || at + size > end) {
        // (no room: drawn where the game puts it this frame; the log says so for the first few groups)
        if (unmoved.size() < 8 && unmoved.insert(rd32(ctx, object)).second) {
            unmoved_line = fmt::format("one screen: group {:08X} drawn unmoved (constants {:08X}, size {:#x}, room "
                                       "{:08X}..{:08X})", rd32(ctx, object), game, size, at, end);
        }
        return false;
    }
    wr32(ctx, draw + CDRAW_ROOM, at + size);
    for (u32 i = 0; i < size; i += 4) wr32(ctx, at + i, rd32(ctx, game + i));
    // pixels p of the top screen go to scale * (p - centre) + centre + (tx, ty): the projection's two rows scaled,
    // then moved (its x row is the screen's height, up; its y row the screen's width, to the left)
    const float m00 = F(ctx, game + 4 * (PROJ + 0)), m11 = F(ctx, game + 4 * (PROJ + 5));
    for (u32 column = 0; column < 4; ++column) {
        for (u32 row = 0; row < 2; ++row) {
            const u32 a = at + 4 * (PROJ + 4 * column + row);
            WF(ctx, a, F(ctx, a) * m.scale);
        }
    }
    WF(ctx, at + 4 * (PROJ + 12), F(ctx, at + 4 * (PROJ + 12)) - m.ty * m00);
    WF(ctx, at + 4 * (PROJ + 13), F(ctx, at + 4 * (PROJ + 13)) - m.tx * m11);
    wr32(ctx, draw + CDRAW_VIEWPORT, at);
    wr32(ctx, draw + CDRAW_DIRTY, rd32(ctx, draw + CDRAW_DIRTY) | 1);
    swap = Swap{draw, game, at};
    if (copies.size() < 64) copies.push_back(Copy{draw, game, end, m.scale, m.tx, m.ty, at, words_xor(at)});
    return true;
}

}  // namespace

void ObjectConstants(RCtx* ctx, u32 object, u32 draw, u32 constants, u32 screen) {
    if (constants != 0 && places_seen.size() < 1024)
        places_seen[object] = GroupPlace{PlaceFloat(ctx, constants), PlaceFloat(ctx, constants + 4)};
    const u32 block = rd32(ctx, draw + CDRAW_VIEWPORT);
    const auto it = screen == 0 ? moves.find(object) : moves.end();
    if (it == moves.end()) {
        if (swap.ours != 0 && swap.draw == draw && block == swap.ours) {  // the pass's own constants again
            wr32(ctx, draw + CDRAW_VIEWPORT, swap.game);
            wr32(ctx, draw + CDRAW_DIRTY, rd32(ctx, draw + CDRAW_DIRTY) | 1);
        }
        return;
    }
    const Move& m = it->second;
    if (Apply(ctx, object, draw, m) && move_observer) move_observer(ctx, object, m.scale, m.tx, m.ty);
}

void SetMoveObserver(MoveObserver observer) {
    move_observer = observer;
}

bool LobbyRosterKept() {
    return roster_kept;
}

#ifndef __ANDROID__
bool FromTouchScreen(u32 object) {
    const auto it = notes.find(object);
    return it != notes.end() && it->second.view && it->second.game_view == VIEW_TOUCH &&
           it->second.written_view == VIEW_TOP;
}
#endif

bool PromptOpen() {
    return prompt_open.load(std::memory_order_relaxed);
}

bool GuildListShown() {
    return guild_list_shown.load(std::memory_order_relaxed);
}

bool ResetOrderBox(float box[4]) {
    std::lock_guard lock(reset_box_mutex);
    if (reset_box_ok) std::copy(reset_box, reset_box + 4, box);
    return reset_box_ok;
}

bool Placed(u32 object) {
    return moves.count(object) != 0;
}

bool ScaleObject(RCtx* ctx, u32 object, u32 draw, float scale, float tx, float ty) {
    if (moves.count(object) != 0 || (scale == 1.0f && tx == 0 && ty == 0)) return false;
    return Apply(ctx, object, draw, Move{scale, tx, ty});
}

}  // namespace Port::OneScreen
