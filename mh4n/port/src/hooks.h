// Native code around game functions: the port's hooks on the hook points that the code
// library was recompiled with (config/hooks.txt).
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "platform.h"

struct RCodeInfo;

namespace Port::Hooks {

/// Gives the hooks the platform they run on (see platform.h). Call it once, before Install, and
/// keep the platform alive for as long as the hooks can run. Hooks installed without one log
/// nowhere and change nothing outside the guest.
void SetPlatform(Platform* platform);

/// Installs the port's hooks on a freshly loaded code library. Options come from
/// "mh4u.ini" in the platform's user directory (`key = value` lines: fps, widescreen,
/// trace_frames), and environment variables override them (MH4U_FPS, MH4U_WIDESCREEN,
/// MH4U_TRACE_FRAMES). Returns lines for the log: options in effect and hooks the library
/// has no hook point for (it was built with an older hooks.txt).
std::vector<std::string> Install(const RCodeInfo& info);

/// The frontend's surface shape, called before Install: the `widescreen = match` option
/// takes it (the Android app passes its whole screen; the desktop app passes its window).
/// Without it, match resolves to off and the log says so.
void SetWindowSize(std::uint32_t width, std::uint32_t height);

/// The part of the top screen's picture the frontend shows now, a fraction of its width centred (1 or 0: all of it):
/// the PC app's window made narrower than the shape the game started with shows the middle of the wide picture, and the
/// hunting HUD's sides (hud_edges) go to the edges of that part from the next frame on. Any thread.
void SetShownWidth(float fraction);

/// Changes one of the options above while the game runs (the runner's --set, for tests: one
/// player of a session at another frame rate once everyone is in, say; the app's in-game
/// menu). Only options that the hooks read as the game runs can change: fps, refresh_rate,
/// dither, render_flags_set, render_flags_clear, kick, target, skip, skip_panel, skip_hint,
/// touch_overlay, quest_overlay, target_overlay (these redo the screen layout at once),
/// hud_edges, single_screen, the screen filters (bloom, motion_blur, depth_of_field, radial_blur, haze) and
/// the trace_* options. Call it on the emulation thread. Returns false for any other key.
bool SetOption(const std::string& key, const std::string& value);

/// Whether the game offers to skip the wait after a quest is complete (the 20 seconds before
/// the return, while the touch screen's kick button reads "Skip"): worked out once a frame on
/// the emulation thread, safe to read from any thread.
bool SkipOffered();

/// The 3DS button that skips (mh4u.ini's skip: "ZR", ...), or "" when none.
std::string SkipButton();

/// The 3DS buttons held together to end the wait after a quest (mh4u.ini's skip_end:
/// "ZL+ZR", ...), or "" when none.
std::string SkipEndButtons();

/// How much of the hold of those buttons is done, 0..1 (1 once the player has asked).
float EndSkipHold();

/// Whether this player has asked to end the wait (the hold done); the wait ends once every
/// port console in the session has (NetSync::EndSkipPending names those that haven't).
bool EndSkipRequested();

/// mh4u.ini's skip_hint: 0 no hint on the screen while the skip is offered, 1 a hint, 2 a
/// flashing one.
int SkipHint();

/// In quests, switches the touch overlay between the map alone (quest_overlay) and the whole
/// touch screen (for the chat or the item shortcuts), until switched back. Safe to call from
/// any thread; it takes effect a moment later.
void ToggleQuestMap();

/// quick_items (1.0.1.1): whether the app shows the quest's item shortcuts panel on the main screen (GameState's
/// items_slot says where it is while it shows). Any thread.
bool QuickItemsOn();

/// The app's mouse camera: a turn to add, in degrees (to the right, up), taken by the camera's
/// input hook the next time the game turns the camera by its buttons. Safe from any thread.
void AddCameraTurn(float yaw_degrees, float pitch_degrees);
/// Whether that hook ran in the last moment (the game is in a camera the mouse can turn): the
/// app uses the C-stick's way otherwise.
bool CameraTurnActive();
/// A turn not taken yet is dropped (the mouse stopped being the camera).
void ClearCameraTurn();
/// (MH4G, PC) The mouse's aim with a bow or bowgun: a turn in degrees (to the right, up) added to the hunter's aim
/// while it aims (AimActive). Any thread.
void AddAimTurn(float yaw_degrees, float pitch_degrees);
bool AimActive();
/// [Mouse] MouseAim (the PC): the bow's and bowguns' mouse aim on or off (off: the game's own aim, untouched).
void SetMouseAim(bool on);

/// The app's ZL and ZR held (a controller's triggers, the touch controls' kick and target buttons), for the port's
/// own buttons (kick, target, skip, skip_end): the game reads ZL and ZR only from the Circle Pad Pro, with its option
/// on, and without it these are how the port's buttons see them. The game's own use of them is unchanged. Any thread.
void SetHostTriggers(bool zl, bool zr);

/// The lock-on (the app's long press on L, a controller's right stick click): while on, the quest
/// camera turns toward the Target Cam's monster, else the nearest large one in the hunter's area,
/// every frame, eased; a turn by hand stops it for a moment. Safe from any thread.
void SetLockOn(bool on);
bool LockOn();
/// Whether it is on and the camera followed a monster in the last moment (for the app's light).
bool LockOnFollowing();
/// The Target Cam's monster as the hunt camera saw it last: 1.., 0 none, -1 not seen yet (not in a hunt).
int TargetCamMonster();

/// The app's swipe on the item bar: turns the bar `steps` items (> 0 to the right, as L+A does; < 0 to the left, as L+Y),
/// one a frame, by the game's own step (the touch screen's swipe on the bar), without L, which also turns the camera
/// behind the hunter. Taken while the bar is on the screen and the hunter may pick an item; a step that can't be taken
/// waits a moment and is dropped. A few wait at most. Safe from any thread.
void ScrollItemBar(int steps);
/// (MH4G, the PC's item wheel) The pouch slot (0-23, GameState::pouch_item) selected on the item bar at the next frame
/// the hunter may pick an item (as ScrollItemBar's steps; dropped after a moment it can't), if it holds an item.
void PickItemSlot(int slot);
/// One more each time PickItemSlot's slot was selected (the app then presses the item's button).
std::uint32_t ItemPicked();
/// The app's finger held on the item bar: the bar open, its neighbours shown, as while L is held (without L). Any thread.
void HoldItemBarOpen(bool open);
/// (the PC's mouse wheel on the item bar) The bar open the same way (its neighbours shown) for `ms` from now, while it is
/// on the screen: each step of the wheel calls it again, so the expanded bar stays up a moment after the last. 0 closes it
/// at once (another button pressed). Any thread.
void ShowItemBarNeighbours(int ms);

/// A tap on the target camera (the app's tap on its icon, which the single-screen mod puts on the top screen): what the
/// touch screen's panel does with a tap (one monster: on and off; two: the first, the second, off). In a hunt, at the
/// next frame. Any thread.
void TapTargetCamera();
/// (MH4G, the PC's hunt HUD) Takes a hunt's big touch panel (the combine list) away, as its own way back does (the quest
/// HUD's panel state 2 to 3)
void CloseHuntBigPanel();
/// (MH4G) Opens a hunt's big touch panel of `type` (11: the combine list) as its small panel's tap does (QuestHud::
/// updatePanels 0x00b7cd64: the panel state 2, the slot, the type), whether or not the layout has that small panel
void OpenHuntBigPanel(int type);

/// The parts of the hunting HUD the player can move (the app's layout editor; hud_<key> = dx dy in mh4u.ini, top-screen
/// pixels to the right and down): the clock, the health and stamina bars, the sharpness, the name plates, the area's
/// map, the target camera (the single-screen mod's) and the item bar, in that order.
constexpr int HUD_PART_COUNT = 7;
/// The part's key: "clock", "bars", "sharpness", "party", "map", "target", "items".
const char* HudPartKey(int part);

/// What the game is doing, for the app's touch controls (docs/research/game-state.md): worked out
/// from the game's memory once a frame on the emulation thread (after the main loop's frame), a
/// copy safe to take from any thread. -1 is "not known" (another version of the game, a place no
/// rule covers yet): the app keeps its own choice then.
struct GameState {
    enum Place { PLACE_UNKNOWN = -1, PLACE_OTHER, PLACE_TOWN, PLACE_QUEST };
    int place = PLACE_UNKNOWN;  // the area on top: a town (the villages and the Gathering Hall), a
                                // quest, or another (the title, the creation, the Arena's equipment)
    int town_panel = -1;        // in a town: the touch screen's page (cLbMain+0x172d5): 2 the town map,
                                // 18 Hunters for Hire, 5 Guild Cards, 8 Gestures, 11 Friends, 0 a page
                                // inside those (docs/research/game-state.md); -1 not known
    int menu = -1;              // 1 a menu or a window of the game's has the buttons (the START menu,
                                // a talk, the World Map, a list), 0 the hunter is played
    int front_end = 0;          // 1 the intro and the title, the choice of a save, the character's
                                // creation (lists the stick moves through: no menu pad there)
    int weapon = -1;            // in a quest: the hunter's class, uWeaponNN in the game's weapon
                                // numbers (1 the sword and shield, 4 the bowguns, 10 the bow)
    int weapon_drawn = -1;      // in a quest: 1 the weapon is out, 0 sheathed
    int action = -1;            // in a quest: the hunter's action (hunter+0x244, the hunter's virtual 33: 0x43
                                // standing, 0x42 and 0x04 running, 0x05xx a sword and shield's drawn moves...)
    int aim_reticle = 0;        // (PC) the player aims a bow or a bowgun: the crosshair in the top screen's middle
    int ranged = 0;             // 1 a bow, 2 a bowgun (light or heavy), 0 anything else
    int bow_type = 0;           // in a quest: the game's Bow Controls, 1 R draws and shoots (X the aiming mode), 0 X
                                // draws and shoots (R aims)
    int item_bar_shown = -1;    // 1 the item bar is drawn at item_bar, 0 it isn't, -1 not known
    float item_bar[4] = {};     // left, top, right, bottom: fractions of the top screen's picture
    int top_width = 400;        // the top screen's picture in the game's pixels (wider with wide_render)
    int items_slot = -1;        // quick_items (1.0.1.1): the quest's item shortcuts panel the app shows on the main
                                // screen: its touch-panel slot (0-2 the left column from the top, 3-5 the right one)
                                // while a quest's small panels are up, -1 none (no such panel in the player's layout,
                                // the quest menu or a big panel on the touch screen, out of quests, the option off)
    int items_wide = 0;         // 1 the panel's wide form: that slot and the one beside it (slot + 3)
    int touch_items_slot = -1;  // the same panel on the touch screen now whatever quick_items says (the PC's keys tap
    int touch_items_wide = 0;   // its items): its slot while a quest's small panels are up, -1 none; its wide form
    // (MH4G, the PC's hunt HUD: the touch screen's small panels shown on the top screen) 1 while a hunt's small touch
    // panels are up (the HUD hunting, no big panel, no menu); each slot's panel type (QuestHud's +0x7a: 13 the target
    // camera, 14 the kick, 16 / 17 the item shortcuts, 6 the map; 0 none or covered by the slot above / beside it)
    int hunt_panels = 0;
    int hunt_big_panel = 0;     // 1 while a hunt's big touch panel is up (the combine list, the big map...): touch only
    int panel_types[6] = {};
    int large_monsters = 0;     // the quest's large monsters (the target camera's cycle), 0 not known
    int target_monster = 0;     // the target camera's: 0 off, n the n-th large monster
    std::uint32_t frame = 0;    // the game's frame counter when this was worked out
    int item_slot = -1;         // (MH4G) in a quest: the item bar's pouch slot (44: no item), -1 not known
    std::uint16_t pouch_item[24] = {}, pouch_count[24] = {};
    std::int8_t shortcut_slot[4] = {-1, -1, -1, -1};  // (MH4G) their slots on the item bar (0-45: the pouch, then the
                                                     // ammo's and the special items'), -1 none
    std::int16_t shortcut_count[4] = {};     // (MH4G) how many: -1 the game's endless ones (its item table's +2 bit 0x40)
    std::uint8_t shortcut_icon[4] = {};      // (MH4G) their icons: a large cell of the icon sheet (the item table's +4)
    std::uint32_t shortcut_color[4] = {};    // (MH4G) and the tint the game gives it (RGBA, red the low byte; 0 none known)
    std::uint16_t shortcut_items[4] = {};  // (MH4G) the item shortcuts' four (the wide panel's), 0 none  // (MH4G) in a quest: the pouch's items (0 empty)
    struct HudPart {
        int shown = 0;          // 1 drawn in the last frames
        int seen = 0;           // drawn at least once since the game started
        float rect[4] = {};     // its art where it is drawn (or, not shown, would be): left, top, right, bottom,
                                // fractions of the top screen's picture
        float offset[2] = {};   // the player's offset (hud_<key>) it is drawn with, top-screen pixels
        // (1.0.2) the size it is drawn at (hud_size times its own), toward `anchor` (fractions of the top screen's
        // picture, where it is now), and hidden (1: off the screen, shown 0; rect is where it would be)
        float scale = 1.0f;
        float anchor[2] = {};
        int hidden = 0;
    };
    HudPart hud[HUD_PART_COUNT];  // HudPartKey's order
};
GameState CurrentGameState();

#ifndef __ANDROID__
/// (the PC app's Discord Rich Presence, presence.cpp) the area map's layout the top screen drew last: ui<n>, the map's
/// stage + 280 for most (ui281 the Ancestral Steppe; presence.cpp StageOfLayout), -1 none since ClearMapLayout. Any thread.
int MapLayoutSeen();
void ClearMapLayout();
#endif

/// How many of the port's hook points the code library loaded last didn't have (it was built
/// with an older config/hooks.txt, so the options behind them don't work until it is rebuilt).
int MissingHookPoints();

/// The touch_overlay option: "top-right 30 85" (corner, height in % of the window's, opacity
/// in %), "on" (top right, 30%, 85%) or "off".
ScreenOverlay ParseOverlay(std::string value);

/// The quest's touch panels: six slots of 160x68 touch-screen pixels under a 36-pixel bar, in
/// two columns of three. The map takes two slots one above the other, the target camera one.
constexpr int PANEL_SLOT_WIDTH = 160, PANEL_SLOT_HEIGHT = 68, PANEL_SLOTS_TOP = 36;

/// A touch panel shown on its own over the game in a quest (the map, the target camera):
/// whether it is, its height as a fraction of the window's (0: at the touch overlay's scale)
/// and, when `placed`, where: x and y from 0 (its left or top edge at the window's) to 1 (its
/// right or bottom edge at the window's), fractions of the room the window leaves beside and
/// above it, so that it stays in the window at any size. Not placed, the map goes in the touch
/// overlay's corner and the target camera right under the map (over it if there is no room).
struct PanelView {
    bool on = false;
    float height = 0.0f;
    bool placed = false;
    float x = 1.0f, y = 0.0f;
};

/// The quest_overlay option: "map" (while a quest's touch panels are up, the touch overlay
/// shows the map panel alone, at its own scale), "map 40" (the map 40% of the window's
/// height), "map 40 at 100 0" (and at x = 100%, y = 0%: the top-right corner) or "off".
PanelView ParseQuestOverlay(std::string value);
/// The target_overlay option: "on" (with the map, the target camera panel in a view of its
/// own beside it), "on 12" (12% of the window's height), "on 12 at 100 20" or "off".
PanelView ParseTargetOverlay(std::string value);
/// The options' text for these ("map 40 at 100 0", "on", "off"), numbers to 0.1%.
std::string FormatQuestOverlay(const PanelView& map);
std::string FormatTargetOverlay(const PanelView& target);

/// Where a panel's view goes in the end: its height (a fraction of the window's) and its place
/// (as PanelView's x and y).
struct Placement {
    float height = 0.0f, x = 1.0f, y = 0.0f;
};
Placement MapPlacement(const ScreenOverlay& touch, const PanelView& map);
Placement TargetPlacement(const ScreenOverlay& touch, const PanelView& map,
                          const PanelView& target);

/// The touch overlay `touch` cut down to the quest's map in touch-panel slot `map_slot` (0-2
/// the left column from the top, 3-5 the right one), placed as `map` says, and with
/// `target_slot` >= 0 the target camera panel in that slot as a further view placed as
/// `target` says.
ScreenOverlay QuestOverlay(const ScreenOverlay& touch, int map_slot, const PanelView& map,
                           int target_slot = -1, const PanelView& target = {});

/// The app's layout editor: while on, the touch overlay shows the map and the target camera
/// as in a quest (in the slots a quest last had them, else the default panel layout's), even
/// outside quests. Call it on the emulation thread.
void SetLayoutEditing(bool on);

/// What the touch overlay shows in a quest (quest_overlay), worked out once a frame. The map
/// alone while the quest's small touch panels are up; the whole touch screen while the quest
/// menu or a big panel is on it (both take taps), when the panels have no map, and once the
/// panels have been gone from the touch screen for a while (the quest is over). Through
/// shorter breaks, a change of area or a cutscene, and while someone talks (the panels stay
/// on the touch screen but don't run), it keeps what it shows, so that the corner doesn't jump
/// between the two. A change shows once it has lasted a moment. Times are emulated seconds,
/// so the frame rate makes no difference.
class QuestOverlayChoice {
public:
    static constexpr double SETTLE = 0.1;  // a change shows once it has lasted this long
    static constexpr double HOLD = 5.0;    // without the panels this long: out of the quest
    static constexpr int FREE = -2;        // `forced`: no slot forced

    /// One frame at `time`: `panels` whether the small panels ran, with the map in `map_slot`
    /// (-1 none); `map_drawn` whether the map panel was drawn on the touch screen all the same;
    /// `touch_ui` whether the quest menu or a big panel was up. `forced` overrides the choice
    /// (-1: the whole touch screen). Returns true when Shown() changes.
    bool Update(double time, bool panels, int map_slot, bool map_drawn, bool touch_ui, int forced = FREE);

    /// The map's slot the overlay shows, or -1 for the whole touch screen.
    int Shown() const {
        return shown;
    }

private:
    int shown = -1;
    int next = -1;           // what the frames since `next_since` asked for
    double next_since = 0;
    bool panels_seen = false;
    double panels_last = 0;  // when the small panels last ran or were drawn
};

// ── MH4G (the Japanese 1.2 game with the Chinese patch, title 000400000011D700) ──
// The menus' adapters that the Android release adds to its host (scripts/gear_jpn_menu.S, gear_jpn_touch.c), here for
// every build. Each is off (false) for any other game.

/// The running code library is MH4G's Japanese 1.2 (Install: its title and its code's CRC): its adapters are on.
bool Mh4gMenus();

/// (jpn_touch_event) A short tap at (x, y), the top screen's 400 x 240 pixels, while a menu is open in single-screen mode:
/// if it is on one of the touch screen's quest lists (the counter's, the board's) or ui006's three buttons, drawn on the
/// top screen this frame, the place of that tap on the touch screen (320 x 240) in `touch_x`, `touch_y`, and true.
bool Mh4gTopTap(float x, float y, int* touch_x, int* touch_y);

/// (the PC's menu mouse) An entry of one of the touch screen's menus under the pointer.
struct MenuHit {
    int group = -1;              // the menu group's index (hooks.cpp's MENU_GROUPS)
    int cell = -1;               // the entry in it (row by row), -1: the group's entries are not known (its grid)
    bool button = false;         // ui006's buttons: a tap presses it (no selection: no hover)
    int touch_x = 0, touch_y = 0;  // where the stylus goes on the touch screen (320 x 240): the cell's middle if known
};
/// While a menu is open, the menu entry at (x, y): screen 0 the top screen's 400 x 240 pixels (a touch-screen menu moved
/// there by single-screen mode), 1 the touch screen's 320 x 240 (a menu the game draws there). Ui006's buttons, the
/// quest lists and the other navigable menus (the boxes, the shops, the Smithy, the canteen, the equipment sets), as
/// drawn the last frame; false on none (a point on a known grid but on no cell is none too).
bool Mh4gMenuAt(int screen, float x, float y, MenuHit* hit);

#ifndef __ANDROID__
/// (the PC's menu mouse, the free pointer on the top screen) A touch-screen group single-screen mode drew on the top
/// screen the last frame (moved or not), under the top screen's (x, y) (400 x 240): the stylus's place on the touch
/// screen (320 x 240) through that group's own projection, inverted. `scale`, `tx`, `ty` are that projection (a drag
/// goes on through it: touch = 160 + (x - 200 - tx) / scale, 120 + (y - 120 - ty) / scale, Mh4gProjectedToTouch).
struct ProjectedTouch {
    std::uint32_t group = 0;     // the group's name hash
    int touch_x = 0, touch_y = 0;
    float scale = 1, tx = 0, ty = 0;
};
bool Mh4gProjectedTouchAt(float x, float y, ProjectedTouch* hit);
/// A point of the top screen to the touch screen through a ProjectedTouch's projection (clamped to 320 x 240).
void Mh4gProjectedToTouch(const ProjectedTouch& p, float x, float y, int* touch_x, int* touch_y);

/// (the PC's menu mouse) A left click at the top screen's (x, y) on a menu the game draws there: its entries (the
/// repeated row or cell panes of the list under the pointer) and the cursor's (the highlight pane over one of them, or the
/// one entry that shows a pane the others hide), read from the panes drawn the last frame. kind: CLICK_A (no entry under
/// the pointer, or the menu could not be read: press A, as before; the group's panes go to the log once), CLICK_CHOOSE (the
/// entry the cursor is on: A), CLICK_MOVE (another entry: `down` D-pad presses down (< 0 up), `right` right (< 0 left)).
enum : int { CLICK_A = 0, CLICK_CHOOSE = 1, CLICK_MOVE = 2 };
struct MenuClick {
    int kind = CLICK_A;
    int down = 0, right = 0;
    std::uint32_t group = 0;     // the list's group (name hash), 0: none
    int entry = -1, cursor = -1; // row by row
    int rows = 0, cols = 0;
    float x0 = 0, y0 = 0, x1 = 0, y1 = 0;  // the entry's rect on the top screen (entry >= 0): the hover acts only inside it
};
MenuClick Mh4gMenuClick(float x, float y);

/// (the PC's menu wheel) Whether the menus the game drew on the top screen the last frame show an L or R button's icon
/// (a list that pages with L / R): 1 yes (`group`: the group showing it), 0 no, -1 unknown (no menu's groups noted, or
/// not MH4G). Cheap: read once a frame on the game's thread. Not calibrated yet against the game (hooks.cpp LR_PANES).
int Mh4gMenuShowsLR(std::uint32_t* group = nullptr);

/// (the PC's fast menu cursor) The menu mouse learns, on the game's thread, the variable each top-screen list keeps its
/// cursor in (the guest memory whose value follows the cursor's entry through single D-pad steps, the keys' or the
/// hover's), and keeps what it learned in `learned_path` (menus_learned.txt in the app's home; read at once). Once a
/// list's is known, Mh4gMenuJump puts the cursor next to the entry hovered and one real D-pad press takes it there.
void Mh4gMenuCursorFile(const std::string& learned_path);
/// Each app frame: the option ([Mouse] FastMenuCursor) and the menu mouse engaged. Off: no learning, no jump.
void Mh4gFastMenuCursor(bool on);
/// A learned variable for this list (group hash, rows x cols as Mh4gMenuClick read them), not marked bad.
bool Mh4gMenuJumpKnown(std::uint32_t group, int rows, int cols);
/// Asks for a jump of the cursor, settled on `cursor`, to `target` (row by row): true when the game's thread takes it
/// (then poll Mh4gMenuJumpPoll each app frame and queue no presses until it says), false: step instead.
bool Mh4gMenuJump(std::uint32_t group, int rows, int cols, int cursor, int target);
enum : int { JUMP_IDLE = 0, JUMP_WAIT = 1, JUMP_PRESS = 2, JUMP_FAILED = 3 };
/// The jump asked: JUMP_WAIT (not written yet), JUMP_PRESS once (the variable written: queue this one D-pad press,
/// `down` (< 0 up) or `right` (< 0 left), now), JUMP_FAILED once (nothing written: step), JUMP_IDLE (none going).
int Mh4gMenuJumpPoll(int* down, int* right);

/// (the PC's menu dump, F8: DumpMenu) While a menu is open, asks for a dump of the next frame's layout groups on either
/// screen (their constants, moves, panes' raw bytes and the rects read from them, and the menu mouse's reading at the
/// top screen's (x, y), 400 x 240; outside it: none). False when no menu is open (nothing asked).
bool Mh4gRequestMenuDump(float x, float y, bool any = false);  // (any: with no menu open too, the watch mode's)
/// (the PC's watch mode) The layout groups shown on either screen the last frame (name hash, the high bit flipped for the
/// touch screen's), sorted, and a signature of the set: it changes when a screen's content does.
std::uint64_t Mh4gSceneGroups(std::vector<std::uint32_t>* groups = nullptr);
/// The dump's text, once it is written (true once for each dump asked).
bool Mh4gTakeMenuDump(std::string* text);
/// (the PC's hunt HUD) The touch screen's top bar's right button, as of the last frame: 1 the Special Attack (weapon
/// drawn), 2 the kick (sheathed), 0 neither (no bar, or a big panel's Close)
int Mh4gSpecialAttackShown();
#endif

/// (keep_lobby_player_panel) The Gathering Hall's player list is kept on the touch screen now (single-screen mode): the
/// app closes the touch screen's corner over the picture while it is (ui.h's ui_bottom_wanted_lobby).
bool Mh4gRosterVisible();

} // namespace Port::Hooks
