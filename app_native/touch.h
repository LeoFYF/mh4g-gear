// Touch controls for phones in the Monster Hunter style (touch.cpp, from the MHGU port's runtime/touch.cpp): a fixed
// stick on the left, the camera turned by dragging anywhere else, and the 3DS's buttons round the right thumb.
// Everything here runs on the app's main thread (ui.cpp calls it from ui_event and ui_frame).
#pragma once
#include <SDL3/SDL.h>

#include <cstdint>
#include <string>

#include "ui.h"

// Once, after ImGui's context exists: the layout file (<data_dir>/touch_layout.txt) is read on the first event or frame.
void touch_init(SDL_Renderer* renderer, const std::string& data_dir);
// A finger event: true when it is the controls' (a finger on the touch screen's corner never is: the game's).
bool touch_event(const SDL_Event& e, const UiScreens& screens);
// Each frame, inside ImGui's frame: works out this frame's input (added to `out`) and draws the controls on the
// background draw list, in ImGui's display units (`width`, `height`: the window's pixels, as the fingers are).
void touch_frame(int width, int height, const UiScreens& screens, bool controller, UiInput& out);
// Every finger gone (the app went to the background: their ups will not come).
void touch_reset();
// The touch controls' vibration for a pressed control (town.cpp's plates too)
void touch_haptic_tap();
// What android_main.cpp knows of the game (ui_set_game_state). (The game's frame counter, for how long a quick tap is
// held, touch.cpp reads itself: a screen sink of its own on the display, registered as a boot step.)
void touch_set_game_state(const UiGameState& state);
// A controller's button for the touch controls (the right stick click: the lock-on); true when it took it.
bool touch_pad_button(const SDL_Event& e);
// A key's or the mouse's for the touch controls (controls.cpp, [Keybinds]): the right stick's click as the lock-on, and a
// step of the item bar (-1 the item on the left, 1 the one on the right; the mouse's wheel by default), as a swipe on it
void touch_lock_key();
void touch_item_key(int dir);
// A mouse's left click at click_ns (its event's timestamp) whose finger (SDL makes one of each left click, just before it)
// landed on the game's picture: no touch control there, not the touch screen's corner. Once a click: it forgets it
bool touch_mouse_click_on_picture(Uint64 click_ns);
// The touch screen's corner: wanted shown or not (one choice while the touch controls show, another while they hide).
bool touch_bottom_wanted();
// (MH4G) The same, with the screens' layout (`overlay`: the touch screen over the picture): the corner closes while the
// Gathering Hall's player list is kept on the touch screen (Port::Hooks::Mh4gRosterVisible), and comes back after
bool touch_bottom_wanted_lobby(bool overlay);
// (MH4G) A tap on the top screen that selects in a touch-screen menu projected there (single-screen mode), or (the PC's
// menu mouse) the pointer's hover over a menu's entry, not given to the game yet: its place on the touch screen (320 x
// 240), once
bool touch_take_menu_tap(int* x, int* y);
// the touch controls are on the screen (or the settings button alone): the chat's button shows with them (chat_app.cpp)
bool touch_controls_shown();
// (1.0.2) a menu of the game's is open (the touch controls' menu layout): the chat window afloat hides meanwhile, and the
// chat's lines beside its button go (settings_panel.cpp, chat_app.cpp)
bool touch_game_menu();
// (the PC's mouse capture, [Mouse] Capture hunt) the hunter is played in a quest with the camera under the player's control:
// no menu of the game's, no cutscene, no town
bool touch_camera_free();
// A bow or bowgun aiming in a hunt (the camera hook idle with the HUD hunting): the mouse stays captured, moving the aim
bool touch_hunt_aiming();
#ifndef __ANDROID__
// (MH4G, the PC's menu mouse: controls.h controls_menu_mouse) The free pointer at (x, y), the window's render pixels
// (pc_main.cpp, each motion while not captured): over an entry of a touch-screen menu (on the touch screen, or on the top
// screen in single-screen mode) it selects it with a tap of the stylus there, once the entry the game's cursor is on is
// known (the last one the pointer tapped or clicked); never a tap on the entry the cursor is already on (that chooses it)
void touch_menu_mouse_motion(float x, float y);
// The cursor's entry is not known any more (a key, a controller's button, the right click's B, the menu closed)
void touch_menu_mouse_forget(const char* why);
// (the PC's menu mouse) The stylus a left click put on the touch screen's content single-screen mode drew on the top
// screen (Port::Hooks::Mh4gProjectedTouchAt): true while it is on, at the touch screen's (x, y), following the drag;
// `released` the click let go (town_touch keeps it down a tap's length, then touch_menu_stylus_end), `down_ns` as it went
// down (SDL_GetTicksNS)
bool touch_menu_stylus(int* x, int* y, bool* released, std::uint64_t* down_ns);
void touch_menu_stylus_end();
// (the PC) The free pointer's place on the window (render pixels), each motion (pc_main.cpp)
void touch_note_pointer(float x, float y);
// (the PC's DumpMenu key, F8, a diagnostic) While a game menu is open: its layouts dumped (Port::Hooks::
// Mh4gRequestMenuDump) with the window's screens and the pointer; touch_menu_dump_poll (each frame) writes the dump to
// menu_dump_<n>.txt in `home` once the game has made it, and says so in the log
void touch_menu_dump_request();
// (the menu wheel) The D-pad / L / R bit one notch (up or down) presses in the list the pointer is on, else the last one
// it was on: L/R for a list of one column, Left/Right for a grid, Up/Down if the list was set so; menu_wheel.txt in the
// home keeps each list group's choice (lr | dpad_lr | dpad_ud). The hover sleeps till the pointer moves away.
std::uint32_t touch_menu_wheel_bit(bool up);
// (the WheelMode key, F6) The wheel mode of that list: L/R, Left/Right, Up/Down in turn, kept and noticed
void touch_menu_wheel_cycle();
void touch_menu_dump_poll(const std::string& home);
// (the Watch key, F9, a diagnostic) The watch mode on or off: each new screen of the game's (its layout groups, place,
// menu) saved once as a picture and a layouts' dump in watch/<date-time>/ in `home`, with index.txt
void touch_watch_toggle();  // (in the home touch_menu_dump_poll was given)
bool touch_watch_on();
// (MH4G) The town's World Map and Menu buttons on the top screen: their parts of the touch screen's picture (fractions)
// and where they go in the window; false while they don't show (pc_main.cpp draws them, the touch screen's picture kept)
bool touch_town_buttons_parts(SDL_FRect crops[2], SDL_FRect rects[2]);
// (MH4G) The guild quest info's held quests (ui532, which the game keeps on the touch screen): their part of the touch
// screen's picture and where it goes on the top screen's left (window pixels); false while the list doesn't show
bool touch_guild_list_part(SDL_FRect* crop, SDL_FRect* rect);
// Button i's outline in the window (closed; at most 32 points; 0: not shown): the picture is cut to it
int touch_town_button_outline(int i, SDL_FPoint out[32]);
// (MH4G) The hunt's HUD from the touch screen's small panels (touch.cpp: where each goes): while it shows, each part of
// the touch screen's picture (crop: fractions of it) and where it goes in the window (rect). cache: -1 drawn as it is;
// else a monster's icon (0..3) drawn from a picture of its own, made again from the crop when refresh (pc_main.cpp)
struct HuntHudPiece {
    SDL_FRect crop, rect;
    int cache;
    bool refresh;
    Uint8 alpha;
};
bool touch_hunt_hud_shown();
// A hunt's big touch panel (the combine list...) up while the touch screen is hidden: where the touch screen shows, large
// in the middle of the window, for the mouse's taps (the mouse let go meanwhile); false: none
bool touch_hunt_big_view(int w, int h, SDL_FRect *rect);
int touch_hunt_hud_pieces(HuntHudPiece out[16]);
bool touch_hunt_hud_hot();   // (the touch screen's picture wanted every frame for a moment: a monster's icon changes)
void touch_hunt_hud_poke();  // (the target camera's key: its icon is about to change)
// The touch-screen point a hunt key taps (BIND_COMBINE: the combine panel; BIND_WEAPON_PANEL: the weapon panel's up
// arrow); false: no such panel in the player's layout now
bool touch_hunt_panel_tap(int bind, int *x, int *y);
void touch_watch_frame();                         // (each frame, after touch_menu_dump_poll)
bool touch_watch_take_shot(std::string* path);    // (pc_main: a picture of the window wanted there, once)
#endif
void touch_toggle_bottom();
// Whether the touch screen's corner starts shown (the single-screen mod puts the game's touch menus on the top
// screen: the corner starts hidden, and the touch-screen button still brings it back).
void touch_set_bottom_default(bool shown);
// The game's touch-screen menus are drawn on the top screen (single-screen mode or a code mod's): while one is open, the
// settings button at its usual place goes to the screen's bottom-left corner when its column is over the picture, and
// the controls over the menu are drawn faint (they work as ever; nothing moves).
void touch_set_one_screen(bool on);
// The controls' settings (the settings panel's Controls tab), by their keys in touch_layout.txt: "controls" (auto, on,
// off), "opacity" (0.20 .. 1.00), "camera_speed" (0.20 .. 5.00), "camera_smooth" (the drag's turn smoothed: 0 off .. 1,
// 1.0.1), "attack_style" (0 the pill, 1 two buttons, 2 the corner
// band) and "show_<button>" (1 shown, 0 hidden: show_attacks, show_dodge, ...). Empty for a key that isn't one.
std::string touch_setting(const std::string& key);
// Sets one at once and saves touch_layout.txt (a value out of its range is brought into it).
void touch_set_setting(const std::string& key, const std::string& value);
// The game's buttons combined button k (0..5, "combo<k+1>") presses, as mh4n::kPad* bits with ZL 1 << 14 and ZR 1 << 15
// (controls.cpp's): 0 none. A controller's button presses them too ([Controls] Combo<n>Pad, controls.h).
std::uint32_t touch_combo_buttons(int k);
// Opens the layout editor (the settings panel's Customize the layout; a long press on the settings button does too).
void touch_edit_begin();
#ifndef __ANDROID__
// (the PC) The editor with the mouse: the wheel over a control or a part that has a size (or else the one picked) sizes
// it, 5 % a notch (x, y: the window's pixels); Esc cancels it (a window over it, the profiles' or the pictures', closes
// first). True when it was the editor's
bool touch_edit_wheel(float x, float y, int notches);
bool touch_edit_escape();
// A finger of a real touch screen (not the mouse's) has touched it: the touch controls show at Auto from then on, and the
// settings button with them
bool touch_screen_touched();
#endif
// The control profiles from the settings menu (settings_panel.cpp, its Control profiles page): the profile in use (1 to
// 10); what slot n holds (-1 nothing, 0 the port's own layout, 1 an emulator-style one); and, at once, the layout in use
// (its HUD's parts in mh4u.ini) and its files written as the layout editor's Save does: slot n's layout in use, the layout
// in use saved into slot n (it is that profile from then on), a new layout of a kind in slot n and in use, slot n emptied
// (not the one in use). false: it couldn't be (no such file, the save folder not reached, the editor open). The MHGU
// port's the same
int touch_profile_active();
// (1.0.2) With an emulator-style layout in use: a Buttons on the screen row's (its show_<key> key) button of that layout
// shown (1) or hidden (0), its editor's Hide; -1 another layout, or a row with no button there. And shown or hidden so
int touch_emu_shown(const std::string &key);
void touch_emu_show(const std::string &key, bool on);
int touch_profile_kind(int n);
bool touch_profile_use(int n);
bool touch_profile_store(int n);
bool touch_profile_new(int n, int kind);
bool touch_profile_clear(int n);
// (1.0.2, S3) A control profile in a .zip and back (the settings' profile page: Export, Import), as the MHGU port's. The
// .zip's name for slot n (MH4U_profile_<n>_<date>.zip); slot n written into the .zip `path`; a .zip made so put into
// slot n (it is the layout in use when n is), its pictures into the images folder: IMPORT_*. The .zip made in the app's
// folder for its screen (ProfileZipActivity) to copy out (profile_export/), and the one that screen copies in
// (profile_import.zip) taken for slot n once it is there (touch_profile_import_poll, the settings' page each frame).
// What the last one did, for the page (true: something new, into out)
enum { IMPORT_OK, IMPORT_NOT_ZIP, IMPORT_NOT_PROFILE, IMPORT_ESCAPES, IMPORT_FAILED };
std::string touch_profile_zip_name(int n);
bool touch_profile_export(int n, const std::string &path);
int touch_profile_import(int n, const std::string &path);
bool touch_profile_export_app(int n);
void touch_profile_import_wait(int n);
void touch_profile_import_poll();
bool touch_profile_said(std::string *out);
