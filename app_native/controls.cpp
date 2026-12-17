// Controllers and a physical keyboard for the game (controls.h).
//
// A press is seen by the game: the game reads the buttons once a frame, so a press shows for kMinPressMs at least, from
// its down event, however short it was. START and SELECT wait kChordWaitMs before the game gets them: pressed together
// (a hand never presses two at the same moment) they open the settings and the game gets neither.
#include "controls.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <initializer_list>
#include <sstream>
#include <vector>

#ifdef __ANDROID__
#include <jni.h>
#else
#include "pc_input.h"  // (the PC's own keybinds: pc/pc_input.cpp)
#endif

#include "app_settings.h"
#include "hooks.h"
#include "imgui.h"
#include "imgui_impl_sdl3.h"
#include "mh4n/host.h"
#include "town.h"
#include "weapon_tree_ui.h"
#include "padmap.h"
#include "settings_panel.h"
#include "touch.h"
#include "ui.h"

namespace {

using u32 = std::uint32_t;

constexpr u32 ZL_BIT = 1u << 14, ZR_BIT = 1u << 15;  // (the triggers, beside the 3DS's kPad bits)
constexpr float kMouseDegPerCount = 0.08f;  // the camera's turn for a count of the mouse at MouseSensitivity 1 (MHGU's)
constexpr float kMouseFullSpeed = 1500.0f;   // counts a second: the C-stick all the way (where the hook can't turn it)
constexpr float kMouseSmooth = 0.025f;       // (seconds: the mouse's speed averaged over them, for the C-stick)
constexpr Uint64 kWheelPressMs = 70;         // a wheel notch on a button's keybind: pressed this long
constexpr Uint64 kMinPressMs = 80;
constexpr Uint64 kChordWaitMs = 60;
constexpr Uint64 kOpenGraceMs = 500;  // a controller just opened can't take over (one whose buttons read as held)
constexpr float kCircle = 156.0f;     // the Circle Pad's and the C-stick's reach, in HID's units
constexpr float kTrigger = 8000;      // of 32767: a trigger this far is pressed
constexpr int kTriggerHalf = 16384;   // (a trigger that is a combined button's: pressed past half its travel)
constexpr int kTakeOver = 22000;      // of 32767: a stick of another controller this far makes it the one in use
constexpr float kWalk = .45f;         // Shift with W A S D: walking
// The camera at full tilt and speed 100 %, degrees a second (the game's own turn by the C-stick tops out near these)
constexpr float kYawSpeed = 180.0f, kPitchSpeed = 110.0f;
constexpr float kCurve = 1.6f;        // the tilt's power: a small tilt turns slowly, for aiming

enum { R3_LOCKON, R3_L, R3_ZL, R3_ZR, R3_OFF };
// the town's actions' list (town.h): SELECT (its own use in a town, Customize Panels, is the touch screen's), a stick's click
enum { TOWN_SELECT, TOWN_L3, TOWN_R3, TOWN_OFF };

struct Settings {
    bool label = false, cstick = false, invert_x = false, invert_y = false;
    float speed = 1.0f, deadzone = .10f;
    bool gyro_aim = false;    // [Controls] GyroAim, GyroSensitivity (controls_gyro)
    float gyro_sens = 1.0f;
    int r3 = R3_LOCKON;
    int town = TOWN_SELECT;
    int combo_pad[kCombos] = {};  // [Controls] Combo<n>Pad: kComboPadKeys' index (COMBO_PAD's button), 0 none
    Keybinds binds;               // [Keybinds]
    float mouse_sens = 1.0f;      // [Mouse] MouseSensitivity, 0.1 .. 10 (the MHGU port's)
#ifndef __ANDROID__
    bool mouse_inv_x = false, mouse_inv_y = false;  // (the PC) [Mouse] InvertX, InvertY: the camera turned the other way
    bool mouse_hunt = true;                         // (the PC) [Mouse] Capture hunt (the default) or click
    bool menu_mouse = true;                         // (the PC) [Mouse] MenuMouse (controls_menu_mouse)
    bool fast_menu_cursor = true;                   // (the PC) [Mouse] FastMenuCursor (controls_fast_menu_cursor)
    int pre_input_ms = 600;                         // (the PC) [Controls] PreInput: off 0, short 400, normal 600, long 900, longest 1200
    int run_uturn_ms = 0;                           // (the PC) [Controls] RunUTurn: off 0, quick 200, normal 300, wide 450
    int compass = COMPASS_ZL;                       // (the PC) [Controls] PadCompass (controls.h): off, zl, stick, both
#endif
};
Settings g_set;
unsigned g_set_version = ~0u;

struct Pad {
    SDL_Gamepad* pad = nullptr;
    SDL_JoystickID id = 0;
    Uint64 opened_ms = 0;
    bool real = false;
    bool zl = false, zr = false;  // the triggers past kTrigger, as their last motion said
};
std::vector<Pad> g_pads;
SDL_JoystickID g_active = 0;     // the controller the game reads: the one a button was last pressed on
SDL_Gamepad* g_imgui_pad = nullptr;  // the one the settings read (the same, unless it is being mapped)
bool g_imgui_manual = false;         // (ImGui's backend told to read only that one)
SDL_JoystickID g_remapped = 0;       // its map changed with a button held: not the menu's until let go
bool g_scanned = false;

Uint64 g_down_at[32] = {};  // each output bit's last press (pad or key), SDL_GetTicks
bool g_keys[SDL_SCANCODE_COUNT] = {};
bool g_chord = false;  // START and SELECT were pressed together: neither is the game's until both are let go
u32 g_suppress = 0;    // held as the settings closed: not the game's until let go
bool g_was_open = false;
Uint64 g_last_ms = 0;  // the camera's last turn
std::function<void(bool, int, int)> g_set_touch;
u32 g_town_presses = 0;
bool g_last_pad = false;  // (controls_last_input_pad)  // the presses while the town's list or cursor has the controller, since controls_input
u32 g_out_buttons = 0;  // (controls_buttons: the game's buttons from the controller and the keys, the last turn)
bool g_debug = false;  // MH4U_PAD_DEBUG=1: every controller's press and push in the log

void read_settings() {
    if (app_settings_version() == g_set_version) return;
    g_set_version = app_settings_version();
    Settings s;
    s.label = !SDL_strcasecmp(app_setting("Controls", "FaceButtons", "position").c_str(), "label");
    s.cstick = !SDL_strcasecmp(app_setting("Controls", "RightStick", "camera").c_str(), "cstick");
    s.speed = std::clamp(app_setting_int("Controls", "StickSpeed", 100), 25, 300) / 100.0f;
    s.invert_x = app_setting_bool("Controls", "InvertX", false);
    s.invert_y = app_setting_bool("Controls", "InvertY", false);
    const std::string r3 = app_setting("Controls", "R3", "lockon");
    s.r3 = !SDL_strcasecmp(r3.c_str(), "L") ? R3_L : !SDL_strcasecmp(r3.c_str(), "ZL") ? R3_ZL
           : !SDL_strcasecmp(r3.c_str(), "ZR") ? R3_ZR : !SDL_strcasecmp(r3.c_str(), "off") ? R3_OFF : R3_LOCKON;
    s.deadzone = std::clamp(app_setting_int("Controls", "Deadzone", 10), 0, 30) / 100.0f;
    s.gyro_aim = app_setting_bool("Controls", "GyroAim", false);
    s.gyro_sens = std::clamp(std::strtof(app_setting("Controls", "GyroSensitivity", "1.0").c_str(), nullptr), kGyroSensMin, kGyroSensMax);
    if (!(s.gyro_sens >= kGyroSensMin)) s.gyro_sens = 1.0f;  // (not a number)
    const std::string town = app_setting("Controls", "TownMenu", "select");
    s.town = !SDL_strcasecmp(town.c_str(), "l3") ? TOWN_L3 : !SDL_strcasecmp(town.c_str(), "r3") ? TOWN_R3
             : !SDL_strcasecmp(town.c_str(), "off") ? TOWN_OFF : TOWN_SELECT;
    std::string pads;
    for (int k = 0; k < kCombos; k++) {
        s.combo_pad[k] = controls_combo_pad_value(app_setting("Controls", ("Combo" + std::to_string(k + 1) + "Pad").c_str(), "None"));
        if (s.combo_pad[k]) pads += ", combined button " + std::to_string(k + 1) + " on " + controls_combo_pad_key(s.combo_pad[k]);
    }
    s.binds = controls_read_binds();
    s.mouse_sens = std::clamp(std::strtof(app_setting("Mouse", "MouseSensitivity", "1.0").c_str(), nullptr), 0.1f, 10.0f);
    if (!(s.mouse_sens >= 0.1f)) s.mouse_sens = 1.0f;  // (not a number)
#ifndef __ANDROID__
    s.mouse_inv_x = app_setting_bool("Mouse", "InvertX", false);
    s.mouse_inv_y = app_setting_bool("Mouse", "InvertY", false);
    s.mouse_hunt = SDL_strcasecmp(app_setting("Mouse", "Capture", "hunt").c_str(), "click") != 0;
    s.menu_mouse = app_setting_bool("Mouse", "MenuMouse", true);
    s.fast_menu_cursor = app_setting_bool("Mouse", "FastMenuCursor", true);
    s.pre_input_ms = controls_pre_input_ms(app_setting("Controls", "PreInput", "normal"));
    s.run_uturn_ms = controls_run_uturn_ms(app_setting("Controls", "RunUTurn", "off"));
    s.compass = controls_compass_mode(app_setting("Controls", "PadCompass", "zl"));
    Port::Hooks::SetMouseAim(app_setting_bool("Mouse", "MouseAim", true));
#endif
    static bool read_once = false;  // (the first read: no change to say)
    if (read_once && !(s.binds == g_set.binds)) std::fprintf(stderr, "[Info] Controls: the keybinds changed\n");
    read_once = true;
    g_set = s;
    std::fprintf(stderr, "[Info] Controls: face buttons by %s, right stick %s, camera %.2fx%s%s, R3 %s, dead zone %.0f%%%s\n",
                 s.label ? "label" : "position", s.cstick ? "as the C-stick" : "turns the camera", s.speed,
                 s.invert_x ? ", inverted across" : "", s.invert_y ? ", inverted up and down" : "", r3.c_str(),
                 s.deadzone * 100, pads.c_str());
}

// ---- the combined buttons on a controller's own buttons ([Controls] Combo<n>Pad), as the MHGU port's (its
// runtime/host_input.c): while that button is held the game gets the combined button's buttons (touch.h
// touch_combo_buttons), and the button does nothing else - not the game's button it was, nor the touch screen, the
// lock-on, the town's list, START + SELECT or the settings. One whose combined button has no buttons is left as it was
// (1.0.2: any button. A, B, X and Y by their place - SDL's east, south, north and west -, never by FaceButtons; ZL and
// ZR are axes: COMBO_ZL / COMBO_ZR, trigger_combo_bits; Raw<i> a button of the controller's own numbering, raw_combo_bits)
enum { COMBO_ZL = 17, COMBO_ZR = 18 };
const SDL_GamepadButton COMBO_PAD[] = {
    SDL_GAMEPAD_BUTTON_INVALID,        SDL_GAMEPAD_BUTTON_LEFT_STICK,     SDL_GAMEPAD_BUTTON_RIGHT_STICK,
    SDL_GAMEPAD_BUTTON_BACK,           SDL_GAMEPAD_BUTTON_GUIDE,          SDL_GAMEPAD_BUTTON_MISC1,
    SDL_GAMEPAD_BUTTON_RIGHT_PADDLE1,  SDL_GAMEPAD_BUTTON_LEFT_PADDLE1,   SDL_GAMEPAD_BUTTON_RIGHT_PADDLE2,
    SDL_GAMEPAD_BUTTON_LEFT_PADDLE2,   SDL_GAMEPAD_BUTTON_TOUCHPAD,       SDL_GAMEPAD_BUTTON_EAST,
    SDL_GAMEPAD_BUTTON_SOUTH,          SDL_GAMEPAD_BUTTON_NORTH,          SDL_GAMEPAD_BUTTON_WEST,
    SDL_GAMEPAD_BUTTON_LEFT_SHOULDER,  SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, SDL_GAMEPAD_BUTTON_INVALID,
    SDL_GAMEPAD_BUTTON_INVALID,        SDL_GAMEPAD_BUTTON_START,          SDL_GAMEPAD_BUTTON_DPAD_UP,
    SDL_GAMEPAD_BUTTON_DPAD_DOWN,      SDL_GAMEPAD_BUTTON_DPAD_LEFT,      SDL_GAMEPAD_BUTTON_DPAD_RIGHT};
static_assert(std::size(COMBO_PAD) == std::size(kComboPadKeys), "a button for each of Combo<n>Pad's values");
// the gamepad button a Combo<n>Pad value is (INVALID: none, a trigger or a raw button)
SDL_GamepadButton combo_pad_button(int v) { return v > 0 && v < (int)std::size(COMBO_PAD) ? COMBO_PAD[v] : SDL_GAMEPAD_BUTTON_INVALID; }
// the game's buttons button b presses as a combined button's (more than one on it: all of theirs), 0 none: b is its own
u32 combo_bits(SDL_GamepadButton b) {
    u32 bits = 0;
    for (int k = 0; k < kCombos; k++)
        if (g_set.combo_pad[k] && combo_pad_button(g_set.combo_pad[k]) == b && b != SDL_GAMEPAD_BUTTON_INVALID)
            bits |= touch_combo_buttons(k);
    return bits;
}
// ...a trigger's (left: ZL), or raw button i's
u32 trigger_combo_bits(bool left) {
    u32 bits = 0;
    for (int k = 0; k < kCombos; k++)
        if (g_set.combo_pad[k] == (left ? COMBO_ZL : COMBO_ZR)) bits |= touch_combo_buttons(k);
    return bits;
}
bool trigger_taken(bool left) {
    for (int k = 0; k < kCombos; k++)
        if (g_set.combo_pad[k] == (left ? COMBO_ZL : COMBO_ZR) && touch_combo_buttons(k)) return true;
    return false;
}
u32 raw_combo_bits(int i) {
    u32 bits = 0;
    for (int k = 0; k < kCombos; k++)
        if (g_set.combo_pad[k] == kComboPadRaw + i) bits |= touch_combo_buttons(k);
    return bits;
}
// Raw button i of controller p has a name in its map (the map makes it one of the gamepad's buttons, or a trigger)
bool raw_bound(SDL_Gamepad* p, int i) {
    int n = 0;
    SDL_GamepadBinding** b = SDL_GetGamepadBindings(p, &n);
    bool bound = false;
    for (int k = 0; b && k < n; k++)
        if (b[k] && b[k]->input_type == SDL_GAMEPAD_BINDTYPE_BUTTON && b[k]->input.button == i) bound = true;
    SDL_free(b);
    return bound;
}

// ---- Aiming with the gyro ([Controls] GyroAim), as the MHGU port's (its runtime/host_input.c gyro_update): while a
// bow or a bowgun aims (touch.cpp asks), the phone's gyroscope - the controller's in use, if it has one - turns the aim
// as a drag does, added to it: the angle turned since the aim began, times GyroSensitivity. The sensor is open only
// while aiming. The phone's axes go by the display's quarter turns from the device's natural orientation (a phone's
// portrait, an Anbernic RG406V's landscape)
constexpr float kGyroDeadband = 0.01f;  // (radians a second: the gyroscope's own drift, at rest)
SDL_Sensor* g_gyro_dev = nullptr;
SDL_Gamepad* g_gyro_pad = nullptr;
bool g_gyro_on = false;
int g_gyro_turns = 0;
Uint64 g_gyro_ns = 0;
int display_quarter(SDL_DisplayOrientation o) {  // (the device turned this many quarters counterclockwise)
    return o == SDL_ORIENTATION_LANDSCAPE ? 1 : o == SDL_ORIENTATION_PORTRAIT_FLIPPED ? 2 : o == SDL_ORIENTATION_LANDSCAPE_FLIPPED ? 3 : 0;
}
void gyro_off() {
    if (g_gyro_dev) SDL_CloseSensor(g_gyro_dev), g_gyro_dev = nullptr;
    if (g_gyro_pad) SDL_SetGamepadSensorEnabled(g_gyro_pad, SDL_SENSOR_GYRO, false), g_gyro_pad = nullptr;
    if (g_gyro_on) std::fprintf(stderr, "[Info] Controls: the gyro off\n");
    g_gyro_on = false, g_gyro_ns = 0;
}

// ---- the input devices as Android lists them, in the log (GameActivity.inputReport, the MHGU port's: their sources, a
// gamepad's keys, read as a controller or not, and the gamepad keys that came from an external device that isn't, which
// SDL gave the game as a keyboard's). A controller that "isn't read" left no line at all when SDL never listed it as a
// joystick (an Ipega PG-9025 Android calls "... Keyboard", gu-native #87). At the start, a second after a device comes
// or goes (report_soon), then every 5 s only if something changed
Uint64 g_report_next = 0;
bool g_report_all = true;  // (the whole report: the start, a device came or went)
void report_soon() { g_report_all = true, g_report_next = SDL_GetTicks() + 1000; }
#ifndef __ANDROID__
// (the PC: the joysticks SDL sees, each a line, at the start and when one comes or goes)
void input_report() {
    const Uint64 now = SDL_GetTicks();
    if (!g_report_all || now < g_report_next) return;
    g_report_all = false;
    int n = 0;
    SDL_JoystickID* ids = SDL_GetJoysticks(&n);
    std::fprintf(stderr, "[input] %d joystick%s\n", n, n == 1 ? "" : "s");
    for (int i = 0; ids != nullptr && i < n; i++) {
        char guid[33];
        SDL_GUIDToString(SDL_GetJoystickGUIDForID(ids[i]), guid, sizeof guid);
        const char* name = SDL_GetJoystickNameForID(ids[i]);
        std::fprintf(stderr, "[input]   %s: %s, guid %s\n", name ? name : "?",
                     SDL_IsGamepad(ids[i]) ? "a controller SDL maps" : "no map of SDL's", guid);
    }
    SDL_free(ids);
}
#else
void input_report() {
    static bool failed = false;
    const Uint64 now = SDL_GetTicks();
    if (failed || now < g_report_next) return;
    g_report_next = now + 5000;
    auto* env = static_cast<JNIEnv*>(SDL_GetAndroidJNIEnv());
    auto act = env ? static_cast<jobject>(SDL_GetAndroidActivity()) : nullptr;
    if (!act) return;
    jclass cls = env->GetObjectClass(act);
    jmethodID m = cls ? env->GetStaticMethodID(cls, "inputReport", "(Z)Ljava/lang/String;") : nullptr;
    jstring str = nullptr;
    if (!env->ExceptionCheck() && m) str = static_cast<jstring>(env->CallStaticObjectMethod(cls, m, static_cast<jboolean>(g_report_all)));
    if (env->ExceptionCheck()) {
        env->ExceptionDescribe(), env->ExceptionClear();
        if (!m) failed = true, std::fprintf(stderr, "[input] no input report: GameActivity.inputReport is missing\n");
        str = nullptr;
    }
    g_report_all = false;
    const char* t = str ? env->GetStringUTFChars(str, nullptr) : nullptr;
    for (const char* p = t; p && *p;) {  // (line by line, as the MHGU port's log)
        const char* nl = std::strchr(p, '\n');
        const int n = nl ? static_cast<int>(nl - p) : static_cast<int>(std::strlen(p));
        std::fprintf(stderr, "%.*s\n", n, p);
        p += n + (nl != nullptr);
    }
    if (t) env->ReleaseStringUTFChars(str, t);
    if (str) env->DeleteLocalRef(str);
    if (cls) env->DeleteLocalRef(cls);
    env->DeleteLocalRef(act);
}
#endif

// ---- which devices are controllers
// A controller in the player's hands hides the touch controls. Android calls other devices a gamepad too: the
// emulator's keyboard ("qwerty2"), virtual and uinput devices (a handheld's touch-to-button mapper), a phone's GPIO keys,
// keypads, and the media keys of a USB or Bluetooth device ("... Consumer Control").
bool name_is_pad(const char* name) {
    static const char* const not_pads[] = {"qwerty", "virtual", "uinput", "gpio", "keypad", "consumer control"};
    if (!name) return true;  // (no name: SDL still maps it as a gamepad)
    for (const char* k : not_pads)
        if (SDL_strcasestr(name, k)) return false;
    return true;
}

Pad* find_pad(SDL_JoystickID id) {
    for (Pad& p : g_pads)
        if (p.id == id) return &p;
    return nullptr;
}

void log_pad(SDL_JoystickID id, const char* what) {
    const char* name = SDL_GetGamepadNameForID(id);
    std::fprintf(stderr, "[Info] Controls: %s: %s (%04x:%04x)%s\n", what, name ? name : "?", SDL_GetGamepadVendorForID(id),
                 SDL_GetGamepadProductForID(id), padmap_custom(id) ? ", mapped by the player" : "");
}

bool any_button(SDL_Gamepad* g) {
    for (int b = 0; b < SDL_GAMEPAD_BUTTON_COUNT; b++)
        if (SDL_GetGamepadButton(g, static_cast<SDL_GamepadButton>(b))) return true;
    return false;
}

// The settings (ImGui's backend) read the controller the game reads, unless it is the one being mapped, or its map
// changed while a button was held (that button would read as another one: the menu waits for it to be let go)
bool g_pad_capture = false;  // (the settings' Press a controller button: controls_pad_capture)
void imgui_pad() {
    Pad* p = find_pad(g_active);
    if (g_remapped && (!p || p->id != g_remapped || !any_button(p->pad))) g_remapped = 0;
    SDL_Gamepad* want = p && p->id != padmap_joystick() && p->id != g_remapped && !g_pad_capture ? p->pad : nullptr;
    if (want == g_imgui_pad && g_imgui_manual) return;
    g_imgui_pad = want, g_imgui_manual = true;
    ImGui_ImplSDL3_SetGamepadMode(ImGui_ImplSDL3_GamepadMode_Manual, want ? &want : nullptr, want ? 1 : 0);
}

void open_pad(SDL_JoystickID id) {
    if (find_pad(id)) return;
    SDL_Gamepad* g = SDL_OpenGamepad(id);
    if (!g) {
        std::fprintf(stderr, "[Info] Controls: gamepad %u failed to open: %s\n", (unsigned)id, SDL_GetError());
        return;
    }
    Pad p;
    p.pad = g, p.id = id, p.opened_ms = SDL_GetTicks();
    p.real = name_is_pad(SDL_GetGamepadName(g)) || padmap_custom(id);
    g_pads.push_back(p);
    if (!g_active) g_active = id;
    log_pad(id, g_active == id ? "controller in use" : "controller open too (a button pressed on it makes it the one in use)");
    std::fprintf(stderr, "[Info] Controls: %s %s\n", SDL_GetGamepadName(g) ? SDL_GetGamepadName(g) : "?",
                 p.real ? "counts as a controller: the touch controls hide" : "is not a controller for the touch controls");
    imgui_pad();
}

void close_pad(SDL_JoystickID id) {
    auto it = std::find_if(g_pads.begin(), g_pads.end(), [id](const Pad& p) { return p.id == id; });
    if (it == g_pads.end()) return;
    const char* name = SDL_GetGamepadName(it->pad);
    std::fprintf(stderr, "[Info] Controls: controller removed%s: %s\n", g_active == id ? " (it was in use)" : "",
                 name ? name : "?");
    SDL_Gamepad* g = it->pad;
    if (g == g_gyro_pad) g_gyro_pad = nullptr;  // (its gyro was read: gone with it)
    g_pads.erase(it);
    if (g_active == id) {
        g_active = g_pads.empty() ? 0 : g_pads.front().id;
        if (g_active) log_pad(g_active, "controller in use");
    }
    imgui_pad();  // (before the gamepad goes: ImGui holds it)
    SDL_CloseGamepad(g);
}

// A joystick SDL has no gamepad map for is not read at all until the player maps it, and nothing said so: a notice
// says where to map it (Controls, Map a controller), once per controller and session
void joystick_seen(SDL_JoystickID id) {
    if (g_debug) {
        const char* name = SDL_GetJoystickNameForID(id);
        std::fprintf(stderr, "[Info] Controls: joystick %u: %s (%04x:%04x), %s\n", (unsigned)id, name ? name : "?",
                     SDL_GetJoystickVendorForID(id), SDL_GetJoystickProductForID(id), SDL_IsGamepad(id) ? "a gamepad" : "no gamepad map");
    }
    if (SDL_IsGamepad(id)) return;
    static std::vector<SDL_JoystickID> told;
    if (std::find(told.begin(), told.end(), id) != told.end()) return;
    told.push_back(id);
    const char* name = SDL_GetJoystickNameForID(id);
    std::fprintf(stderr, "[Info] Controls: joystick %s (%04x:%04x) has no gamepad map: not read until it is mapped "
                         "(Controls, Controller, Map a controller)\n",
                 name ? name : "?", SDL_GetJoystickVendorForID(id), SDL_GetJoystickProductForID(id));
    if (!name_is_pad(name)) return;  // (not a controller in the player's hands)
#ifndef __ANDROID__
    // (the PC: a device with no name of its own, "0x1532/0x022b" as SDL calls it, is a keyboard's or a mouse's extra
    // interface far more often than a controller: logged above, no notice)
    if (name != nullptr && name[0] == '0' && name[1] == 'x' && std::strchr(name, '/') != nullptr) return;
#endif
    const std::string who = name ? name : "";
    settings_panel_notice((who.empty() ? std::string("A controller") : who) +
                              ": to use it, map it in the settings: Controls, Controller, Map a controller.",
                          (who.empty() ? std::string("Un mando") : who) +
                              ": para usarlo, mapéalo en las opciones: Controles, Mando, Mapear un mando.");
}

void scan() {
    g_scanned = true;
    int n = 0;
    SDL_JoystickID* ids = SDL_GetGamepads(&n);
    for (int i = 0; i < n; i++) open_pad(ids[i]);
    SDL_free(ids);
    ids = SDL_GetJoysticks(&n);
    for (int i = 0; i < n; i++) joystick_seen(ids[i]);
    SDL_free(ids);
}

// ---- (the PC) the controller's way to the touch screen's actions ([Controls] PadCompass, controls.h): in a hunt R3 the
// target camera, ZR the Special Attack, ZL held the compass; in a town ZR the World Map, ZL held the compass. Below
#ifndef __ANDROID__
bool compass_trigger_ours(bool left);
bool compass_r3_ours(SDL_GamepadButton b);
// (MH4G) the controller's R while the combining screen's Reset order button shows: that button's (pc_reset_order_shown)
bool reset_order_pad(SDL_Gamepad* p, SDL_GamepadButton b);
bool reset_order_code(int code);  // (a key: below, with the keybinds)
inline bool guild_quest_code(int code) { return pc_guild_quest_key(code) >= 0; }  // (pc_input.cpp: Z, C)
#else
inline bool guild_quest_code(int) { return false; }
inline bool reset_order_code(int) { return false; }
inline bool compass_trigger_ours(bool) { return false; }
inline bool compass_r3_ours(SDL_GamepadButton) { return false; }
inline bool reset_order_pad(SDL_Gamepad*, SDL_GamepadButton) { return false; }
#endif

// ---- buttons
// Face buttons: SDL names them by their place. Position: as on the 3DS (A on the right). Label: the letter printed on
// the button, an Xbox pad's letter at a place with none (PlayStation's shapes); a mapped controller by position (it was
// mapped that way)
u32 face_bit(SDL_Gamepad* p, SDL_GamepadButton b) {
    const int i = b == SDL_GAMEPAD_BUTTON_SOUTH ? 0 : b == SDL_GAMEPAD_BUTTON_EAST ? 1 : b == SDL_GAMEPAD_BUTTON_WEST ? 2 : 3;
    static const u32 by_place[4] = {mh4n::kPadB, mh4n::kPadA, mh4n::kPadY, mh4n::kPadX};
    static const u32 xbox_at[4] = {mh4n::kPadA, mh4n::kPadB, mh4n::kPadX, mh4n::kPadY};
    if (!g_set.label || padmap_custom(SDL_GetGamepadID(p))) return by_place[i];
    switch (SDL_GetGamepadButtonLabel(p, b)) {
    case SDL_GAMEPAD_BUTTON_LABEL_A: return mh4n::kPadA;
    case SDL_GAMEPAD_BUTTON_LABEL_B: return mh4n::kPadB;
    case SDL_GAMEPAD_BUTTON_LABEL_X: return mh4n::kPadX;
    case SDL_GAMEPAD_BUTTON_LABEL_Y: return mh4n::kPadY;
    default: return xbox_at[i];
    }
}

u32 button_bit(SDL_Gamepad* p, SDL_GamepadButton b) {
    switch (b) {
    case SDL_GAMEPAD_BUTTON_SOUTH:
    case SDL_GAMEPAD_BUTTON_EAST:
    case SDL_GAMEPAD_BUTTON_WEST:
    case SDL_GAMEPAD_BUTTON_NORTH: return face_bit(p, b);
    case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER: return mh4n::kPadL;
    case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER: return mh4n::kPadR;
    case SDL_GAMEPAD_BUTTON_START: return mh4n::kPadStart;
    case SDL_GAMEPAD_BUTTON_BACK: return mh4n::kPadSelect;
    case SDL_GAMEPAD_BUTTON_DPAD_UP: return mh4n::kPadUp;
    case SDL_GAMEPAD_BUTTON_DPAD_DOWN: return mh4n::kPadDown;
    case SDL_GAMEPAD_BUTTON_DPAD_LEFT: return mh4n::kPadLeft;
    case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: return mh4n::kPadRight;
    case SDL_GAMEPAD_BUTTON_RIGHT_STICK:
        return g_set.r3 == R3_L ? mh4n::kPadL : g_set.r3 == R3_ZL ? ZL_BIT : g_set.r3 == R3_ZR ? ZR_BIT : 0;
    default: return 0;  // (the left stick's click shows or hides the touch screen; Guide opens the settings: ui.cpp)
    }
}

u32 pad_held(SDL_Gamepad* p) {
    static const SDL_GamepadButton buttons[] = {
        SDL_GAMEPAD_BUTTON_SOUTH,     SDL_GAMEPAD_BUTTON_EAST,      SDL_GAMEPAD_BUTTON_WEST,          SDL_GAMEPAD_BUTTON_NORTH,
        SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, SDL_GAMEPAD_BUTTON_START, SDL_GAMEPAD_BUTTON_BACK,
        SDL_GAMEPAD_BUTTON_DPAD_UP,   SDL_GAMEPAD_BUTTON_DPAD_DOWN, SDL_GAMEPAD_BUTTON_DPAD_LEFT,     SDL_GAMEPAD_BUTTON_DPAD_RIGHT,
        SDL_GAMEPAD_BUTTON_RIGHT_STICK};
    u32 b = 0;
    for (SDL_GamepadButton sb : buttons)
        if (SDL_GetGamepadButton(p, sb) && !combo_bits(sb) && !compass_r3_ours(sb) && !reset_order_pad(p, sb))
            b |= button_bit(p, sb);  // (a combined button's: below)
    SDL_Joystick* joy = SDL_GetGamepadJoystick(p);
    for (int k = 0; k < kCombos; k++) {
        const int v = g_set.combo_pad[k];
        const SDL_GamepadButton cb = combo_pad_button(v);
        if (cb != SDL_GAMEPAD_BUTTON_INVALID && SDL_GetGamepadButton(p, cb)) b |= touch_combo_buttons(k);
        if (v == COMBO_ZL || v == COMBO_ZR)
            if (SDL_GetGamepadAxis(p, v == COMBO_ZL ? SDL_GAMEPAD_AXIS_LEFT_TRIGGER : SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) > kTriggerHalf)
                b |= touch_combo_buttons(k);
        if (v >= kComboPadRaw && v < kComboPadRaw + kComboPadRaws && joy && SDL_GetJoystickButton(joy, v - kComboPadRaw))
            b |= touch_combo_buttons(k);
    }
    if (!trigger_taken(true) && !compass_trigger_ours(true) && SDL_GetGamepadAxis(p, SDL_GAMEPAD_AXIS_LEFT_TRIGGER) > kTrigger) b |= ZL_BIT;
    if (!trigger_taken(false) && !compass_trigger_ours(false) && SDL_GetGamepadAxis(p, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) > kTrigger) b |= ZR_BIT;
    return b;
}

// ---- the keyboard and the mouse ([Keybinds], controls.h): the game's buttons each keybind presses (0: a stick's direction
// or Walk, the item bar, a stick's click, a combined button's: their own ways below)
const u32 BIND_BITS[BINDS] = {
    0, 0, 0, 0, 0, 0, 0, 0, 0, mh4n::kPadA, mh4n::kPadB, mh4n::kPadX, mh4n::kPadY, mh4n::kPadL, mh4n::kPadR, ZL_BIT, ZR_BIT,
    mh4n::kPadStart, mh4n::kPadSelect, mh4n::kPadUp, mh4n::kPadDown, mh4n::kPadLeft, mh4n::kPadRight};
u32 g_mouse_held = 0;            // the mouse's buttons held (bit: SDL_BUTTON_*), while it is captured
Uint64 g_wheel_until[2] = {};    // a notch up, down on a button's keybind: pressed until then (SDL_GetTicks)
#ifndef __ANDROID__
// (the PC, as the MHGU port's desktop) A mouse button (or a wheel notch) on A presses it only with the weapon out, in a
// menu or a talk of the game's, or out of the towns and the quests (the title, the save's choice): it never talks, opens
// the item box, gathers or carves by mistake (F does). g_mouse_a: allowed now (mouse_a_ok, each turn). Not the left and
// right clicks: those are the keybinds' own, whatever the weapon does
bool g_mouse_a = true;
bool is_mouse_code(int code) { return code > kKeyMouse && code <= kKeyWheelDown; }
bool is_click(int code) { return code == kKeyMouse + SDL_BUTTON_LEFT || code == kKeyMouse + SDL_BUTTON_RIGHT; }
// The mouse context: a menu of the game's (the menu mouse on), out of a quest (the villages, the Gathering Hall, the
// title...) or a hunt. The Hunt keybinds ([KeybindsHunt]) are the ones in force in a hunt, the Town ones ([Keybinds])
// everywhere else, menus included
enum class MouseCtx { Menu, Town, Hunt };
MouseCtx mouse_ctx() {
    if (controls_menu_mouse_engaged()) return MouseCtx::Menu;
    return Port::Hooks::CurrentGameState().place == Port::Hooks::GameState::PLACE_QUEST ? MouseCtx::Hunt : MouseCtx::Town;
}
// The keybinds' table a key or a button belongs to is latched as it goes down (a held key's release is the same
// button's, whatever the context became meanwhile): 0 Town, 1 Hunt
constexpr int kLatchN = SDL_SCANCODE_COUNT + 0x20;
unsigned char g_tab_on[kLatchN] = {}, g_tab_of[kLatchN] = {};
int latch_idx(int code) {
    if (code > 0 && code < SDL_SCANCODE_COUNT) return code;
    if (code > kKeyMouse && code < kKeyMouse + 0x20) return SDL_SCANCODE_COUNT + (code - kKeyMouse);
    return -1;
}
bool hunt_now() { return mouse_ctx() == MouseCtx::Hunt; }
void latch_code(int code) {
    const int i = latch_idx(code);
    if (i >= 0) g_tab_on[i] = 1, g_tab_of[i] = hunt_now();
}
void unlatch_code(int code) {
    const int i = latch_idx(code);
    if (i >= 0) g_tab_on[i] = 0;
}
int tab_of(int code) {
    const int i = latch_idx(code);
    return i >= 0 && g_tab_on[i] ? g_tab_of[i] : hunt_now();
}
const int* tab_keys(int b, int tab) { return tab ? g_set.binds.hunt[b] : g_set.binds.keys[b]; }
// Run (BIND_RUN): R while the weapon is sheathed (and in the menus and the towns: the pages); in a hunt with the weapon
// out Y. The R keybind is always R (R+X, R+A with the weapon out)
bool run_is_y() { return hunt_now() && Port::Hooks::CurrentGameState().weapon_drawn == 1; }
u32 run_bits() { return run_is_y() ? mh4n::kPadY : mh4n::kPadR; }
bool mouse_a_ok() {
    const Port::Hooks::GameState g = Port::Hooks::CurrentGameState();
    if (g.weapon_drawn == 1 || g.menu == 1 || g.front_end == 1) return true;
    return g.place != Port::Hooks::GameState::PLACE_TOWN && g.place != Port::Hooks::GameState::PLACE_QUEST;
}
// A modifier key (Ctrl, Alt, the Windows key; not Shift) on a keybind that presses something presses it only when
// tapped alone: let go with no other key or mouse button pressed meanwhile, and then as long as a wheel notch. With
// another key it is a shortcut's (Alt+Tab, Alt+Enter, Ctrl+V) and presses nothing: Alt is the lock-on and Ctrl the touch
// screen by default. On a stick's direction or Walk every key is held as it is (the MHGU port's)
constexpr int kMods = SDL_SCANCODE_RGUI - SDL_SCANCODE_LCTRL + 1;
bool g_mod_held[kMods] = {}, g_mod_spent[kMods] = {};
Uint64 g_mod_until[kMods] = {};
bool is_tap_mod(int code) {
    return code >= SDL_SCANCODE_LCTRL && code <= SDL_SCANCODE_RGUI && code != SDL_SCANCODE_LSHIFT && code != SDL_SCANCODE_RSHIFT;
}
bool bind_taps(int b) { return b >= BIND_A; }  // (a button's, a click's, the item bar's...: not moving, Walk, the camera)
void mods_spend() {  // (another key or button went down: the modifiers held are a shortcut's)
    for (int i = 0; i < kMods; i++)
        if (g_mod_held[i]) g_mod_spent[i] = true;
}
// In a menu, a window or a talk of the game's (the hooks' menu), the movement keys (W A S D) are the D-pad and push no
// Circle Pad: the game's cursor moves with the D-pad in its menus (the pause menu, the pouch, the item box, a shop, the
// quest board), not with the Circle Pad, as MHGU for PC's WASD (g_keys_menu: each controls_input)
bool g_keys_menu = false;
u32 g_click_pad[2] = {};          // (the menu mouse) the pad button a left, a right click took as it went down, held until it is let go
constexpr int kMenuPressMax = 48;
u32 g_menu_wheel[kMenuPressMax] = {};  // (the menu mouse) the presses waiting, one each: the wheel's notches (D-pad Up,
int g_menu_wheel_n = 0;                // Down), a click's on a menu's entry (the D-pad's way to it, then A: touch.cpp)
unsigned char g_menu_kind[kMenuPressMax] = {};  // each waiting press's origin: 0 the wheel, 1 a click, 2 the hover
u32 g_menu_wheel_hold = 0;        // the press held now (let go after its time)
unsigned char g_menu_hold_kind = 0;  // the held press's origin (as g_menu_kind)
u32 g_menu_release_frame = 0;        // the game's frame counter as the last press was let go
const int kMoveBinds[4] = {BIND_MOVE_UP, BIND_MOVE_DOWN, BIND_MOVE_LEFT, BIND_MOVE_RIGHT};
const u32 kMoveDpad[4] = {mh4n::kPadUp, mh4n::kPadDown, mh4n::kPadLeft, mh4n::kPadRight};
#endif
bool code_held(int code) {
    if (code > 0 && code < SDL_SCANCODE_COUNT) return g_keys[code];
    if (code > kKeyMouse && code <= kKeyMouse + SDL_BUTTON_X2) return (g_mouse_held >> (code - kKeyMouse) & 1) != 0;
    if (code == kKeyWheelUp || code == kKeyWheelDown) return SDL_GetTicks() < g_wheel_until[code - kKeyWheelUp];
    return false;
}
bool bind_held(int b) {
#ifdef __ANDROID__
    for (int k = 0; k < kBindKeys; k++)
        if (g_set.binds.keys[b][k] && code_held(g_set.binds.keys[b][k])) return true;
    return false;
#else
    for (int t = 0; t < 2; t++) {  // (Town's keys, Hunt's: a held one counts for the table it went down in)
        for (int k = 0; k < kBindKeys; k++) {
            const int code = tab_keys(b, t)[k];
            if (!code) continue;
            if (b == BIND_A && !g_mouse_a && is_mouse_code(code) && !is_click(code)) continue;
            if (bind_taps(b) && is_tap_mod(code)) {
                if (SDL_GetTicks() < g_mod_until[code - SDL_SCANCODE_LCTRL] && tab_of(code) == t) return true;
                continue;
            }
            if (b != BIND_RESET_ORDER && reset_order_code(code)) continue;  // (the Reset order button's alone)
            if (guild_quest_code(code)) continue;  // (the guild quest list's Select all / Show author alone)
            if (code_held(code) && tab_of(code) == t) return true;
        }
    }
    return false;
#endif
}
bool bind_has(int b, int code) {
#ifdef __ANDROID__
    const int* keys = g_set.binds.keys[b];
#else
    const int* keys = tab_keys(b, tab_of(code));  // (the table the key went down in: Hunt in a hunt, else Town)
#endif
    for (int k = 0; k < kBindKeys; k++)
        if (keys[k] == code) return true;
    return false;
}
#ifndef __ANDROID__
// (MH4G, 2026-12-17) While the combining screen's Reset order button shows (pc_reset_order_shown), a key of its keybind
// (Y by default) is that alone: no game button, no other keybind of the PC's (the game's Y keeps its other keys)
bool reset_order_code(int code) {
    if (!bind_has(BIND_RESET_ORDER, code)) return false;
    return pc_reset_order_shown();
}
#endif
// the right stick's click's buttons, as a controller's ([Controls] R3: the lock-on is no button, code_down)
u32 rstick_bits() { return g_set.r3 == R3_L ? mh4n::kPadL : g_set.r3 == R3_ZL ? ZL_BIT : g_set.r3 == R3_ZR ? ZR_BIT : 0; }
// what a key or a mouse button presses (several keybinds may share it)
u32 code_bits(int code) {
    u32 b = 0;
    if (reset_order_code(code) || guild_quest_code(code)) return 0;
    for (int i = 0; i < BINDS; i++) {
        if (!bind_has(i, code)) continue;
#ifndef __ANDROID__
        if (i == BIND_A && !g_mouse_a && is_mouse_code(code) && !is_click(code)) continue;  // (another button with the weapon sheathed)
        if (i == BIND_RUN) {  // (R, or Y with the weapon out in a hunt)
            b |= run_bits();
            continue;
        }
        for (int k = 0; k < 4; k++)  // (a menu's: the movement keys are the D-pad)
            if (g_keys_menu && i == kMoveBinds[k]) b |= kMoveDpad[k];
#endif
        if (BIND_BITS[i]) b |= BIND_BITS[i];
        else if (i == BIND_RSTICK) b |= rstick_bits();
        else if (i >= BIND_COMBO1 && i <= BIND_COMBO15) b |= touch_combo_buttons(i - BIND_COMBO1);
    }
    return b;
}

#ifndef __ANDROID__
// ---- (the PC) the pre-input ([Controls] PreInput): in a hunt, A, B, X or Y pressed while the hunter is in a move
// (an attack, a roll, an item's use...) is kept for a moment; if the game lets it go by (the move goes on as it was)
// and the hunter comes back to an idle action (standing, walking, the weapon out or away) within that moment, the
// press is made again then, once: the next move starts as the last one ends. R held with it (R+X, R+A) goes with it.
// A press the game takes (the move changes to another, not idle) is forgotten.
// The idle actions (the weapon out is each class's own) are learned as the hunt goes, with no need to stand still
// first: the action a move gives way to by itself (no button, no change of the stick for kNaturalMs) is idle - an
// attack's end gives the drawn stand or walk, a draw's the drawn stand; an action stayed in for kIdleLearnMs with no
// button too. An action seen to end by itself twice after the same time (within a seventh: a drink, a carve, a
// flinch, a fall) is a move, never idle. The sheathed stand and runs (0x43, 0x42, 0x04) are idle from the start. What
// is learned is kept in pre_input.txt in the home folder (lines "idle 000A0512", "move 00000123"), for the next start.
namespace pre {
constexpr u32 kFace = mh4n::kPadA | mh4n::kPadB | mh4n::kPadX | mh4n::kPadY;
constexpr u32 kCarry = mh4n::kPadR;
constexpr u32 kAnyButton = kFace | mh4n::kPadL | mh4n::kPadR | ZL_BIT | ZR_BIT;
constexpr Uint64 kIdleLearnMs = 1000, kLongMs = 3000, kNaturalMs = 500, kGapMs = 40;
const u32 kSeeds[] = {0x43, 0x42, 0x04};
std::vector<u32> g_idle(std::begin(kSeeds), std::end(kSeeds));  // (keys: action, or weapon << 16 | action, 0x500 up)
std::vector<u32> g_move;                                        // (seen to end by themselves: never idle)
std::vector<std::pair<u32, Uint64>> g_natural_ms;               // (an action's last end by itself: how long it lasted)
std::vector<u32> g_long;  // (stayed in kLongMs with no button: a stand, a walk - never a move, whatever ends it)
std::string g_file;      // pre_input.txt
bool g_moving = false;   // the Circle Pad pushed (the last turn's)
u32 g_key = ~0u;         // the hunter's action now (key), ~0 none (no hunt, a menu)
Uint64 g_key_since = 0;  // since when
Uint64 g_button_at = 0;  // a button last held (kAnyButton)
Uint64 g_input_at = 0;   // the buttons or the stick last changed
u32 g_last_bits = 0;
bool g_last_moving = false;
u32 g_bits = 0;          // the press kept, 0 none
u32 g_bits_key = 0;      // the action it was pressed in
Uint64 g_until = 0;
int g_phase = 0;         // the press made again: 1 let go first (still held), 2 pressed
u32 g_fire = 0, g_phase_frame = 0;
Uint64 g_phase_ms = 0;
u32 key_of(const Port::Hooks::GameState& g) {
    if (g.place != Port::Hooks::GameState::PLACE_QUEST || g.menu != 0 || g.action < 0 || g.weapon < 0) return ~0u;
    const u32 a = static_cast<u32>(g.action) & 0xffff;
    return a >= 0x500 ? static_cast<u32>(g.weapon) << 16 | a : a;
}
bool has(const std::vector<u32>& v, u32 k) { return std::find(v.begin(), v.end(), k) != v.end(); }
bool seed(u32 k) { return std::find(std::begin(kSeeds), std::end(kSeeds), k) != std::end(kSeeds); }
bool idle(u32 key) { return key != ~0u && has(g_idle, key) && !has(g_move, key); }
bool bow_raised(u32 key) {  // (a bow's aim, draw and shots: no button held in them with Bow Controls Type 2, never idle)
    static const u32 BOW[] = {0x565, 0x569, 0x505, 0x573, 0x56c, 0x576};
    return std::find(std::begin(BOW), std::end(BOW), key & 0xffff) != std::end(BOW);
}
void save() {
    if (g_file.empty()) return;
    std::ofstream f(g_file, std::ios::trunc);
    f << "version 2\n";  // (1: timed by the wall clock, pauses included - learned wrong, not read)
    for (u32 k : g_idle)
        if (!seed(k)) f << "idle " << std::hex << k << "\n";
    for (u32 k : g_move) f << "move " << std::hex << k << "\n";
}
void load(const std::string& dir) {
    g_file = dir + "/pre_input.txt";
    std::ifstream f(g_file);
    std::string what, hex;
    int n = 0;
    if (!(f >> what >> hex) || what != "version" || hex != "2") {
        if (f.is_open()) std::fprintf(stderr, "[Info] Controls: pre-input: pre_input.txt is of an older version, learned again\n");
        return;
    }
    while (f >> what >> hex) {
        const u32 k = static_cast<u32>(std::strtoul(hex.c_str(), nullptr, 16));
        if (what == "idle" && !has(g_idle, k)) g_idle.push_back(k), n++;
        if (what == "move" && !has(g_move, k) && !seed(k)) g_move.push_back(k), n++;
    }
    if (n) std::fprintf(stderr, "[Info] Controls: pre-input: %d actions known from pre_input.txt\n", n);
}
void learn_idle(u32 key, int weapon, const char* how) {
    if (key == ~0u || has(g_idle, key) || has(g_move, key) || bow_raised(key)) return;
    g_idle.push_back(key);
    std::fprintf(stderr, "[Info] Controls: pre-input: action %04X (weapon %d) learned as idle (%s)\n", key & 0xffff, weapon, how);
    save();
}
// `key` ended by itself after `ms`: twice after about the same time, a move
void ended_by_itself(u32 key, Uint64 ms, int weapon) {
    if (key == ~0u || seed(key) || has(g_move, key) || has(g_long, key) || ms > 5000) return;
    for (auto& [k, last] : g_natural_ms) {
        if (k != key) continue;
        const Uint64 d = ms > last ? ms - last : last - ms;
        if (d * 7 <= std::max(ms, last)) {
            g_move.push_back(key);
            std::fprintf(stderr, "[Info] Controls: pre-input: action %04X (weapon %d) is a move (ends by itself after %llu ms)\n",
                         key & 0xffff, weapon, static_cast<unsigned long long>(ms));
            save();
        }
        last = ms;
        return;
    }
    g_natural_ms.emplace_back(key, ms);
}
const char* names(u32 b) {
    static char s[24];
    s[0] = 0;
    if (b & mh4n::kPadR) std::strcat(s, "R+");
    if (b & mh4n::kPadA) std::strcat(s, "A");
    if (b & mh4n::kPadB) std::strcat(s, "B");
    if (b & mh4n::kPadX) std::strcat(s, "X");
    if (b & mh4n::kPadY) std::strcat(s, "Y");
    return s;
}
void drop(const char* why) {
    if (g_bits) std::fprintf(stderr, "[Info] Controls: pre-input %s dropped (%s)\n", names(g_bits), why);
    g_bits = 0;
}
// The game's own time, in ms: the wall clock's only while the game's frames go on (not while the settings, the HUD
// editor or anything else pauses it, nor across a load's stall over kStallMs), so a pause never times an action
constexpr Uint64 kStallMs = 100;
Uint64 g_clock = 0, g_clock_wall = 0;
u32 g_clock_frame = 0;
Uint64 game_clock(Uint64 wall, u32 frame) {
    if (frame != g_clock_frame && g_clock_wall && wall > g_clock_wall) g_clock += std::min(wall - g_clock_wall, kStallMs);
    if (frame != g_clock_frame || !g_clock_wall) g_clock_frame = frame, g_clock_wall = wall;
    return g_clock;
}
// bits: the game's buttons this turn, before; prev: the last turn's out. The buttons with the pre-input's
u32 apply(u32 bits, u32 prev, Uint64 wall) {
    const Port::Hooks::GameState g = Port::Hooks::CurrentGameState();
    const Uint64 now = game_clock(wall, g.frame);
    const u32 key = key_of(g);
    if (bits & kAnyButton) g_button_at = now;
    if (bits != g_last_bits || g_moving != g_last_moving) g_input_at = now;
    g_last_bits = bits, g_last_moving = g_moving;
    if (key != g_key) {
        if (key != ~0u && g_key != ~0u && now - g_input_at >= kNaturalMs) {  // (the last action ended by itself)
            // (only into an idle one: a stand cut by a monster's hit goes into a flinch, which is not)
            if (idle(key)) ended_by_itself(g_key, now - g_key_since, g.weapon);
            learn_idle(key, g.weapon, "a move gave way to it");
        }
        g_key = key, g_key_since = now;
    } else if (key != ~0u && now - g_key_since >= kIdleLearnMs && now - g_button_at >= kIdleLearnMs) {
        learn_idle(key, g.weapon, "stayed in");
        if (now - g_key_since >= kLongMs && now - g_button_at >= kLongMs && !has(g_long, key)) g_long.push_back(key);
    }
    if (g_phase) {  // (the press made again: let go, then pressed)
        if (key == ~0u) {
            g_phase = 0;
        } else if (g_phase == 1) {
            if (g.frame - g_phase_frame >= 2 && now - g_phase_ms >= kGapMs) g_phase = 2, g_phase_frame = g.frame, g_phase_ms = now;
            else bits &= ~(g_fire & kFace);
        }
        if (g_phase == 2) {
            if (g.frame - g_phase_frame >= 2 && now - g_phase_ms >= kMinPressMs) g_phase = 0;
            else bits |= g_fire;
        }
        return bits;
    }
    if (g_set.pre_input_ms <= 0 || key == ~0u) {
        if (key == ~0u) drop("no hunt, or a menu");
        else g_bits = 0;
        return bits;
    }
    if (const u32 fresh = bits & ~prev & kFace) {  // (a press now: kept unless the hunter is idle, the game's at once)
        if (idle(key) || (bits & mh4n::kPadL)) {  // (L held: X or B steps the coating / ammo list, never kept)
            g_bits = 0;
        } else {
            g_bits = fresh | (bits & kCarry), g_bits_key = key, g_until = now + g_set.pre_input_ms;
            if (g_debug) std::fprintf(stderr, "[Info] Controls: pre-input %s kept in action %04X\n", names(g_bits), key & 0xffff);
        }
        return bits;
    }
    if (!g_bits) return bits;
    if (now > g_until) {
        drop("its time is over");
    } else if (key != g_bits_key) {
        if (!idle(key)) {
            char why[48];
            std::snprintf(why, sizeof why, "the move went on to %04X", key & 0xffff);
            drop(why);
        } else {
            std::fprintf(stderr, "[Info] Controls: pre-input %s made again (%04X -> idle %04X)\n", names(g_bits),
                         g_bits_key & 0xffff, key & 0xffff);
            g_fire = g_bits, g_bits = 0;
            g_phase = prev & g_fire & kFace ? 1 : 2, g_phase_frame = g.frame, g_phase_ms = now;
            if (g_phase == 1) bits &= ~(g_fire & kFace);
            else bits |= g_fire;
        }
    }
    return bits;
}
}  // namespace pre
#endif

// The keyboard types into a text (the settings' keyboard, the game's text on the phone's keyboard): its keys are not the
// game's buttons meanwhile
bool typing() {
    SDL_Window* w = SDL_GetKeyboardFocus();
    return w && SDL_TextInputActive(w);
}

#ifndef __ANDROID__
// (2026-12-14, the owner's: "L (Q) held, the wheel is X and B") In a hunt, with the game's L held by its key (a bow's
// coating list, a bowgun's ammo list - the game's own L + X / B), each wheel notch presses X (up) or B (down) instead of
// turning the item bar. The game takes X or B only a while after L went down (the touch controls' ammo steps wait 380 ms)
namespace ammo_hold {
constexpr Uint64 kLeadMs = 380, kPressMs = 80, kGapMs = 90;
Uint64 since = 0;        // SDL_GetTicks as L's key went down, 0 not held
int queued = 0;          // the wheel's steps waiting: > 0 X's, < 0 B's
u32 press = 0;           // X or B held now
Uint64 press_until = 0, next_at = 0;
bool active() {
    if (touch_editing() || !bind_held(BIND_L)) return false;
    const Port::Hooks::GameState g = Port::Hooks::CurrentGameState();
    return g.place == Port::Hooks::GameState::PLACE_QUEST && g.menu == 0 && g.ranged != 0;  // (a bow, a bowgun alone)
}
void step(int dir) { queued = std::clamp(queued + dir, -3, 3); }
u32 bits() {
    const Uint64 now = SDL_GetTicks();
    if (!active()) {
        since = 0, queued = 0, press = 0;
        return 0;
    }
    if (!since) since = now, next_at = now + kLeadMs, queued = 0, press = 0;
    if (press && now >= press_until) press = 0, next_at = now + kGapMs;
    if (!press && queued && now >= next_at) {
        press = queued > 0 ? mh4n::kPadX : mh4n::kPadB, press_until = now + kPressMs;
        queued += queued > 0 ? -1 : 1;
    }
    return press;
}
}  // namespace ammo_hold
#endif

u32 keys_held() {
    u32 b = 0;
    for (int i = 0; i < BINDS; i++) {
        if (!bind_held(i)) continue;
#ifndef __ANDROID__
        if (i == BIND_RUN) {
            b |= run_bits();
            continue;
        }
#endif
        if (BIND_BITS[i]) b |= BIND_BITS[i];
        else if (i == BIND_RSTICK) b |= rstick_bits();
        else if (i >= BIND_COMBO1 && i <= BIND_COMBO15) b |= touch_combo_buttons(i - BIND_COMBO1);
    }
#ifndef __ANDROID__
    for (int k = 0; k < 4; k++)  // (a menu's: the movement keys are the D-pad)
        if (g_keys_menu && bind_held(kMoveBinds[k])) b |= kMoveDpad[k];
    b |= g_click_pad[0] | g_click_pad[1];      // (the menu mouse's clicks, as they went down)
    b |= g_menu_wheel_hold;                    // (and its wheel's press)
    b |= ammo_hold::bits();                    // (L held: the wheel's X or B)
#endif
    return b;
}

// (not while the settings are open: a press there is the settings', and its release must not reach the game after them)
void pressed(u32 bits) {
    const bool module = town_takes_pad() || weapon_tree_takes_pad();  // (town.h; 1.0.2: the Smithy's weapon tree)
    if (module && !ui_menu_up() && !padmap_active()) g_town_presses |= bits;  // (however short)
    if (ui_menu_up() || padmap_active() || module || settings_panel_thanks_open()) return;  // (1.0.2: the chat afloat: the game's)
#ifndef __ANDROID__
    if (touch_editing() || pc_help_open()) return;  // (the HUD editor, the list of the controls: theirs)
#endif
    const Uint64 now = SDL_GetTicks();
    for (u32 b = bits; b; b &= b - 1) g_down_at[__builtin_ctz(b)] = now;
}

// START or SELECT went down: with the other one held on the same controller, the settings open (or close)
bool chord(SDL_Gamepad* p, SDL_GamepadButton b) {
    if (b != SDL_GAMEPAD_BUTTON_START && b != SDL_GAMEPAD_BUTTON_BACK) return false;
    const SDL_GamepadButton other = b == SDL_GAMEPAD_BUTTON_START ? SDL_GAMEPAD_BUTTON_BACK : SDL_GAMEPAD_BUTTON_START;
    if (!SDL_GetGamepadButton(p, other)) return false;
    if (!ui_settings_open() && combo_bits(other)) return false;  // (SELECT a combined button's: not SELECT now)
    g_chord = true;
    g_down_at[__builtin_ctz(mh4n::kPadStart)] = g_down_at[__builtin_ctz(mh4n::kPadSelect)] = 0;  // (the first one's press)
    if (ui_settings_open()) {
        std::fprintf(stderr, "[Info] Controls: START + SELECT: the settings close\n");
        settings_panel_request_close();
    } else {
        std::fprintf(stderr, "[Info] Controls: START + SELECT: the settings\n");
        ui_open_settings();
    }
    return true;
}

// ---- sticks
struct Vec {
    float x = 0, y = 0;
};
// SDL's axes (y down) as a stick with y up, past the dead zone and scaled from its edge, at most 1 long
Vec stick(SDL_Gamepad* p, SDL_GamepadAxis ax, SDL_GamepadAxis ay) {
    Vec v{SDL_GetGamepadAxis(p, ax) / 32767.0f, -SDL_GetGamepadAxis(p, ay) / 32767.0f};
    const float m = std::hypot(v.x, v.y);
    if (m <= g_set.deadzone || m <= 0) return {};
    const float k = std::min(1.0f, (m - g_set.deadzone) / std::max(.01f, 1.0f - g_set.deadzone)) / m;
    return {v.x * k, v.y * k};
}

Vec add(Vec a, Vec b) {
    Vec v{a.x + b.x, a.y + b.y};
    const float m = std::hypot(v.x, v.y);
    if (m > 1) v.x /= m, v.y /= m;
    return v;
}

std::int16_t units(float v) {
    return static_cast<std::int16_t>(std::lround(std::clamp(v, -1.0f, 1.0f) * kCircle));
}

#ifndef __ANDROID__
// (the PC, [Controls] RunUTurn on) Two opposite movement keys held at once (W still down as S goes down): the one pressed
// last wins, not a still stick - the hunter would stop dead before turning round
unsigned g_bind_seq = 0;
unsigned g_bind_down[BINDS] = {};
bool g_bind_was[BINDS] = {};
int held_last(int a, int b) {  // 1 a, -1 b, 0 neither (a and b: opposite directions)
    const bool ha = bind_held(a), hb = bind_held(b);
    if (ha && !g_bind_was[a]) g_bind_down[a] = ++g_bind_seq;
    if (hb && !g_bind_was[b]) g_bind_down[b] = ++g_bind_seq;
    g_bind_was[a] = ha, g_bind_was[b] = hb;
    if (ha && hb && g_set.run_uturn_ms > 0) return g_bind_down[a] > g_bind_down[b] ? 1 : -1;
    return ha - hb;
}
#endif
Vec keys_stick(int up, int down, int left, int right, bool walk) {  // (BIND_*: a stick's four directions)
#ifndef __ANDROID__
    Vec v{static_cast<float>(held_last(right, left)), static_cast<float>(held_last(up, down))};
#else
    Vec v{static_cast<float>(bind_held(right) - bind_held(left)), static_cast<float>(bind_held(up) - bind_held(down))};
#endif
    float k = walk ? kWalk : 1.0f;
    if (v.x != 0 && v.y != 0) k *= .7071f;  // (diagonals as long as the rest)
    return {v.x * k, v.y * k};
}

#ifndef __ANDROID__
// ---- (the PC) the run's U-turn ([Controls] RunUTurn): in a hunt, the weapon sheathed and the hunter running (0x42,
// 0x04), the Circle Pad turned the other way (more than kReverse from where it went) is not handed to the game at once
// - the game stops the hunter dead, then turns him round. It sweeps round instead, through the left or the right, in
// the setting's time for half a turn, so the hunter runs a tight curve and comes back without stopping. The side: the
// one the new direction leans to, else the one the stick last leaned to while running (a curve goes on as it went),
// else the left. The stick let go for less than kGapMs while running (one key let go before the other went down) keeps
// the last direction, so a key's change is a turn too, not a stop. Anything else (the weapon out, a menu, a stand, a
// walk, a roll) is the stick as it is
namespace uturn {
constexpr float kPi = 3.14159265f;
constexpr float kReverse = 135.0f * kPi / 180.0f;
constexpr float kMoving = 0.2f;
constexpr Uint64 kGapMs = 70, kSideMs = 1500;
bool g_have = false;       // the last direction handed on (a run's)
float g_angle = 0, g_mag = 0;
bool g_turning = false;
float g_target = 0;        // the direction the sweep goes to
int g_side = 1;            // the sweep's sense: 1 to the left (anticlockwise), -1 to the right
int g_lean = 0;            // the side the stick last leaned to while running, 0 none
Uint64 g_lean_at = 0, g_gap_since = 0;
float wrap(float a) {
    while (a > kPi) a -= 2 * kPi;
    while (a < -kPi) a += 2 * kPi;
    return a;
}
void reset() { g_have = g_turning = false, g_gap_since = 0, g_lean = 0; }
Vec at(float a, float m) { return {std::cos(a) * m, std::sin(a) * m}; }
// one step of the sweep toward g_target; the direction handed on
Vec sweep(float dt) {
    const float d = wrap(g_target - g_angle);
    // (still the other way: round by the side chosen; less than kReverse off now - the stick moved again - the short way)
    const int sense = std::fabs(d) > kReverse ? g_side : (d >= 0 ? 1 : -1);
    const float step = kPi * dt * 1000.0f / static_cast<float>(std::max(1, g_set.run_uturn_ms));
    if (step >= std::fabs(d) && std::fabs(d) <= kReverse) {
        g_angle = g_target, g_turning = false;
        std::fprintf(stderr, "[input] run U-turn: done\n");
    } else {
        g_angle = wrap(g_angle + sense * step);
    }
    return at(g_angle, g_mag);
}
Vec apply(Vec in, Uint64 now, float dt) {
    const Port::Hooks::GameState g = Port::Hooks::CurrentGameState();
    const bool context = g_set.run_uturn_ms > 0 && !g_keys_menu && g.place == Port::Hooks::GameState::PLACE_QUEST &&
                         g.menu == 0 && g.weapon_drawn == 0;
    if (!context) {
        if (g_turning) std::fprintf(stderr, "[input] run U-turn: let go (the weapon, a menu)\n");
        reset();
        return in;
    }
    const bool running = g.action == 0x42 || g.action == 0x04;
    const float m = std::hypot(in.x, in.y);
    const float a = std::atan2(in.y, in.x);
    if (m < kMoving) {
        // (let go: a moment's gap kept, the sweep going on; then let go for good)
        if (!g_have || (!running && !g_turning)) return reset(), in;
        if (!g_gap_since) g_gap_since = now;
        if (now - g_gap_since > kGapMs) {
            if (g_turning) std::fprintf(stderr, "[input] run U-turn: let go (the stick let go)\n");
            return reset(), in;
        }
        return g_turning ? sweep(dt) : at(g_angle, g_mag);
    }
    g_gap_since = 0;
    if (g_turning) {
        g_target = a, g_mag = std::max(m, g_mag);
        return sweep(dt);
    }
    if (g_have && running) {
        const float d = wrap(a - g_angle);
        if (std::fabs(d) > kReverse) {
            g_turning = true, g_target = a, g_mag = std::max(m, g_mag);
            const char* why;
            if (std::fabs(d) < kPi - .1f) g_side = d > 0 ? 1 : -1, why = "the new direction's lean";
            else if (g_lean && now - g_lean_at < kSideMs) g_side = g_lean, why = "the curve run";
            else g_side = 1, why = "none: the left";
            std::fprintf(stderr, "[input] run U-turn: %.0f degrees, round to the %s (%s, %d ms for half a turn)\n",
                         std::fabs(d) * 180 / kPi, g_side > 0 ? "left" : "right", why, g_set.run_uturn_ms);
            return sweep(dt);
        }
        if (std::fabs(d) > .05f && std::fabs(d) < kPi / 2) g_lean = d > 0 ? 1 : -1, g_lean_at = now;
    }
    if (!running) g_lean = 0;
    g_have = running, g_angle = a, g_mag = m;
    return in;
}
}  // namespace uturn

// ---- (the PC) the controller's compass ([Controls] PadCompass, controls.h; the owner's plan, 2026-12-17): the touch
// screen's actions the PC gives keys to (pc_input.cpp's pc_bind_pressed), for a controller. In a hunt (no menu): R3 the
// target camera's next (the keyboard's Y: one monster on / off, two the first, the second, off - the lock-on is not
// R3's there any more), ZR the Special Attack (the kick sheathed), ZL held the compass: eight actions round the top
// screen's middle (touch.cpp draws it), picked by the right stick (the camera does not turn meanwhile; the left stick
// still walks). In a town: ZR the World Map, ZL held the town's compass. The pick is done as the setting says: ZL let
// go (zl), the right stick let go back to the middle (stick), or both let go, whichever is last (both). Out of these
// places ZL and ZR are the game's as before; a combined button on a trigger keeps it
namespace compass {
constexpr float kPi = 3.14159265f;
constexpr float kOut = .55f, kIn = .35f;  // (the right stick past kOut picks a direction; back under kIn it is in the middle)
// (0 up, then clockwise; -1 nothing there)
constexpr int kHunt[8] = {BIND_SCREEN_ITEM1, BIND_SCREEN_ITEM1 + 1, BIND_SCREEN_ITEM1 + 2, BIND_SCREEN_ITEM1 + 3,
                          BIND_COMBINE,      BIND_WEAPON_PANEL,     BIND_MARK,             BIND_GESTURE};
constexpr int kTown[8] = {BIND_WORLD_MAP, BIND_TOWN_HIRE, BIND_TOWN_CARDS, -1, BIND_TOWN_FRIENDS, -1, BIND_TOWN_GESTURES, -1};
int g_open = COMPASS_NONE;  // (the place it was opened in; NONE: shut)
int g_sel = -1;             // (the direction picked, 0..7)
bool g_zl = false;          // (ZL held, while open)
bool g_out = false;         // (the right stick out of the middle)
bool g_zr_ours = false;     // (ZR went down as ours: its let go is ours too)
int place() {
    if (g_set.compass == COMPASS_OFF || ui_settings_open() || !Port::Hooks::Mh4gMenus()) return COMPASS_NONE;
    const Port::Hooks::GameState g = Port::Hooks::CurrentGameState();
    if (g.menu != 0 || g.front_end == 1) return COMPASS_NONE;
    if (g.place == Port::Hooks::GameState::PLACE_QUEST) return COMPASS_HUNT;
    if (g.place == Port::Hooks::GameState::PLACE_TOWN) return COMPASS_TOWN;
    return COMPASS_NONE;
}
const int* table(int where) { return where == COMPASS_HUNT ? kHunt : where == COMPASS_TOWN ? kTown : nullptr; }
void shut(const char* why) {
    if (g_open != COMPASS_NONE) std::fprintf(stderr, "[input] compass: shut (%s)\n", why);
    g_open = COMPASS_NONE, g_sel = -1, g_zl = false, g_out = false;
}
void fire(const char* why) {
    const int* t = table(g_open);
    const int bind = t && g_sel >= 0 ? t[g_sel] : -1;
    if (bind >= 0) {
        std::fprintf(stderr, "[input] compass: direction %d, %s (%s)\n", g_sel, kBindNames[bind], why);
        shut("done");
        pc_bind_pressed(bind);
        return;
    }
    shut(g_sel >= 0 ? "an empty direction" : "nothing picked");
}
bool g_guild_ours[2] = {};  // (ZL / ZR went down on the guild quest list: their let go is ours too)
// A trigger past its point or back (now): true when it is ours, and the game gets nothing of it
bool trigger(bool left, bool now) {
    // (MH4G, the player's ask of 2026-12-17) the guild quest list (ui532): ZL its Select all, ZR its Show author, as the
    // keyboard's Z and C (pc_input.cpp)
    if (now && !ui_settings_open() && pc_guild_quests_shown()) {
        g_guild_ours[left ? 0 : 1] = true;
        std::fprintf(stderr, "[input] controller %s: the guild quest list's %s\n", left ? "ZL" : "ZR",
                     kGuildQuestKeys[left ? 0 : 1].what);
        pc_guild_quest_pressed(left ? 0 : 1);
        return true;
    }
    if (!now && g_guild_ours[left ? 0 : 1]) {
        g_guild_ours[left ? 0 : 1] = false;
        return true;
    }
    if (left) {
        if (now) {
            const int where = place();
            if (where == COMPASS_NONE) return false;
            g_open = where, g_sel = -1, g_zl = true, g_out = false;
            std::fprintf(stderr, "[input] compass: open (%s)\n", where == COMPASS_HUNT ? "a hunt" : "a town");
            return true;
        }
        if (g_open == COMPASS_NONE) return false;
        g_zl = false;
        if (g_set.compass == COMPASS_ZL) fire("ZL let go");
        else if (g_set.compass == COMPASS_STICK) shut("ZL let go");
        else if (!g_out) fire("ZL let go, the stick in the middle");  // (both: else when the stick comes back)
        return true;
    }
    if (!now) {
        const bool ours = g_zr_ours;
        g_zr_ours = false;
        return ours;
    }
    const int where = place();
    if (where == COMPASS_NONE) return false;
    g_zr_ours = true;
    std::fprintf(stderr, "[input] ZR: %s\n", where == COMPASS_HUNT ? "the Special Attack" : "the World Map");
    pc_bind_pressed(where == COMPASS_HUNT ? BIND_SPECIAL_ATTACK : BIND_WORLD_MAP);
    return true;
}
// Each turn of the loop, the controller's right stick: true while the compass is open (the stick is its, not the
// camera's)
bool update(Vec r) {
    if (g_open == COMPASS_NONE) return false;
    if (ui_settings_open() || place() != g_open) {
        shut("the place changed");
        return false;
    }
    const float m = std::hypot(r.x, r.y);
    if (m > kOut) {
        const float a = std::atan2(r.x, r.y);  // (0 up, clockwise)
        int d = static_cast<int>(std::lround(a / (kPi / 4)));
        g_sel = (d % 8 + 8) % 8, g_out = true;
    } else if (m < kIn && g_out) {
        g_out = false;
        if (g_set.compass == COMPASS_ZL) g_sel = -1;  // (back in the middle: nothing picked)
        else if (g_set.compass == COMPASS_STICK) {
            const bool zl = g_zl;
            fire("the stick let go");
            if (zl && (g_open = place()) != COMPASS_NONE) g_zl = true;  // (ZL still held: open for another)
            return true;
        } else if (!g_zl) {
            fire("the stick let go, ZL let go");
            return true;
        }
    }
    return true;
}
// A controller's button down: R3 in a hunt is the target camera's
bool r3_down(SDL_GamepadButton b) {
    if (b != SDL_GAMEPAD_BUTTON_RIGHT_STICK || place() != COMPASS_HUNT) return false;
    pc_bind_pressed(BIND_TARGET_CYCLE);
    return true;
}
}  // namespace compass
// ---- (the PC, a test) A controller of SDL's own (a virtual gamepad) played from a file, for testing the controller's
// paths with no controller at hand: MH4G_PAD_TEST=<a file's path>. The gamepad is attached at the first turn of the
// loop; then every half second the file is looked for, and once there its steps are played and it is renamed to
// <path>.done (another can then be dropped). A step a line: "<wait ms> button <name> <0|1>" or "<wait ms> axis <name>
// <value>" (the wait after the step before; names as SDL's mappings: a, b, x, y, leftshoulder, rightstick, start, ...;
// leftx, lefty, rightx, righty, lefttrigger, righttrigger), the value -1 .. 1 for a stick (y: -1 up), 0 .. 1 for a
// trigger; "#" a comment. Its buttons are by place, as any controller's (SDL's south = the game's B). Log "[pad test]"
namespace padtest {
struct Step {
    Uint64 wait;
    bool axis;
    int index;
    float value;
};
const char* g_path = nullptr;
SDL_Joystick* g_joy = nullptr;
std::vector<Step> g_steps;
size_t g_next = 0;
Uint64 g_at = 0, g_looked = 0;
void load(const char* path) {
    std::ifstream in(path);
    if (!in) return;
    std::vector<Step> steps;
    std::string line;
    int n = 0;
    while (std::getline(in, line)) {
        n++;
        if (const size_t h = line.find('#'); h != std::string::npos) line.resize(h);
        std::istringstream ss(line);
        long long wait;
        std::string kind, name;
        float value;
        if (!(ss >> wait)) continue;
        if (!(ss >> kind >> name >> value)) {
            std::fprintf(stderr, "[pad test] line %d: not <wait> button|axis <name> <value>\n", n);
            continue;
        }
        Step s{static_cast<Uint64>(std::max(0LL, wait)), kind == "axis", -1, value};
        s.index = s.axis ? static_cast<int>(SDL_GetGamepadAxisFromString(name.c_str()))
                         : static_cast<int>(SDL_GetGamepadButtonFromString(name.c_str()));
        if (s.index < 0) {
            std::fprintf(stderr, "[pad test] line %d: no %s named %s\n", n, s.axis ? "axis" : "button", name.c_str());
            continue;
        }
        steps.push_back(s);
    }
    in.close();
    const std::string done = std::string(path) + ".done";
    std::remove(done.c_str());
    std::rename(path, done.c_str());
    g_steps = std::move(steps), g_next = 0, g_at = SDL_GetTicks();
    std::fprintf(stderr, "[pad test] %zu steps from %s\n", g_steps.size(), path);
}
void poll() {
    static bool tried = false;
    if (!tried) {
        tried = true;
        g_path = SDL_getenv("MH4G_PAD_TEST");
        if (!g_path || !*g_path) return void(g_path = nullptr);
        SDL_VirtualJoystickDesc desc;
        SDL_INIT_INTERFACE(&desc);
        desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
        desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
        desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
        desc.name = "MH4G pad test";
        const SDL_JoystickID id = SDL_AttachVirtualJoystick(&desc);
        g_joy = id ? SDL_OpenJoystick(id) : nullptr;
        std::fprintf(stderr, "[pad test] virtual gamepad %s (%s); steps from %s\n", g_joy ? "attached" : "not attached",
                     g_joy ? "ok" : SDL_GetError(), g_path);
        if (!g_joy) g_path = nullptr;
        return;
    }
    if (!g_path) return;
    const Uint64 now = SDL_GetTicks();
    if (g_next >= g_steps.size()) {
        if (now - g_looked >= 500) g_looked = now, load(g_path);
        return;
    }
    while (g_next < g_steps.size() && now - g_at >= g_steps[g_next].wait) {
        const Step& s = g_steps[g_next++];
        g_at += s.wait;
        if (s.axis) {
            const bool trigger = s.index == SDL_GAMEPAD_AXIS_LEFT_TRIGGER || s.index == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER;
            const float v = std::clamp(s.value, trigger ? 0.0f : -1.0f, 1.0f);
            const int raw = trigger ? static_cast<int>(-32768 + v * 65535) : static_cast<int>(v * 32767);
            SDL_SetJoystickVirtualAxis(g_joy, s.index, static_cast<Sint16>(std::clamp(raw, -32768, 32767)));
            std::fprintf(stderr, "[pad test] axis %s %.2f\n", SDL_GetGamepadStringForAxis((SDL_GamepadAxis)s.index), v);
        } else {
            SDL_SetJoystickVirtualButton(g_joy, s.index, s.value != 0);
            std::fprintf(stderr, "[pad test] button %s %s\n", SDL_GetGamepadStringForButton((SDL_GamepadButton)s.index),
                         s.value != 0 ? "down" : "up");
        }
        if (g_next == g_steps.size()) std::fprintf(stderr, "[pad test] done\n");
    }
}
}  // namespace padtest
bool compass_trigger_ours(bool left) {
    if (compass::g_guild_ours[left ? 0 : 1]) return true;  // (the guild quest list's: held, no ZL / ZR for the game)
    return left ? compass::g_open != COMPASS_NONE : compass::g_zr_ours;
}
bool compass_r3_ours(SDL_GamepadButton b) { return b == SDL_GAMEPAD_BUTTON_RIGHT_STICK && compass::place() == COMPASS_HUNT; }
bool reset_order_pad(SDL_Gamepad* p, SDL_GamepadButton b) {
    return !ui_settings_open() && !combo_bits(b) && button_bit(p, b) == mh4n::kPadR && pc_reset_order_shown();
}
#endif

// ---- the test script (MH4U_TEST_INPUT)
struct Step {
    u32 start = 0, len = 0;
    int kind = 0;  // 0 buttons, 1 the Circle Pad, 2 the C-stick, 3 a touch, 4 a button of the test controller's
    u32 bits = 0;  // (4: its SDL_GamepadButton)
    float x = 0, y = 0;
};
std::vector<Step> g_script;
u32 g_script_end = 0;
bool g_script_over = true, g_script_touch = false;

u32 script_button(const std::string& name) {
    static const std::pair<const char*, u32> names[] = {
        {"A", mh4n::kPadA},         {"B", mh4n::kPadB},         {"X", mh4n::kPadX},       {"Y", mh4n::kPadY},
        {"L", mh4n::kPadL},         {"R", mh4n::kPadR},         {"ZL", ZL_BIT},           {"ZR", ZR_BIT},
        {"START", mh4n::kPadStart}, {"SELECT", mh4n::kPadSelect}, {"UP", mh4n::kPadUp},   {"DOWN", mh4n::kPadDown},
        {"LEFT", mh4n::kPadLeft},   {"RIGHT", mh4n::kPadRight}};
    for (const auto& [n, b] : names)
        if (name == n) return b;
    return 0;
}
// (the log's names of the game's buttons: MH4U_PAD_DEBUG)
std::string script_names(u32 bits) {
    static const char* const names[16] = {"A", "B", "SELECT", "START", "RIGHT", "LEFT", "UP", "DOWN",
                                          "R", "L", "X", "Y", "", "", "ZL", "ZR"};
    std::string t;
    for (int i = 0; i < 16; i++)
        if (bits >> i & 1) t += (t.empty() ? "" : "+") + std::string(names[i]);
    return t.empty() ? "none" : t;
}
SDL_Joystick* g_test_pad = nullptr;  // MH4U_TEST_JOYSTICK=pad: the virtual controller the script presses (PAD)

void script_load(const char* path, u32 until) {
    std::ifstream in(path);
    if (!in) {
        std::fprintf(stderr, "[Info] Controls: no test script at %s\n", path);
        return;
    }
    std::string line;
    int bad = 0;
    while (std::getline(in, line)) {
        line = line.substr(0, line.find('#'));
        for (char& c : line)
            if (c == ',' || c == '\r' || c == '\t') c = ' ';
        std::istringstream words(line);
        std::string w;
        while (words >> w) {
            std::vector<std::string> f;
            std::stringstream parts(w);
            std::string part;
            while (std::getline(parts, part, ':')) f.push_back(part);
            Step st;
            if (f.size() < 3 || f.front()[0] != 'f' || f.back()[0] != 'f') {
                ++bad;
                continue;
            }
            st.start = static_cast<u32>(std::atol(f.front().c_str() + 1));
            st.len = static_cast<u32>(std::atol(f.back().c_str() + 1));
            const std::string& kind = f[1];
            if ((kind == "CIRCLE" || kind == "CSTICK" || kind == "TOUCH") && f.size() == 5) {
                st.kind = kind == "CIRCLE" ? 1 : kind == "CSTICK" ? 2 : 3;
                st.x = static_cast<float>(std::atof(f[2].c_str()));
                st.y = static_cast<float>(std::atof(f[3].c_str()));
            } else if (f.size() == 3 && script_button(kind)) {
                st.bits = script_button(kind);
            } else if (kind == "PAD" && f.size() == 4 && g_test_pad &&
                       SDL_GetGamepadButtonFromString(f[2].c_str()) != SDL_GAMEPAD_BUTTON_INVALID) {
                st.kind = 4, st.bits = static_cast<u32>(SDL_GetGamepadButtonFromString(f[2].c_str()));
            } else {
                ++bad;
                continue;
            }
            if (until && st.start >= until) continue;
            if (until) st.len = std::min(st.len, until - st.start);
            g_script.push_back(st);
            g_script_end = std::max(g_script_end, st.start + st.len);
        }
    }
    g_script_over = g_script.empty();
    std::fprintf(stderr, "[Info] Controls: test script %s: %zu steps to frame %u (%d not understood), beside the controls\n",
                 path, g_script.size(), g_script_end, bad);
}

void script_input(u32 frame, ControlsInput& out) {
    if (g_script_over) return;
    bool touch = false;
    int tx = 0, ty = 0;
    bool pad[SDL_GAMEPAD_BUTTON_COUNT] = {};
    for (const Step& st : g_script) {
        if (frame < st.start || frame >= st.start + st.len) continue;
        if (st.kind == 4) pad[st.bits] = true;
        switch (st.kind) {
        case 0: out.buttons |= st.bits & 0xfff, out.zl |= (st.bits & ZL_BIT) != 0, out.zr |= (st.bits & ZR_BIT) != 0; break;
        case 1: out.circle_x = units(st.x), out.circle_y = units(st.y); break;
        case 2: out.cstick_x = units(st.x), out.cstick_y = units(st.y); break;
        case 3: touch = true, tx = static_cast<int>(st.x), ty = static_cast<int>(st.y); break;
        }
    }
    if (touch || g_script_touch) {
        if (g_set_touch) g_set_touch(touch, tx, ty);
        g_script_touch = touch;
    }
    static bool pad_was[SDL_GAMEPAD_BUTTON_COUNT] = {};
    for (int b = 0; g_test_pad && b < SDL_GAMEPAD_BUTTON_COUNT; b++)
        if (pad[b] != pad_was[b]) {
            SDL_SetJoystickVirtualButton(g_test_pad, b, pad[b]);  // (its events come with the next ones)
            pad_was[b] = pad[b];
        }
    if (frame >= g_script_end) {
        g_script_over = true;
        std::fprintf(stderr, "[Info] Controls: the test script is over at frame %u\n", frame);
    }
}


// ---- a keyboard with letters and a mouse connected (GameActivity.keyboardMouse, the MHGU port's): asked at the start,
// soon after a keyboard or a mouse comes or goes (kbm_soon) and every 2 s
int g_kbm = 0;  // (1 a keyboard, 2 a mouse)
Uint64 g_kbm_next = 0;
void kbm_soon() { g_kbm_next = SDL_GetTicks() + 500; }
#ifndef __ANDROID__
// (the PC: a keyboard and a mouse are always there)
void kbm_poll() {
    if (g_kbm == 3) return;
    g_kbm = 3;
    std::fprintf(stderr, "[input] keyboard and mouse: the settings' Controls show Keybinds and the mouse's speed\n");
}
#else
void kbm_poll() {
    static bool failed = false;
    static int said = -1;
    const Uint64 now = SDL_GetTicks();
    if (failed || now < g_kbm_next) return;
    g_kbm_next = now + 2000;
    auto* env = static_cast<JNIEnv*>(SDL_GetAndroidJNIEnv());
    auto act = env ? static_cast<jobject>(SDL_GetAndroidActivity()) : nullptr;
    if (!act) return;
    jclass cls = env->GetObjectClass(act);
    jmethodID m = cls ? env->GetStaticMethodID(cls, "keyboardMouse", "()I") : nullptr;
    int bits = 0;
    if (!env->ExceptionCheck() && m) bits = env->CallStaticIntMethod(cls, m);
    if (env->ExceptionCheck()) {
        env->ExceptionDescribe(), env->ExceptionClear();
        if (!m) failed = true, std::fprintf(stderr, "[input] GameActivity.keyboardMouse is missing: no Keybinds on the phone\n");
        bits = 0;
    }
    if (cls) env->DeleteLocalRef(cls);
    env->DeleteLocalRef(act);
    g_kbm = bits;
    if (bits != said)
        std::fprintf(stderr, "[input] keyboard %s, mouse %s%s\n", bits & 1 ? "connected" : "none", bits & 2 ? "connected" : "none",
                     bits == 3 ? ": the settings' Controls show Keybinds and the mouse's speed" : said == 3 ? ": Keybinds hidden again" : "");
    said = bits;
}
#endif

// ---- a key or a mouse button went down (not while the settings are open: pressed() says so): the buttons of the
// keybinds it is on, and what the stick's clicks and the item bar's keybinds do at once
bool code_used(int code) {
    for (int i = 0; i < BINDS; i++)
        if (bind_has(i, code)) return true;
    return false;
}
void code_down(int code) {
    pressed(code_bits(code));
#ifndef __ANDROID__
    if (touch_editing() || pc_help_open()) {  // (the list of the controls: its own key hides it)
        if (pc_help_open() && bind_has(BIND_HELP, code)) pc_bind_pressed(BIND_HELP);
        return;
    }
#endif
    if (ui_menu_up() || padmap_active() || settings_panel_thanks_open() || typing()) return;
    if (bind_has(BIND_RSTICK, code) && (weapon_tree_is_open() || weapon_tree_available())) {  // (1.0.2: the Smithy's tree)
        if (weapon_tree_is_open()) weapon_tree_close();
        else weapon_tree_open(true);
    } else if (bind_has(BIND_RSTICK, code) && g_set.r3 == R3_LOCKON) {
        touch_lock_key();  // (a controller's right stick click's)
    }
    if (bind_has(BIND_LSTICK, code)) {  // (the left stick's click: the town's list as the controller's, else the touch screen)
        if (g_set.town == TOWN_L3 && town_list_open()) town_close();
        else if (g_set.town == TOWN_L3 && town_available()) town_open(true);
        else ui_toggle_bottom();
    }
    if (bind_has(BIND_ITEM_LEFT, code)) touch_item_key(-1);
    if (bind_has(BIND_ITEM_RIGHT, code)) touch_item_key(1);
#ifndef __ANDROID__
    if (reset_order_code(code)) {  // (the combining screen's Reset order: that alone)
        pc_bind_pressed(BIND_RESET_ORDER);
        return;
    }
    if (const int g = pc_guild_quest_key(code); g >= 0) {  // (the guild quest list's Select all / Show author: Z, C)
        pc_guild_quest_pressed(g);
        return;
    }
    for (int i = BIND_HELP; i < BINDS; i++)  // (the PC's own: the controls' list, the touch screen's shortcuts)
        if (bind_has(i, code)) pc_bind_pressed(i);
#endif
}

// ---- the mouse: captured (relative mode) by a left click on the game's picture while a keyboard and a mouse are
// connected, let go by Escape, the settings, a text being typed or the app going away. A click on the touch screen or on a
// touch control is a tap there, as in 0.1.9.3 (SDL makes a finger of each left click: touch.cpp says where it landed), and
// captures nothing. Its movement turns the camera (the port's hook where the game's camera takes it, else the C-stick by
// its speed), its buttons and wheel press what [Keybinds] says, and while it is captured its clicks make no taps (the
// hidden pointer's place is nobody's). A finger's own mouse events (SDL makes one of each touch) are never the mouse's
bool g_mouse_grab = false;      // the player's choice: clicked in (true), or Escape, the app away (false)
bool g_mouse_captured = false;  // relative mode on now
bool g_mouse_refused = false;   // SDL refused relative mode: no capture until the next eligible event (a click, focus, a hunt change)
#ifndef __ANDROID__
bool g_mouse_manual_off = false;  // (hunt) Escape or the Free mouse key: no capture by itself until the hunt changes or a click
bool g_mouse_resume = false;      // (click) it was captured as the window lost focus: captured again as it comes back
bool g_mouse_hunt_was = false;    // (hunt) the camera was the player's at the last turn
bool g_pointer_on_touch = false;  // the free pointer is over the touch screen's picture
bool g_big_touch = false;         // a hunt's big touch panel shown large (controls_mouse_free_for_touch): no capture
#endif
float g_mouse_dx = 0, g_mouse_dy = 0, g_mouse_vx = 0, g_mouse_vy = 0;
Uint64 g_mouse_moved_ms = 0;
void mouse_let_go(const char* why) {
    if (g_mouse_grab) std::fprintf(stderr, "[input] the mouse let go (%s)\n", why);
    g_mouse_grab = false;
}
#ifndef __ANDROID__
// Escape or the Free mouse key: let go, and (the hunt's capture) no capture by itself until the hunt changes or a click
void mouse_free(const char* why) {
    g_mouse_manual_off = true;
    g_mouse_resume = false;
    mouse_let_go(why);
}
#endif
void wheel_turn(int n) {  // (n notches up, > 0)
    const int code = n > 0 ? kKeyWheelUp : kKeyWheelDown;
#ifndef __ANDROID__
    latch_code(code);  // (the table in force as the notch turns)
#endif
    if (bind_has(BIND_ITEM_LEFT, code) || bind_has(BIND_ITEM_RIGHT, code)) {
#ifndef __ANDROID__
        // (2026-12-14, the owner's: "the wheel turns the items and the bow's coating together") A bow or a bowgun: the
        // item bar's open bit is the game's "L held", which brings up the coating / ammo list as well - so the wheel
        // alone turns the bar without it; with L's key held the wheel is X (up) and B (down) instead (ammo_hold)
        const Port::Hooks::GameState gs = Port::Hooks::CurrentGameState();
        const bool ranged = gs.place == Port::Hooks::GameState::PLACE_QUEST && gs.menu == 0 && gs.ranged != 0;
        if (ammo_hold::active()) {
            const int dir = bind_has(BIND_ITEM_LEFT, code) ? 1 : -1;  // (the wheel up: the list's up, X)
            for (int k = 0; k < std::min(std::abs(n), 3); k++) ammo_hold::step(dir);
            std::fprintf(stderr, "[Info] Controls: the wheel with L held: %s x%d\n", dir > 0 ? "X" : "B", std::min(std::abs(n), 3));
            return;
        }
        // (a hunt) the game's expanded item bar, the items on both sides of the chosen one shown, as while L is held and Y
        // or A turns it: the hooks set the bar's own "open" bit (as the touch screen's long press on the bar) a moment
        // past the last notch, without L (L would turn the camera behind the hunter); shown only while the bar is. With a
        // bow or a bowgun the open bit brings their coating / ammo list too: the hooks draw it off the screen meanwhile
        (void)ranged;
        if (!touch_editing()) {
            constexpr int kWheelItemOpenMs = 600;  // (shown open this long after the last notch)
            static bool said = false;
            if (!said) said = true, std::fprintf(stderr, "[Info] Controls: the wheel turns the item bar open (its "
                                                         "neighbours shown, as with L held: the bar's open bit, %d ms)\n",
                                                 kWheelItemOpenMs);
            Port::Hooks::ShowItemBarNeighbours(kWheelItemOpenMs);
        }
#endif
        for (int k = 0; k < std::min(std::abs(n), 4); k++) touch_item_key(bind_has(BIND_ITEM_LEFT, code) ? -1 : 1);
        return;
    }
    if (!code_bits(code)) return;
    g_wheel_until[code - kKeyWheelUp] = SDL_GetTicks() + kWheelPressMs;
    pressed(code_bits(code));
}
bool mouse_event(const SDL_Event& e) {
    const SDL_MouseID which = e.type == SDL_EVENT_MOUSE_MOTION ? e.motion.which
                              : e.type == SDL_EVENT_MOUSE_WHEEL ? e.wheel.which : e.button.which;
    if (which == SDL_TOUCH_MOUSEID) return false;  // (a finger: the touch controls' and the settings')
    switch (e.type) {
    case SDL_EVENT_MOUSE_BUTTON_DOWN: {
        const int b = e.button.button;
        if (b < 1 || b > SDL_BUTTON_X2) return false;
        const bool picture = b == SDL_BUTTON_LEFT && touch_mouse_click_on_picture(e.button.timestamp);
        bool take = g_mouse_captured;
#ifndef __ANDROID__
        if (!take && weapon_tree_is_open()) return false;  // (1.0.2: a click on the Smithy's weapon tree is its finger, no capture)
        // (the mouse context: out of a hunt a click is A (left, on the top screen) or B (right), not a capture, unless
        // [Mouse] hunt only is off; in a menu it never captures)
        const MouseCtx ctx = mouse_ctx();
        auto latch = [&](int btn) {  // (the click's pad button, the Town keybinds': held until this button comes up)
            latch_code(kKeyMouse + btn);
            const u32 bits = code_bits(kKeyMouse + btn);
            g_click_pad[btn == SDL_BUTTON_LEFT ? 0 : 1] = bits;
            pressed(bits);
        };
        if (!take && ctx != MouseCtx::Hunt && (ctx == MouseCtx::Menu || g_set.mouse_hunt)) {
            if (ui_settings_open() || typing()) return false;
            // (the top screen: A, but where touch.cpp took the click: the stylus on a projected touch-screen group, the
            // D-pad to a top-screen menu's entry; it then says no picture)
            if (b == SDL_BUTTON_LEFT && picture && !g_pointer_on_touch) {
                latch(b);
                touch_menu_mouse_forget("A");
                return true;
            }
            if (b != SDL_BUTTON_RIGHT) return false;  // (the touch screen's left click is the stylus's, touch.cpp)
            latch(b);
            touch_menu_mouse_forget("B");
            return true;
        }
        const bool may = !g_set.mouse_hunt || touch_camera_free();
#else
        const bool may = true;
#endif
#ifndef __ANDROID__
        if (g_big_touch) return take;  // (a hunt's big touch panel up: the pointer stays, a click off it captures nothing)
#endif
        if (!take && picture && may && !ui_settings_open() && !typing() && controls_keyboard_mouse()) {
            std::fprintf(stderr, "[input] capturing the mouse (a click on the game's picture; Escape lets it go)\n");
            g_mouse_grab = true;  // (the click that captures it acts as well, as the first of a captured mouse's)
            g_mouse_refused = false;
#ifndef __ANDROID__
            g_mouse_manual_off = false;
#endif
            take = true;
        }
        if (take) {
            g_last_pad = true;
#ifndef __ANDROID__
            mods_spend();  // (Ctrl or Alt held with a click: a shortcut's, no tap)
#endif
            g_mouse_held |= 1u << b;
#ifndef __ANDROID__
            latch_code(kKeyMouse + b);  // (Hunt's keybinds in a hunt, else Town's, until it comes up)
#endif
            code_down(kKeyMouse + b);
            return true;
        }
        return false;
    }
    case SDL_EVENT_MOUSE_BUTTON_UP:
#ifndef __ANDROID__
        if (e.button.button == SDL_BUTTON_LEFT) g_click_pad[0] = 0;
        if (e.button.button == SDL_BUTTON_RIGHT) g_click_pad[1] = 0;
#endif
#ifndef __ANDROID__
        if (e.button.button >= 1 && e.button.button <= SDL_BUTTON_X2) {
            g_mouse_held &= ~(1u << e.button.button);
            unlatch_code(kKeyMouse + e.button.button);
            return g_mouse_captured;
        }
#endif
        if (e.button.button >= 1 && e.button.button <= SDL_BUTTON_X2) g_mouse_held &= ~(1u << e.button.button);
        return g_mouse_captured;
    case SDL_EVENT_MOUSE_MOTION:
        if (!g_mouse_captured) return false;
        g_mouse_dx += e.motion.xrel, g_mouse_dy += e.motion.yrel;
        return true;
    case SDL_EVENT_MOUSE_WHEEL: {
#ifndef __ANDROID__
        if (!g_mouse_captured && controls_menu_mouse_engaged() && !ui_settings_open() && !typing()) {
            // (the menu mouse: a notch is one L (up) or R (down) press, the pages and tabs; the queue is the frames' to let each be seen)
            const int d = static_cast<int>(e.wheel.integer_y) * (e.wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -1 : 1);
            const u32 bit = touch_menu_wheel_bit(d > 0);  // (L/R, or the D-pad: touch.cpp's per-list wheel mode)
            int queued = 0, last_wheel = -1;  // (the wheel's presses waiting, and the last one's place)
            for (int k = 0; k < g_menu_wheel_n; k++)
                if (g_menu_kind[k] == 0) queued++, last_wheel = k;
            if (last_wheel >= 0 && g_menu_wheel[last_wheel] != bit) {  // (the other way: what waits goes)
                int w = 0;
                for (int k = 0; k < g_menu_wheel_n; k++)
                    if (g_menu_kind[k] != 0) g_menu_wheel[w] = g_menu_wheel[k], g_menu_kind[w++] = g_menu_kind[k];
                g_menu_wheel_n = w, queued = 0;
            }
            for (int k = 0; k < std::min(std::abs(d), 8) && queued < 2 && g_menu_wheel_n < kMenuPressMax; k++, queued++)
                g_menu_kind[g_menu_wheel_n] = 0, g_menu_wheel[g_menu_wheel_n++] = bit;  // (two at most: no backlog)
            std::fprintf(stderr, "[Info] Controls: menu wheel %+d (queued %d)\n", d, g_menu_wheel_n);
            return true;
        }
#endif
#ifndef __ANDROID__
        if (!g_mouse_captured && e.wheel.integer_y != 0) {
            static Uint64 last = 0;  // (why a wheel notch did nothing: at most once a second)
            if (SDL_GetTicks() - last > 1000) {
                last = SDL_GetTicks();
                std::fprintf(stderr, "[Info] Controls: wheel ignored (menu mouse %d, menu engaged %d, settings %d)\n",
                             g_set.menu_mouse ? 1 : 0, controls_menu_mouse_engaged() ? 1 : 0, ui_settings_open() ? 1 : 0);
            }
        }
#endif
        if (!g_mouse_captured) return false;
        const int n = static_cast<int>(e.wheel.integer_y) * (e.wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -1 : 1);
#ifndef __ANDROID__
        if (n) mods_spend();
#endif
        if (n) wheel_turn(n);
        return true;
    }
    default:
        return false;
    }
}
// each turn of the loop: relative mode on while the mouse is the game's
void mouse_capture(bool settings_open) {
#ifndef __ANDROID__
    if (g_set.mouse_hunt) {  // (the hunt's capture: by itself while the camera is the player's, let go when it is not)
        const bool cam = touch_camera_free();
        if (cam != g_mouse_hunt_was) {
            g_mouse_hunt_was = cam;
            g_mouse_manual_off = false;  // (a change of the hunt: the capture is by itself again)
            g_mouse_refused = false;
            std::fprintf(stderr, "[input] the camera is %s\n", cam ? "the player's (a hunt)" : "not the player's (a menu, a cutscene, a town)");
        }
        if (!cam) mouse_let_go("not in a hunt");
        else if (!g_mouse_grab && !g_mouse_manual_off && !g_mouse_refused && !g_pointer_on_touch && !g_big_touch && controls_keyboard_mouse() &&
                 SDL_GetKeyboardFocus() != nullptr)
            g_mouse_grab = true, std::fprintf(stderr, "[input] capturing the mouse (a hunt)\n");
    }
#endif
    bool want = g_mouse_grab && !settings_open && !typing() && controls_keyboard_mouse();
#ifndef __ANDROID__
    if (controls_menu_mouse_engaged()) want = false;  // (a menu of the game's: the pointer its, until it closes)
    if (g_big_touch) want = false;  // (a hunt's big touch panel: the pointer the player's, until it closes)
#endif
    if (g_mouse_grab && !controls_keyboard_mouse()) mouse_let_go("no keyboard and mouse connected");
    if (want == g_mouse_captured) return;
    SDL_Window* w = SDL_GetKeyboardFocus();
    if (!w) w = SDL_GetMouseFocus();
#ifndef __ANDROID__
    // (tests, MH4U_TEST_NO_GRAB=1: the mouse is the game's as if captured, but the real pointer is left alone - the
    // test's mouse is its script's events, and the PC's own mouse is not taken from the person at it)
    static const bool no_grab = std::getenv("MH4U_TEST_NO_GRAB") != nullptr && *std::getenv("MH4U_TEST_NO_GRAB") == '1';
    if (no_grab) {
        g_mouse_captured = want;
        std::fprintf(stderr, "[input] mouse %s (a test's: the pointer left alone)\n", want ? "captured: it turns the camera" : "free");
        g_mouse_dx = g_mouse_dy = g_mouse_vx = g_mouse_vy = 0;
        if (!want) g_mouse_held = 0;
        return;
    }
#endif
    if (!w) return;
    if (SDL_SetWindowRelativeMouseMode(w, want) || !want) {
        g_mouse_captured = want;
        std::fprintf(stderr, "[input] mouse %s\n", want ? "captured: it turns the camera" : "free");
    } else {
        std::fprintf(stderr, "[input] mouse capture refused: %s (tried again at the next click or change)\n", SDL_GetError());
        g_mouse_refused = true, g_mouse_grab = false;  // (tried again at the next eligible event: a click, the focus, a change of the hunt)
    }
    g_mouse_dx = g_mouse_dy = g_mouse_vx = g_mouse_vy = 0;
    if (!want) g_mouse_held = 0;
}
// the mouse's movement since the last turn: the camera
void mouse_camera(bool hook, float dt, ControlsInput& out) {
#ifndef __ANDROID__
    const float dx = g_mouse_dx * (g_set.mouse_inv_x ? -1.0f : 1.0f), dy = g_mouse_dy * (g_set.mouse_inv_y ? -1.0f : 1.0f);
#else
    const float dx = g_mouse_dx, dy = g_mouse_dy;
#endif
    g_mouse_dx = g_mouse_dy = 0;
    const Uint64 now = SDL_GetTicks();
    if (dx != 0 || dy != 0) g_mouse_moved_ms = now;
#ifndef __ANDROID__
    if (Port::Hooks::AimActive()) {  // (a bow or bowgun aiming, MH4G: the mouse turns the aim itself, as the camera's turn)
        const float k = kMouseDegPerCount * g_set.mouse_sens;
        if (dx != 0) Port::Hooks::AddAimTurn(dx * k, 0.0f);
        // up and down as the camera keys go (the right stick's way, below): the port's camera turn while the game's
        // camera hook takes it, else the C-stick
        if (hook) {
            out.cam_pitch -= dy * k;
            g_mouse_vy = 0;
            return;
        }
        static bool said = false;
        if (!said) said = true, std::fprintf(stderr, "[input] aiming: the mouse turns the aim itself (up and down: the C-stick)\n");
        // (2026-12-13: written straight in, up and down did nothing on the bow - its pitch is worked out again each frame;
        // the circle pad's up and down, by the mouse's vertical speed, as the game's own aim takes it)
        if (dt > 0) {
            const float a = 1.0f - std::exp(-dt / kMouseSmooth);
            g_mouse_vy += (dy / dt - g_mouse_vy) * a;
        }
        g_mouse_vx = 0;
        if (now - g_mouse_moved_ms > 100) g_mouse_vy = 0;
        const float y = -g_mouse_vy * g_set.mouse_sens / kMouseFullSpeed, m = std::fabs(y);
        // (2026-12-13: "aiming, the mouse's up and down became the circle pad, not the camera keys: I can't raise or lower
        // the aim" - the camera's up and down, the C-stick's, as the D-pad's camera keys turn it)
        if (m < .02f || out.cstick_x != 0 || out.cstick_y != 0) return;
        out.cstick_y = units(y * (.3f + .7f * std::min(1.0f, m)) / m);
        return;
    }
#endif
    if (hook) {  // (the game's camera takes the port's turn: a fixed angle a count, as the MHGU port's hunt camera)
        const float k = kMouseDegPerCount * g_set.mouse_sens;
        out.cam_yaw += dx * k, out.cam_pitch -= dy * k;  // (the mouse up raises the camera, as a drag up does)
        g_mouse_vx = g_mouse_vy = 0;
        return;
    }
    // elsewhere the C-stick, by the mouse's speed (smoothed), unless the stick or the keys push it already; while a bow
    // or bowgun aims (touch_hunt_aiming), the circle pad, which moves the aim
#ifndef __ANDROID__
    const bool aim = touch_hunt_aiming();
#else
    const bool aim = false;
#endif
    if (dt > 0) {
        const float a = 1.0f - std::exp(-dt / kMouseSmooth);
        g_mouse_vx += (dx / dt - g_mouse_vx) * a, g_mouse_vy += (dy / dt - g_mouse_vy) * a;
    }
    if (now - g_mouse_moved_ms > 100) g_mouse_vx = g_mouse_vy = 0;
    const float x = g_mouse_vx * g_set.mouse_sens / kMouseFullSpeed, y = -g_mouse_vy * g_set.mouse_sens / kMouseFullSpeed;
    const float m = std::hypot(x, y);
    if (aim) {
        static bool said = false;
        if (!said) said = true, std::fprintf(stderr, "[input] aiming: the mouse moves the aim (the circle pad)\n");
    }
    if (m < .02f || (aim ? out.circle_x != 0 || out.circle_y != 0 : out.cstick_x != 0 || out.cstick_y != 0)) return;
    const float push = (.3f + .7f * std::min(1.0f, m)) / m;  // (past the game's own dead zone, as a drag's)
    if (aim) out.circle_x = units(x * push), out.circle_y = units(y * push);
    else out.cstick_x = units(x * push), out.cstick_y = units(y * push);
}

// ---- the settings choosing a key (controls_capture): the next key, mouse button or wheel notch
bool g_capture = false, g_capture_mouse = false;
int g_captured = -1;
bool capture_event(const SDL_Event& e) {
    switch (e.type) {
    case SDL_EVENT_KEY_DOWN:
        if (e.key.repeat) return true;
        g_captured = e.key.scancode == SDL_SCANCODE_ESCAPE || e.key.scancode == SDL_SCANCODE_AC_BACK ? 0 : e.key.scancode;
        return true;
    case SDL_EVENT_KEY_UP:
        return false;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
        if (e.button.which == SDL_TOUCH_MOUSEID || !g_capture_mouse || e.button.button < 1 || e.button.button > SDL_BUTTON_X2)
            return false;  // (a finger, or the pointer on one of the view's rows: theirs)
        g_captured = kKeyMouse + e.button.button;
        return true;
    case SDL_EVENT_MOUSE_WHEEL:
        if (e.wheel.which == SDL_TOUCH_MOUSEID || e.wheel.integer_y == 0) return false;
        g_captured = (e.wheel.integer_y > 0) == (e.wheel.direction != SDL_MOUSEWHEEL_FLIPPED) ? kKeyWheelUp : kKeyWheelDown;
        return true;
    default:
        return false;
    }
}

// ---- [Keybinds]' names: SDL's for a key, but its own for the ones whose name has a ',' (the list's separator) or a ';'
// / '#' (a comment in the file), and for the mouse's buttons and wheel (the MHGU port's)
const struct {
    int code;
    const char* name;
} KEY_NAMES[] = {
    {SDL_SCANCODE_COMMA, "Comma"}, {SDL_SCANCODE_KP_COMMA, "Keypad Comma"}, {SDL_SCANCODE_SEMICOLON, "Semicolon"},
    {SDL_SCANCODE_KP_HASH, "Keypad Hash"}, {kKeyMouse + SDL_BUTTON_LEFT, "Mouse Left"},
    {kKeyMouse + SDL_BUTTON_RIGHT, "Mouse Right"}, {kKeyMouse + SDL_BUTTON_MIDDLE, "Mouse Middle"},
    {kKeyMouse + SDL_BUTTON_X1, "Mouse 4"}, {kKeyMouse + SDL_BUTTON_X2, "Mouse 5"}, {kKeyWheelUp, "Wheel Up"},
    {kKeyWheelDown, "Wheel Down"},
};
int key_code(std::string name) {
    while (!name.empty() && name.back() == ' ') name.pop_back();
    while (!name.empty() && name.front() == ' ') name.erase(0, 1);
    if (name.empty()) return 0;
    for (const auto& k : KEY_NAMES)
        if (!SDL_strcasecmp(k.name, name.c_str())) return k.code;
    const SDL_Scancode sc = SDL_GetScancodeFromName(name.c_str());
    return sc != SDL_SCANCODE_UNKNOWN && !controls_key_name(sc).empty() ? static_cast<int>(sc) : 0;
}
void parse_keys(const std::string& text, int out[kBindKeys]) {
    for (int k = 0; k < kBindKeys; k++) out[k] = 0;
    if (!SDL_strcasecmp(text.c_str(), "None")) return;
    std::stringstream in(text);
    std::string one;
    int n = 0;
    while (n < kBindKeys && std::getline(in, one, ','))
        if (const int code = key_code(one)) out[n++] = code;
}

}  // namespace

void controls_init(const std::string& data_dir, std::function<void(bool, int, int)> set_touch) {
    g_set_touch = std::move(set_touch);
    if (const char* v = std::getenv("MH4U_PAD_DEBUG"); v && *v == '1') g_debug = true;
    padmap_init(data_dir);
#ifndef __ANDROID__
    pre::load(data_dir);
#endif
    read_settings();
    imgui_pad();
    if (const char* v = std::getenv("MH4U_TEST_JOYSTICK"); v && !SDL_strcmp(v, "pad")) {
        // (a gamepad's every button and its sticks, no triggers: SDL maps a virtual controller by its own order)
        SDL_VirtualJoystickDesc d;
        SDL_INIT_INTERFACE(&d);
        d.type = SDL_JOYSTICK_TYPE_GAMEPAD, d.naxes = 4, d.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
        d.name = "Test Gamepad";
        d.vendor_id = 0x1234, d.product_id = 0x5679;
        const SDL_JoystickID id = SDL_AttachVirtualJoystick(&d);
        if (id) g_test_pad = SDL_OpenJoystick(id);
        std::fprintf(stderr, "[Info] Controls: test gamepad %s\n", g_test_pad ? "attached" : SDL_GetError());
    }
    if (const char* script = std::getenv("MH4U_TEST_INPUT"); script && *script) {
        const char* until = std::getenv("MH4U_TEST_INPUT_UNTIL");
        script_load(script, until ? static_cast<u32>(std::atol(until)) : 0);
    }
    if (const char* v = std::getenv("MH4U_TEST_JOYSTICK"); v && *v == '1') {
        SDL_VirtualJoystickDesc d;
        SDL_INIT_INTERFACE(&d);
        d.type = SDL_JOYSTICK_TYPE_UNKNOWN, d.naxes = 2, d.nbuttons = 8;
        d.name = "Test Joystick";
        d.vendor_id = 0x1234, d.product_id = 0x5678;
        const SDL_JoystickID id = SDL_AttachVirtualJoystick(&d);
        std::fprintf(stderr, "[Info] Controls: test joystick %s\n", id ? "attached" : SDL_GetError());
    }
}

#ifndef __ANDROID__
int g_last_device = 1;  // (controls_last_device: 0 the mouse or a finger, 1 the keyboard, 2 a controller)
#endif

bool controls_event(const SDL_Event& e) {
#ifndef __ANDROID__
    if (e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN || (e.type == SDL_EVENT_GAMEPAD_AXIS_MOTION && std::abs(e.gaxis.value) > kTakeOver))
        g_last_device = 2;
    else if (e.type == SDL_EVENT_KEY_DOWN)
        g_last_device = 1;
    else if (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN || e.type == SDL_EVENT_MOUSE_WHEEL || e.type == SDL_EVENT_FINGER_DOWN)
        g_last_device = 0;
#endif
    if (g_capture && capture_event(e)) return true;  // (the settings choosing a key: the next one is theirs)
    switch (e.type) {
    case SDL_EVENT_GAMEPAD_ADDED:
        open_pad(e.gdevice.which);
        report_soon();
        return false;
    case SDL_EVENT_GAMEPAD_REMOVED:
        close_pad(e.gdevice.which);
        report_soon();
        return false;
    case SDL_EVENT_GAMEPAD_REMAPPED:  // (the player mapped it, or forgot the map: padmap.cpp)
        if (Pad* p = find_pad(e.gdevice.which)) {
            p->real = name_is_pad(SDL_GetGamepadName(p->pad)) || padmap_custom(p->id);
            log_pad(p->id, "controller's map changed");
            if (any_button(p->pad)) g_remapped = p->id, imgui_pad();
        }
        return false;
    case SDL_EVENT_JOYSTICK_ADDED:  // (also sent for gamepads, before their GAMEPAD_ADDED: joystick_seen skips those)
        joystick_seen(e.jdevice.which);
        report_soon();
        return false;
    case SDL_EVENT_JOYSTICK_BUTTON_DOWN: {  // (a controller's raw button: one its map has no name for, 1.0.2)
        Pad* p = find_pad(e.jbutton.which);
        if (!p || p->id == padmap_joystick() || e.jbutton.button >= kComboPadRaws || raw_bound(p->pad, e.jbutton.button))
            return false;
        static std::vector<std::pair<SDL_JoystickID, int>> told;
        if (std::find(told.begin(), told.end(), std::make_pair(p->id, (int)e.jbutton.button)) == told.end()) {
            told.emplace_back(p->id, (int)e.jbutton.button);
            std::fprintf(stderr, "[Info] Controls: %s button %d pressed: no name in the controller's map (a combined button "
                                 "can take it with Press a controller button)\n",
                         SDL_GetGamepadName(p->pad) ? SDL_GetGamepadName(p->pad) : "?", (int)e.jbutton.button);
        }
        if (p->id == g_active && !ui_settings_open())
            if (const u32 combo = raw_combo_bits(e.jbutton.button)) pressed(combo);
        return false;
    }
    case SDL_EVENT_GAMEPAD_BUTTON_UP:
        if (g_debug) std::fprintf(stderr, "[Info] Controls: %u %s up\n", (unsigned)e.gbutton.which,
                                  SDL_GetGamepadStringForButton(static_cast<SDL_GamepadButton>(e.gbutton.button)));
        return false;
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN: {
        g_last_pad = true;
        if (g_debug) std::fprintf(stderr, "[Info] Controls: %u %s down\n", (unsigned)e.gbutton.which,
                                  SDL_GetGamepadStringForButton(static_cast<SDL_GamepadButton>(e.gbutton.button)));
        Pad* p = find_pad(e.gbutton.which);
        if (!p || p->id == padmap_joystick()) return false;  // (being mapped: its presses are the map's)
        if (p->id != g_active && SDL_GetTicks() - p->opened_ms >= kOpenGraceMs) {
            g_active = p->id;
            log_pad(p->id, "controller in use (a button pressed on it)");
            imgui_pad();
        }
        if (p->id != g_active) return false;
        const auto b = static_cast<SDL_GamepadButton>(e.gbutton.button);
        // (a combined button's: its buttons, and nothing else; in the settings it works them as before)
        if (const u32 combo = ui_settings_open() ? 0 : combo_bits(b)) {
            if (g_debug) std::fprintf(stderr, "[Info] Controls: %s is a combined button's\n", SDL_GetGamepadStringForButton(b));
            pressed(combo);
            return true;
        }
        if (chord(p->pad, b)) return true;
#ifndef __ANDROID__
        if (compass::r3_down(b)) return true;  // (a hunt: R3 the target camera's next, as the keyboard's Y)
        if (reset_order_pad(p->pad, b)) {  // (the combining screen: R its Reset order button)
            std::fprintf(stderr, "[input] controller R: reset order\n");
            pc_bind_pressed(BIND_RESET_ORDER);
            return true;
        }
#endif
        // (1.0.2) in the Smithy, with a weapon shown, the right stick's click opens the weapon tree and closes it (no
        // lock-on in a town; weapon_tree_ui.h)
        if (b == SDL_GAMEPAD_BUTTON_RIGHT_STICK && !ui_settings_open() && (weapon_tree_is_open() || weapon_tree_available())) {
            if (weapon_tree_is_open()) weapon_tree_close();
            else weapon_tree_open(true);
            return true;
        }
        // (a stick's click as the town's list's button: in a town it opens the list, and closes it)
        if ((b == SDL_GAMEPAD_BUTTON_LEFT_STICK && g_set.town == TOWN_L3) ||
            (b == SDL_GAMEPAD_BUTTON_RIGHT_STICK && g_set.town == TOWN_R3)) {
            if (town_list_open()) return town_close(), true;
            if (town_available() && !ui_settings_open()) return town_open(true), true;
        }
        if (b == SDL_GAMEPAD_BUTTON_LEFT_STICK && !ui_settings_open()) ui_toggle_bottom();  // (the touch screen)
        pressed(button_bit(p->pad, b));
        // (the right stick's click is the lock-on's (touch.cpp, through ui_event) unless the player gave it a button)
        return b == SDL_GAMEPAD_BUTTON_RIGHT_STICK && g_set.r3 != R3_LOCKON && !ui_settings_open();
    }
    case SDL_EVENT_GAMEPAD_AXIS_MOTION: {
        Pad* p = find_pad(e.gaxis.which);
        if (g_debug && std::abs(e.gaxis.value) > 4000)
            std::fprintf(stderr, "[Info] Controls: %u %s %d\n", (unsigned)e.gaxis.which,
                         SDL_GetGamepadStringForAxis(static_cast<SDL_GamepadAxis>(e.gaxis.axis)), e.gaxis.value);
        // (a stick pushed well over on another controller makes it the one in use too: one picked up and moved first)
        if (p && p->id != g_active && p->id != padmap_joystick() && e.gaxis.axis <= SDL_GAMEPAD_AXIS_RIGHTY &&
            std::abs(e.gaxis.value) > kTakeOver && SDL_GetTicks() - p->opened_ms >= kOpenGraceMs) {
            g_active = p->id;
            log_pad(p->id, "controller in use (a stick pushed on it)");
            imgui_pad();
        }
        if (!p || p->id != g_active) return false;
        if (e.gaxis.axis == SDL_GAMEPAD_AXIS_LEFT_TRIGGER || e.gaxis.axis == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) {
            const bool left = e.gaxis.axis == SDL_GAMEPAD_AXIS_LEFT_TRIGGER;
            bool& was = left ? p->zl : p->zr;
            const bool taken = !ui_settings_open() && trigger_taken(left);  // (a combined button's: past half, its buttons)
            const bool now = e.gaxis.value > (taken ? kTriggerHalf : kTrigger);
#ifndef __ANDROID__
            if (!taken && now != was && compass::trigger(left, now)) {  // (the compass's, or the hunt's / town's ZR)
                was = now;
                return false;
            }
#endif
            if (now && !was) pressed(taken ? trigger_combo_bits(left) : left ? ZL_BIT : ZR_BIT);
            was = now;
        }
        return false;
    }
    case SDL_EVENT_FINGER_DOWN:
        // (the finger SDL makes of a captured mouse's left click: at the hidden pointer's place, no tap; its lift and
        // moves find no finger down)
        if (e.tfinger.touchID == SDL_MOUSE_TOUCHID && g_mouse_captured) return true;
        g_last_pad = false;
        return false;
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP:
        if (!e.key.repeat)
            std::fprintf(stderr, "[Info] App: key %s %s\n", SDL_GetScancodeName(e.key.scancode), e.key.down ? "down" : "up");
        // (Escape with the mouse captured lets it go, and is no B then)
        if (e.key.down && !e.key.repeat && e.key.scancode == SDL_SCANCODE_ESCAPE && g_mouse_captured) {
#ifndef __ANDROID__
            mouse_free("Escape");
#else
            mouse_let_go("Escape");
#endif
            return true;
        }
        if (e.key.down && code_used(e.key.scancode)) g_last_pad = true;
        if (e.key.scancode < SDL_SCANCODE_COUNT && !(e.key.down && typing())) {
#ifndef __ANDROID__
            // (a modifier's keybinds: pressed as it is let go, if no other key or button went down meanwhile)
            const int sc = e.key.scancode;
            if (e.key.down && !e.key.repeat && !g_keys[sc]) mods_spend(), latch_code(sc);  // (the table in force as it goes down)
            if (is_tap_mod(sc)) {
                const int m = sc - SDL_SCANCODE_LCTRL;
                if (e.key.down && !g_keys[sc]) g_mod_held[m] = true, g_mod_spent[m] = false;
                if (!e.key.down && g_mod_held[m]) {
                    g_mod_held[m] = false;
                    if (!g_mod_spent[m] && !typing()) {
                        g_mod_until[m] = SDL_GetTicks() + kWheelPressMs;
                        code_down(sc);
                    }
                }
                g_keys[sc] = e.key.down;
                return false;
            }
#endif
            if (e.key.down && !e.key.repeat && !g_keys[e.key.scancode]) code_down(e.key.scancode);
            g_keys[e.key.scancode] = e.key.down;
#ifndef __ANDROID__
            if (!e.key.down) unlatch_code(sc);
#endif
        }
        return false;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP:
    case SDL_EVENT_MOUSE_MOTION:
    case SDL_EVENT_MOUSE_WHEEL:
        return mouse_event(e);
    case SDL_EVENT_KEYBOARD_ADDED:
    case SDL_EVENT_KEYBOARD_REMOVED:
    case SDL_EVENT_MOUSE_ADDED:
    case SDL_EVENT_MOUSE_REMOVED:
        kbm_soon();
        return false;
    case SDL_EVENT_WINDOW_FOCUS_LOST:
    case SDL_EVENT_DID_ENTER_BACKGROUND:
        std::fill(std::begin(g_keys), std::end(g_keys), false);  // (their ups will not come)
#ifndef __ANDROID__
        std::fill(std::begin(g_mod_held), std::end(g_mod_held), false);  // (Alt+Tab: no tap of Alt)
#endif
        g_mouse_held = 0;
#ifndef __ANDROID__
        if (e.type == SDL_EVENT_WINDOW_FOCUS_LOST && g_mouse_grab && !g_set.mouse_hunt) g_mouse_resume = true;  // (back with the focus)
#endif
        if (g_mouse_grab) mouse_let_go("the app in the background");
        return false;
#ifndef __ANDROID__
    case SDL_EVENT_WINDOW_FOCUS_GAINED:
        g_mouse_refused = false;  // (an eligible event: a refusal is tried again)
        if (g_mouse_resume) {  // (it was captured as the focus went: captured again, if a hunt does not say otherwise)
            g_mouse_resume = false;
            if (controls_keyboard_mouse()) {
                g_mouse_grab = true;
                std::fprintf(stderr, "[input] capturing the mouse again (the window has the focus back)\n");
                if (g_mouse_captured)  // (SDL's relative mode went with the focus)
                    if (SDL_Window* w = SDL_GetWindowFromID(e.window.windowID); w && !SDL_SetWindowRelativeMouseMode(w, true))
                        g_mouse_captured = false;
            }
        }
        return false;
#endif
    default:
        return false;
    }
}

// ---- the settings' Press a controller button (controls_pad_capture): what each open controller held as it began (or
// since let go of: a press again counts), and the first new press, as its Combo<n>Pad value
namespace {
struct PadSnap {
    SDL_JoystickID id;
    std::uint64_t buttons, raw;
    bool zl, zr;
};
std::vector<PadSnap> g_snap;
int g_pad_captured = -1;
PadSnap snap_of(const Pad& p) {
    PadSnap s{p.id, 0, 0, false, false};
    for (int b = 0; b < SDL_GAMEPAD_BUTTON_COUNT && b < 64; b++)
        if (SDL_GetGamepadButton(p.pad, static_cast<SDL_GamepadButton>(b))) s.buttons |= 1ull << b;
    if (SDL_Joystick* j = SDL_GetGamepadJoystick(p.pad))
        for (int i = 0; i < kComboPadRaws && i < SDL_GetNumJoystickButtons(j); i++)
            if (SDL_GetJoystickButton(j, i)) s.raw |= 1ull << i;
    s.zl = SDL_GetGamepadAxis(p.pad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER) > kTriggerHalf;
    s.zr = SDL_GetGamepadAxis(p.pad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) > kTriggerHalf;
    return s;
}
void pad_capture_poll() {
    if (!g_pad_capture || g_pad_captured >= 0) return;
    for (const Pad& p : g_pads) {
        if (p.id == padmap_joystick()) continue;
        const PadSnap now = snap_of(p);
        auto was = std::find_if(g_snap.begin(), g_snap.end(), [&](const PadSnap& s) { return s.id == p.id; });
        if (was == g_snap.end()) {  // (one connected meanwhile: what it holds now is no press)
            g_snap.push_back(now);
            continue;
        }
        const std::uint64_t fresh = now.buttons & ~was->buttons, fresh_raw = now.raw & ~was->raw;
        int v = -1;
        for (int i = 1; i < (int)std::size(COMBO_PAD) && v < 0; i++)
            if (COMBO_PAD[i] != SDL_GAMEPAD_BUTTON_INVALID && (fresh >> COMBO_PAD[i] & 1)) v = i;
        if (v < 0 && now.zl && !was->zl) v = COMBO_ZL;
        if (v < 0 && now.zr && !was->zr) v = COMBO_ZR;
        for (int i = 0; i < kComboPadRaws && v < 0; i++)
            if ((fresh_raw >> i & 1) && !raw_bound(p.pad, i)) v = kComboPadRaw + i;
        // (what was let go of is no longer held: pressed again, it counts)
        was->buttons &= now.buttons, was->raw &= now.raw, was->zl = was->zl && now.zl, was->zr = was->zr && now.zr;
        if (v >= 0) {
            g_pad_captured = v;
            std::fprintf(stderr, "[Info] Controls: %s: %s pressed for a combined button\n",
                         SDL_GetGamepadName(p.pad) ? SDL_GetGamepadName(p.pad) : "?", controls_combo_pad_key(v).c_str());
            return;
        }
    }
}
}  // namespace

ControlsInput controls_input(std::uint32_t game_frame) {
#ifndef __ANDROID__
    padtest::poll();  // (MH4G_PAD_TEST: a virtual controller played from a file)
#endif
    pad_capture_poll();
    input_report();
    kbm_poll();
    read_settings();
    padmap_poll();
    if (!g_scanned) scan();  // (controllers there at the start send no ADDED event to a loop that began after them)
    imgui_pad();
    static bool was_typing = false;
    if (typing() && !was_typing) std::fill(std::begin(g_keys), std::end(g_keys), false);  // (keys held go to the text)
    was_typing = typing();
    ControlsInput out;
    const Uint64 now = SDL_GetTicks();
    const float dt = g_last_ms ? std::min(now - g_last_ms, Uint64{50}) / 1000.0f : 0.0f;
    g_last_ms = now;
    Pad* p = find_pad(g_active);
    SDL_Gamepad* pad = p && p->id != padmap_joystick() ? p->pad : nullptr;
#ifndef __ANDROID__
    {  // (a menu, a window or a talk of the game's: the movement keys are the D-pad)
        const Port::Hooks::GameState g = Port::Hooks::CurrentGameState();
        const bool menu = g.menu == 1 && g.front_end != 1;
        if (menu != g_keys_menu) std::fprintf(stderr, "[input] W A S D: %s\n", menu ? "the D-pad (a menu of the game's)" : "moving");
        g_keys_menu = menu;
    }
    {  // (a mouse button on A: allowed now or not; held as it became allowed, a press from now - the weapon out)
        const bool was = g_mouse_a;
        g_mouse_a = mouse_a_ok();
        if (g_mouse_a && !was)
            for (int t = 0; t < 2; t++)
                for (int k = 0; k < kBindKeys; k++) {
                    const int c = tab_keys(BIND_A, t)[k];
                    if (is_mouse_code(c) && !is_click(c) && code_held(c) && tab_of(c) == t) pressed(mh4n::kPadA);
                }
    }
    {  // (Run: R or Y by the weapon, which may be drawn or sheathed while the key is held - a press from now when the
       // button changes; the held bit simply drops from the old one)
        static u32 was_run = 0;
        const u32 run = bind_held(BIND_RUN) ? run_bits() : 0;
        if (run && run != was_run) pressed(run);
        was_run = run;
    }
#endif
#ifndef __ANDROID__
    {  // (the menu mouse: one wheel notch a press, let go on the next frame; nothing once the menu is not engaged)
        // (timed in the game's frames, not the app loop's: on a fast PC a press held for one loop turn is gone before
        // the game reads the pad. Held for 2 game frames, then let go for 2, so each notch is one step.)
        static u32 since = 0;
        const bool engaged = controls_menu_mouse_engaged();
        Port::Hooks::Mh4gFastMenuCursor(engaged && g_set.fast_menu_cursor);  // (the hooks learn and jump only then)
        static int was_engaged = -1;
        if (engaged != (was_engaged == 1)) {
            std::fprintf(stderr, "[Info] Controls: menu mouse %s\n", engaged ? "engaged (game menu open)" : "off (no menu)");
            was_engaged = engaged ? 1 : 0;
        }
        // (the cadence: held at least 2 game frames and 30 ms, let go at least 2 frames, so each step is both pressed and
        // released across a 30 Hz logic tick: about 4 frames a step, no slack beyond that)
        static Uint64 since_ms = 0;
        const u32 now = Port::Hooks::CurrentGameState().frame;
        const Uint64 ms = SDL_GetTicks();
        if (!engaged) g_menu_wheel_n = 0, g_menu_wheel_hold = 0;
        else if (g_menu_wheel_hold) {
            if (now - since >= 2 && ms - since_ms >= 30) {
                std::fprintf(stderr, "[Info] Controls: menu wheel let go (frames %u, %llu ms)\n", now - since,
                             static_cast<unsigned long long>(ms - since_ms));
                g_menu_wheel_hold = 0, since = now, since_ms = ms, g_menu_release_frame = now;
            }
        } else if (g_menu_wheel_n > 0 && now - since >= 2) {
            g_menu_wheel_hold = g_menu_wheel[0];
            g_menu_hold_kind = g_menu_kind[0];
            for (int k = 1; k < g_menu_wheel_n; k++) g_menu_wheel[k - 1] = g_menu_wheel[k], g_menu_kind[k - 1] = g_menu_kind[k];
            g_menu_wheel_n--;
            since = now, since_ms = ms;
            const u32 h = g_menu_wheel_hold;
            std::fprintf(stderr, "[Info] Controls: menu wheel press %s (game frame %u)\n",
                         h == mh4n::kPadUp ? "Up" : h == mh4n::kPadDown ? "Down" : h == mh4n::kPadLeft ? "Left"
                         : h == mh4n::kPadRight ? "Right" : h == mh4n::kPadA ? "A" : "?", now);
            pressed(g_menu_wheel_hold);
            // (the 80 ms of a key's press does not stretch these: the hold above is their time. Not its start's
            // stamp: the output keeps a bit shown only while held, a fresh edge each press as it is let go between)
            for (u32 b = g_menu_wheel_hold; b; b &= b - 1) {
                Uint64 &d = g_down_at[__builtin_ctz(b)];
                if (d >= ms) d = SDL_GetTicks() > kMinPressMs ? SDL_GetTicks() - kMinPressMs : 1;
            }
        }
    }
#endif
    u32 held = (pad ? pad_held(pad) : 0) | keys_held();
    const u32 chord_bits = mh4n::kPadStart | mh4n::kPadSelect;
    if (g_chord && !(held & chord_bits)) g_chord = false;
    // the settings: nothing while they are open, and what is held as they close waits to be let go
#ifndef __ANDROID__
    // (and the HUD editor, the list of the controls: the mouse free, the game nothing)
    const bool open = ui_menu_up() || padmap_active() || settings_panel_thanks_open() || touch_editing() || pc_help_open();
    // (1.0.2: the Smithy's weapon tree too frees the mouse, its clicks the panel's fingers; the keys and the controller
    // go on to it below. The chat window afloat: the game's input goes on, the mouse free for the window)
    mouse_capture(open || ui_settings_open() || weapon_tree_is_open());
#else
    const bool open = ui_menu_up() || padmap_active() || settings_panel_thanks_open();  // (1.0.2: as on the PC)
    mouse_capture(open || ui_settings_open());
#endif
    if (g_was_open && !open) g_suppress = held;
    g_was_open = open;
    g_suppress &= held;
    if (open) {
        script_input(game_frame, out);
        return out;
    }
    // SELECT in a town, while the hunter is walked: the town's list (town.h), once it is clear START is not coming with it
    {
        const int sel = __builtin_ctz(mh4n::kPadSelect);
        if (g_set.town == TOWN_SELECT && g_down_at[sel] && now >= g_down_at[sel] + kChordWaitMs && !g_chord &&
            town_available()) {
            g_down_at[sel] = 0;
            g_suppress |= held & mh4n::kPadSelect;
            town_open(true);
        }
    }
    // the town's list and its panel's cursor have the controller: the game gets nothing, and what is held as they let it
    // go waits to be let go
    static bool town_had = false;
    if (town_takes_pad() || weapon_tree_takes_pad()) {  // (1.0.2: the Smithy's weapon tree has it the same way)
        g_mouse_dx = g_mouse_dy = 0;  // (the mouse's movement meanwhile is no turn of the camera later)
        Vec st = keys_stick(BIND_MOVE_UP, BIND_MOVE_DOWN, BIND_MOVE_LEFT, BIND_MOVE_RIGHT, false);
        if (pad) st = add(st, stick(pad, SDL_GAMEPAD_AXIS_LEFTX, SDL_GAMEPAD_AXIS_LEFTY));
        if (weapon_tree_takes_pad()) weapon_tree_pad(held, g_town_presses, st.x, st.y);
        else town_pad(held, g_town_presses, st.x, st.y);
        g_town_presses = 0;
        town_had = true;
        script_input(game_frame, out);
        return out;
    }
    if (town_had) g_suppress = held, town_had = false;
    u32 bits = 0;
    for (int i = 0; i < 16; i++) {
        const u32 bit = 1u << i;
        const Uint64 wait = bit & chord_bits ? kChordWaitMs : 0;  // (START and SELECT: the other may come)
        const Uint64 down = g_down_at[i];
        const bool shown = down && now >= down + wait;
        if (((held & bit) && shown) || (shown && now < down + wait + kMinPressMs)) bits |= bit;
    }
    bits &= ~g_suppress;
    if (g_chord) bits &= ~chord_bits;
#ifndef __ANDROID__
    bits = pre::apply(bits, g_out_buttons, now);  // (the pre-input: a press kept through a move, made again as it ends)
#endif
    if (g_debug) {
        static u32 said = 0;
        if (bits != said) std::fprintf(stderr, "[Info] Controls: the game's buttons %s\n", script_names(bits).c_str());
        said = bits;
    }
    out.buttons = bits & 0xfff;
#ifndef __ANDROID__
    {  // (the wheel's item bar held open: another button pressed closes it at once, so that Y, A, X, B are the game's own)
        static u32 was = 0;
        const u32 face = mh4n::kPadA | mh4n::kPadB | mh4n::kPadX | mh4n::kPadY | mh4n::kPadL | mh4n::kPadR;
        if (bits & ~was & face) Port::Hooks::ShowItemBarNeighbours(0);
        was = bits;
    }
    {  // (the menu mouse: the cursor moved by the keys or a controller - the entry it is on is not the pointer's any more)
        static u32 was = 0;
        const u32 moves = mh4n::kPadUp | mh4n::kPadDown | mh4n::kPadLeft | mh4n::kPadRight | mh4n::kPadA | mh4n::kPadB |
                          mh4n::kPadL | mh4n::kPadR;
        if (bits & ~was & moves) touch_menu_mouse_forget("a key or a controller's button");
        was = bits;
        static bool was_menu = false;
        if (const bool menu = controls_menu_mouse_engaged(); menu != was_menu) {
            was_menu = menu;
            touch_menu_mouse_forget(menu ? "a menu opened" : "the menu closed");
        }
    }
#endif
    out.zl = (bits & ZL_BIT) != 0;
    out.zr = (bits & ZR_BIT) != 0;
    // the sticks: the controller's and the keys', added
    const bool walk = bind_held(BIND_WALK);
    Vec left = keys_stick(BIND_MOVE_UP, BIND_MOVE_DOWN, BIND_MOVE_LEFT, BIND_MOVE_RIGHT, walk);
#ifndef __ANDROID__
    if (g_keys_menu) left = Vec{};  // (a menu's: the movement keys pressed the D-pad instead)
#endif
    Vec right = keys_stick(BIND_CAM_UP, BIND_CAM_DOWN, BIND_CAM_LEFT, BIND_CAM_RIGHT, false);
    if (pad) {
        left = add(left, stick(pad, SDL_GAMEPAD_AXIS_LEFTX, SDL_GAMEPAD_AXIS_LEFTY));
        right = add(right, stick(pad, SDL_GAMEPAD_AXIS_RIGHTX, SDL_GAMEPAD_AXIS_RIGHTY));
    }
#ifndef __ANDROID__
    left = uturn::apply(left, now, dt);  // (the run's U-turn: round through a side, not a stop)
    if (compass::update(pad ? stick(pad, SDL_GAMEPAD_AXIS_RIGHTX, SDL_GAMEPAD_AXIS_RIGHTY) : Vec{})) right = Vec{};  // (open: the right stick picks)
#endif
    out.circle_x = units(left.x), out.circle_y = units(left.y);
#ifndef __ANDROID__
    pre::g_moving = std::hypot(left.x, left.y) > 0.2f;
#endif
    // the right stick: the port's camera turn while the game's camera takes it (a smooth turn by the tilt, with or
    // without the Circle Pad Pro), else the C-stick
    const float m = std::hypot(right.x, right.y);
    const bool hook = Port::Hooks::CameraTurnActive();
    if (g_debug && m > 0) {
        static int said = -1;
        if (said != (int)hook) std::fprintf(stderr, "[Info] Controls: the right stick %s\n", hook ? "turns the camera (the port's hook)" : "is the C-stick (no camera takes the hook's turn here)");
        said = hook;
    }
    if (!g_set.cstick && hook) {
        if (m > 0 && dt > 0) {
            const float k = std::pow(m, kCurve) / m * g_set.speed * dt;
            out.cam_yaw = right.x * k * kYawSpeed * (g_set.invert_x ? -1.0f : 1.0f);
            out.cam_pitch = right.y * k * kPitchSpeed * (g_set.invert_y ? -1.0f : 1.0f);
        }
    } else {
        out.cstick_x = units(right.x), out.cstick_y = units(right.y);
    }
    mouse_camera(hook, dt, out);
    script_input(game_frame, out);
    g_out_buttons = out.buttons;
    return out;
}

std::uint32_t controls_buttons() { return g_out_buttons; }

bool controls_last_input_pad() {
    return g_last_pad;
}

bool controls_real_pad() {
    for (const Pad& p : g_pads)
        if (p.real) return true;
    return false;
}

std::string controls_real_pad_name() {
    for (const Pad& p : g_pads)
        if (p.real) {
            const char* n = SDL_GetGamepadName(p.pad);
            return n ? n : "?";
        }
    return "";
}

bool controls_gyro(bool aiming, float* right_deg, float* up_deg) {
    *right_deg = *up_deg = 0;
    read_settings();
    if (!aiming || !g_set.gyro_aim) {
        if (g_gyro_on) gyro_off();
        return false;
    }
    if (!g_gyro_on) {  // (the aim begins: where it is now is the middle, the phone's pose with it)
        g_gyro_on = true, g_gyro_ns = 0;
        Pad* p = find_pad(g_active);
        SDL_Gamepad* pad = p && SDL_GamepadHasSensor(p->pad, SDL_SENSOR_GYRO) ? p->pad : nullptr;
        if (pad && SDL_SetGamepadSensorEnabled(pad, SDL_SENSOR_GYRO, true)) g_gyro_pad = pad;
        int n = 0;
        SDL_SensorID* ids = g_gyro_pad ? nullptr : SDL_GetSensors(&n);
        for (int i = 0; ids && i < n && !g_gyro_dev; i++)
            if (SDL_GetSensorTypeForID(ids[i]) == SDL_SENSOR_GYRO) g_gyro_dev = SDL_OpenSensor(ids[i]);
        SDL_free(ids);
        const SDL_DisplayID d = SDL_GetPrimaryDisplay();
        g_gyro_turns = (display_quarter(SDL_GetCurrentDisplayOrientation(d)) - display_quarter(SDL_GetNaturalDisplayOrientation(d)) + 4) % 4;
        std::fprintf(stderr, "[Info] Controls: the gyro on: %s (the display %d quarter turns from the device's own orientation)\n",
                     g_gyro_pad ? SDL_GetGamepadName(g_gyro_pad) : g_gyro_dev ? SDL_GetSensorName(g_gyro_dev) : "no gyroscope",
                     g_gyro_turns);
    }
    float g[3] = {0, 0, 0}, right = 0, up = 0;  // (radians a second: the aim's turn right, up)
    if (g_gyro_pad && SDL_GetGamepadSensorData(g_gyro_pad, SDL_SENSOR_GYRO, g, 3)) {
        right = -g[1], up = g[0];  // (SDL's: a controller held before you, x right, y up, z toward you)
    } else if (g_gyro_dev && SDL_GetSensorData(g_gyro_dev, g, 3)) {
        // (the device's natural axes: x right, y up, z out of the screen; the screen's up and right in them, by quarter turn)
        static const float ux[4] = {0, 1, 0, -1}, uy[4] = {1, 0, -1, 0}, rx[4] = {1, 0, -1, 0}, ry[4] = {0, -1, 0, 1};
        const int k = g_gyro_turns;
        right = -(g[0] * ux[k] + g[1] * uy[k]), up = g[0] * rx[k] + g[1] * ry[k];
    }
    if (std::fabs(right) < kGyroDeadband) right = 0;
    if (std::fabs(up) < kGyroDeadband) up = 0;
    if (const char* t = std::getenv("MH4U_GYRO_TEST"); t && *t) {  // (tests: "<right>_<up>", degrees a second)
        float tr = 0, tu = 0;
        if (std::sscanf(t, "%f%*[ _,]%f", &tr, &tu) == 2) right = tr * 0.0174533f, up = tu * 0.0174533f;
    }
    const Uint64 now = SDL_GetTicksNS();
    const float dt = g_gyro_ns ? std::min((now - g_gyro_ns) * 1e-9f, 0.1f) : 0.0f;
    g_gyro_ns = now;
    *right_deg = right * dt * 57.29578f * g_set.gyro_sens, *up_deg = up * dt * 57.29578f * g_set.gyro_sens;
    return *right_deg != 0 || *up_deg != 0;
}

SDL_JoystickID controls_active_pad() {
    return g_active;
}

bool controls_a_is_south() {
    Pad* p = find_pad(g_active);
    return p && face_bit(p->pad, SDL_GAMEPAD_BUTTON_SOUTH) == mh4n::kPadA;
}

// ---- the keyboard's and the mouse's keybinds (controls.h)
std::string controls_key_name(int code) {
    for (const auto& k : KEY_NAMES)
        if (k.code == code) return k.name;
    const char* n = code > 0 && code < SDL_SCANCODE_COUNT ? SDL_GetScancodeName(static_cast<SDL_Scancode>(code)) : "";
    return n && *n && !std::strpbrk(n, ",;#") ? n : "";
}

Keybinds controls_default_binds() {
    Keybinds b;
    auto set = [&b](int i, std::initializer_list<int> keys) {
        int k = 0;
        for (int c : keys) b.keys[i][k++] = c;
    };
    set(BIND_MOVE_UP, {SDL_SCANCODE_W}), set(BIND_MOVE_DOWN, {SDL_SCANCODE_S});
    set(BIND_MOVE_LEFT, {SDL_SCANCODE_A}), set(BIND_MOVE_RIGHT, {SDL_SCANCODE_D});
    set(BIND_WALK, {SDL_SCANCODE_RSHIFT});  // (Left Shift is Run's)
    set(BIND_CAM_UP, {SDL_SCANCODE_I}), set(BIND_CAM_DOWN, {SDL_SCANCODE_K});
    set(BIND_CAM_LEFT, {SDL_SCANCODE_J}), set(BIND_CAM_RIGHT, {SDL_SCANCODE_L});
    set(BIND_A, {SDL_SCANCODE_O, SDL_SCANCODE_F, kKeyMouse + SDL_BUTTON_RIGHT});
    set(BIND_B, {SDL_SCANCODE_SPACE, SDL_SCANCODE_ESCAPE});
    set(BIND_X, {SDL_SCANCODE_U, SDL_SCANCODE_X, kKeyMouse + SDL_BUTTON_LEFT});
    set(BIND_Y, {SDL_SCANCODE_R, SDL_SCANCODE_Y, kKeyMouse + SDL_BUTTON_MIDDLE});
    set(BIND_L, {SDL_SCANCODE_Q}), set(BIND_R, {SDL_SCANCODE_LSHIFT, kKeyMouse + SDL_BUTTON_X1, kKeyMouse + SDL_BUTTON_X2});
    set(BIND_ZL, {SDL_SCANCODE_TAB}), set(BIND_ZR, {SDL_SCANCODE_T});
    set(BIND_START, {SDL_SCANCODE_RETURN, SDL_SCANCODE_KP_ENTER}), set(BIND_SELECT, {SDL_SCANCODE_BACKSPACE});
    set(BIND_DPAD_UP, {SDL_SCANCODE_UP}), set(BIND_DPAD_DOWN, {SDL_SCANCODE_DOWN});
    set(BIND_DPAD_LEFT, {SDL_SCANCODE_LEFT}), set(BIND_DPAD_RIGHT, {SDL_SCANCODE_RIGHT});
    set(BIND_LSTICK, {SDL_SCANCODE_LCTRL, SDL_SCANCODE_RCTRL}), set(BIND_RSTICK, {SDL_SCANCODE_LALT, SDL_SCANCODE_RALT});
    set(BIND_ITEM_LEFT, {kKeyWheelUp}), set(BIND_ITEM_RIGHT, {kKeyWheelDown});
#ifndef __ANDROID__
    // (the PC's: F2 the controls' list, 1 to 4 the touch screen's item shortcuts, G the town's Gestures; the town's other
    // actions on no key: SELECT's list has them)
    set(BIND_RUN, {SDL_SCANCODE_LSHIFT});
    set(BIND_HELP, {SDL_SCANCODE_F2});
    for (int i = 0; i < 4; i++) set(BIND_SCREEN_ITEM1 + i, {SDL_SCANCODE_1 + i});
    set(BIND_TOWN_GESTURES, {SDL_SCANCODE_G});
    set(BIND_FREE_MOUSE, {SDL_SCANCODE_F3}), set(BIND_SWAP_SCREENS, {SDL_SCANCODE_F4});
    set(BIND_WHEEL_MODE, {SDL_SCANCODE_F6}), set(BIND_DUMP_MENU, {SDL_SCANCODE_F8}), set(BIND_WATCH, {SDL_SCANCODE_F9}), set(BIND_WORLD_MAP, {SDL_SCANCODE_M});  // (a diagnostic: the open game menu's layouts to menu_dump_<n>.txt)
    set(BIND_RESET_ORDER, {SDL_SCANCODE_Y});  // (the combining screen's Reset order, in both sets)
    // (two sets, Town's in keys and Hunt's in hunt: Town has the left click A, the right click B, Space and F A; Hunt the
    // left click X, the right click A, Space B (the roll), the side buttons R)
    std::memcpy(b.hunt, b.keys, sizeof b.hunt);
    auto town = [&b](int i, std::initializer_list<int> keys) {
        int k = 0;
        for (int& c : b.keys[i]) c = 0;
        for (int c : keys) b.keys[i][k++] = c;
    };
    town(BIND_A, {SDL_SCANCODE_F, SDL_SCANCODE_SPACE, kKeyMouse + SDL_BUTTON_LEFT});
    town(BIND_B, {SDL_SCANCODE_ESCAPE, kKeyMouse + SDL_BUTTON_RIGHT});
    town(BIND_X, {SDL_SCANCODE_U, SDL_SCANCODE_X});
    town(BIND_R, {});
    // (the hunt's own: Y the target camera's cycle - no longer the game's Y, which keeps R and the middle click -, C the
    // combine panel, V the weapon panel; out of a hunt they are none, and Y is the game's Y there)
    {
        int n = 0;
        for (int k = 0; k < kBindKeys; k++)
            if (b.hunt[BIND_Y][k] != SDL_SCANCODE_Y) b.hunt[BIND_Y][n++] = b.hunt[BIND_Y][k];
        for (; n < kBindKeys; n++) b.hunt[BIND_Y][n] = 0;
    }
    b.hunt[BIND_TARGET_CYCLE][0] = SDL_SCANCODE_Y;
    b.hunt[BIND_COMBINE][0] = SDL_SCANCODE_C;
    b.hunt[BIND_WEAPON_PANEL][0] = SDL_SCANCODE_V;
    b.hunt[BIND_SPECIAL_ATTACK][0] = SDL_SCANCODE_E;
    b.hunt[BIND_MARK][0] = SDL_SCANCODE_Z;
    b.hunt[BIND_GESTURE][0] = SDL_SCANCODE_G;
    for (int k = 0; k < kBindKeys; k++)  // (G: the hunt's gestures panel; the town's Gestures keep it in the town)
        if (b.hunt[BIND_TOWN_GESTURES][k] == SDL_SCANCODE_G) b.hunt[BIND_TOWN_GESTURES][k] = 0;
    for (int i : {int(BIND_TARGET_CYCLE), int(BIND_COMBINE), int(BIND_WEAPON_PANEL), int(BIND_SPECIAL_ATTACK), int(BIND_MARK),
                  int(BIND_GESTURE)})
        for (int& c : b.keys[i]) c = 0;
#endif
    return b;
}

std::string controls_keys_text(const int keys[kBindKeys]) {
    std::string t;
    for (int k = 0; k < kBindKeys; k++) {
        const std::string n = keys[k] ? controls_key_name(keys[k]) : "";
        if (!n.empty()) t += (t.empty() ? "" : ", ") + n;
    }
    return t.empty() ? "None" : t;
}

#ifndef __ANDROID__
namespace {
void bind_remove(int (&keys)[kBindKeys], int code) {
    int n = 0;
    for (int k = 0; k < kBindKeys; k++)
        if (keys[k] != code) keys[n++] = keys[k];
    for (; n < kBindKeys; n++) keys[n] = 0;
}
bool bind_contains(const int (&keys)[kBindKeys], int code) {
    for (int c : keys)
        if (c == code) return true;
    return false;
}
void bind_add(int (&keys)[kBindKeys], int code) {  // (the first free place, else the last one's)
    if (bind_contains(keys, code)) return;
    for (int& c : keys)
        if (!c) return void(c = code);
    keys[kBindKeys - 1] = code;
}
}  // namespace
#endif

// [Keybinds] (the Town's on the PC) and [KeybindsHunt]. An ini of before the two sets (no KeybindsHunt, some Keybinds)
// is carried over as it played: its keys were the hunt's, with the mouse's clicks, Space and Shift by the context
Keybinds controls_read_binds() {
    const Keybinds d = controls_default_binds();
    Keybinds b = d;
    for (int i = 0; i < BINDS; i++) {
        const std::string v = app_setting("Keybinds", kBindNames[i], "");
        if (!v.empty()) parse_keys(v, b.keys[i]);
    }
#ifndef __ANDROID__
    bool hunt_set = false, town_set = false;
    for (int i = 0; i < BINDS; i++) {
        const std::string v = app_setting("KeybindsHunt", kBindNames[i], "");
        if (!v.empty()) parse_keys(v, b.hunt[i]), hunt_set = true;
        if (!app_setting("Keybinds", kBindNames[i], "").empty()) town_set = true;
    }
    if (!hunt_set && town_set) {
        const bool has_run = !app_setting("Keybinds", kBindNames[BIND_RUN], "").empty();
        const int click_l = kKeyMouse + SDL_BUTTON_LEFT, click_r = kKeyMouse + SDL_BUTTON_RIGHT;
        std::memcpy(b.hunt, b.keys, sizeof b.hunt);
        for (int t = 0; t < 2; t++) {
            int(*keys)[kBindKeys] = t ? b.hunt : b.keys;
            for (int i : {int(BIND_A), int(BIND_B), int(BIND_X)}) bind_remove(keys[i], click_l), bind_remove(keys[i], click_r);
            if (t) bind_add(keys[BIND_X], click_l), bind_add(keys[BIND_A], click_r);
            else {
                bind_add(keys[BIND_A], click_l), bind_add(keys[BIND_B], click_r);
                if (bind_contains(keys[BIND_B], SDL_SCANCODE_SPACE)) bind_remove(keys[BIND_B], SDL_SCANCODE_SPACE), bind_add(keys[BIND_A], SDL_SCANCODE_SPACE);
            }
            if (!has_run) {  // (Shift on R was running)
                for (int& c : keys[BIND_RUN]) c = 0;
                for (int sh : {int(SDL_SCANCODE_LSHIFT), int(SDL_SCANCODE_RSHIFT)})
                    if (bind_contains(keys[BIND_R], sh)) bind_add(keys[BIND_RUN], sh);
            }
            bind_remove(keys[BIND_R], SDL_SCANCODE_LSHIFT), bind_remove(keys[BIND_R], SDL_SCANCODE_RSHIFT);
            if (!t)  // (the side buttons did nothing out of a hunt)
                bind_remove(keys[BIND_R], kKeyMouse + SDL_BUTTON_X1), bind_remove(keys[BIND_R], kKeyMouse + SDL_BUTTON_X2);
        }
    }
    // (an ini of before the hunt HUD's keys: theirs as the defaults, and Y the target camera's in a hunt, not the game's Y
    // there - unless a key of the ini's already has Y)
    if (app_setting("KeybindsHunt", kBindNames[BIND_TARGET_CYCLE], "").empty()) {
        for (int i : {int(BIND_TARGET_CYCLE), int(BIND_COMBINE), int(BIND_WEAPON_PANEL)}) {
            if (!app_setting("KeybindsHunt", kBindNames[i], "").empty()) continue;
            bool taken = false;
            for (int j = 0; j < BINDS; j++)
                if (j != i && j != BIND_Y && bind_contains(b.hunt[j], d.hunt[i][0])) taken = true;
            for (int k = 0; k < kBindKeys; k++) b.hunt[i][k] = taken ? 0 : d.hunt[i][k];
        }
        if (bind_contains(b.hunt[BIND_TARGET_CYCLE], SDL_SCANCODE_Y)) bind_remove(b.hunt[BIND_Y], SDL_SCANCODE_Y);
    }
    // (an ini of before the special attack, mark and gestures keys: theirs as the defaults unless a key of the ini's has
    // it - G the town's Gestures' in a hunt goes to the gestures panel)
    for (int i : {int(BIND_SPECIAL_ATTACK), int(BIND_MARK), int(BIND_GESTURE)}) {
        if (!app_setting("KeybindsHunt", kBindNames[i], "").empty()) continue;
        if (i == BIND_GESTURE) bind_remove(b.hunt[BIND_TOWN_GESTURES], SDL_SCANCODE_G);
        bool taken = false;
        for (int j = 0; j < BINDS; j++)
            if (j != i && bind_contains(b.hunt[j], d.hunt[i][0])) taken = true;
        for (int k = 0; k < kBindKeys; k++) b.hunt[i][k] = taken ? 0 : d.hunt[i][k];
    }
#endif
    return b;
}

bool controls_keyboard_mouse() { return g_kbm == 3; }

#ifndef __ANDROID__
bool controls_mouse_captured() { return g_mouse_captured; }
int controls_last_device() { return g_last_device; }
void controls_mouse_let_go(const char* why) { mouse_let_go(why); }
void controls_pointer_on_touch_screen(bool on) { g_pointer_on_touch = on; }
// The Free mouse key: let go of the captured mouse, or take it again (in a hunt for the hunt's capture, on the picture's
// next click for the click's)
void controls_mouse_toggle_free() {
    if (g_mouse_captured || g_mouse_grab) {
        mouse_free("the Free mouse key");
        return;
    }
    g_mouse_refused = false, g_mouse_manual_off = false;
    if (controls_keyboard_mouse() && (!g_set.mouse_hunt || touch_camera_free())) g_mouse_grab = true;
    std::fprintf(stderr, "[input] the Free mouse key: the mouse is the game's again\n");
}
void controls_mouse_free_for_touch(bool free) {
    static bool freed = false;
    g_big_touch = free;
    if (free && !freed) {
        freed = g_mouse_captured || g_mouse_grab;
        if (freed) mouse_free("a hunt's big touch panel");
    } else if (!free && freed) {
        freed = false;
        g_mouse_refused = false, g_mouse_manual_off = false;
        if (controls_keyboard_mouse() && (!g_set.mouse_hunt || touch_camera_free())) g_mouse_grab = true;
        std::fprintf(stderr, "[input] the big touch panel closed: the mouse is the game's again\n");
    }
}
void controls_shortcut_used() { mods_spend(); }
void controls_press(std::uint32_t bits) { pressed(bits); }
bool controls_menu_mouse() { return g_set.menu_mouse; }
#ifndef __ANDROID__
int controls_compass_mode(const std::string& v) {
    const char* s = v.c_str();
    return !SDL_strcasecmp(s, "off") ? COMPASS_OFF : !SDL_strcasecmp(s, "stick") ? COMPASS_STICK
         : !SDL_strcasecmp(s, "both") ? COMPASS_BOTH : COMPASS_ZL;
}
int controls_compass(int* sel, int binds[8]) {
    const int* t = compass::table(compass::g_open);
    if (!t) return COMPASS_NONE;
    if (sel) *sel = compass::g_sel;
    if (binds) std::copy(t, t + 8, binds);
    return compass::g_open;
}
#endif
int controls_run_uturn_ms(const std::string& v) {
    const char* s = v.c_str();
    return !SDL_strcasecmp(s, "quick") ? 200 : !SDL_strcasecmp(s, "normal") || !SDL_strcasecmp(s, "on") ? 300
         : !SDL_strcasecmp(s, "wide") ? 450 : 0;
}
int controls_pre_input_ms(const std::string& v) {
    const char* s = v.c_str();
    return !SDL_strcasecmp(s, "off") ? 0 : !SDL_strcasecmp(s, "short") ? 400 : !SDL_strcasecmp(s, "long") ? 900
           : !SDL_strcasecmp(s, "longest") ? 1200 : 600;
}
bool controls_fast_menu_cursor() { return g_set.menu_mouse && g_set.fast_menu_cursor; }
bool controls_menu_presses(int down, int right, bool then_a) {
    if (!controls_menu_mouse_engaged()) return false;
    const int n = std::abs(down) + std::abs(right) + (then_a ? 1 : 0);
    if (n == 0 || g_menu_wheel_n + n > kMenuPressMax) return false;
    for (int k = 0; k < std::abs(down); k++)
        g_menu_kind[g_menu_wheel_n] = 1, g_menu_wheel[g_menu_wheel_n++] = down > 0 ? mh4n::kPadDown : mh4n::kPadUp;
    for (int k = 0; k < std::abs(right); k++)
        g_menu_kind[g_menu_wheel_n] = 1, g_menu_wheel[g_menu_wheel_n++] = right > 0 ? mh4n::kPadRight : mh4n::kPadLeft;
    if (then_a) g_menu_kind[g_menu_wheel_n] = 1, g_menu_wheel[g_menu_wheel_n++] = mh4n::kPadA;
    std::fprintf(stderr, "[Info] Controls: menu click: %+d down, %+d right%s (queued %d)\n", down, right,
                 then_a ? ", then A" : "", g_menu_wheel_n);
    return true;
}
bool controls_menu_hover_presses(int down, int right) {
    if (!controls_menu_mouse_engaged() || (g_menu_wheel_hold && g_menu_hold_kind != 2)) return false;
    for (int k = 0; k < g_menu_wheel_n; k++)
        if (g_menu_kind[k] != 2) return false;  // (a click's or the wheel's presses wait: they first)
    const int n = std::abs(down) + std::abs(right);
    if (n > kMenuPressMax) return false;
    g_menu_wheel_n = 0;  // (the hover's waiting, not started: cancelled; the one held goes on)
    for (int k = 0; k < std::abs(down); k++)
        g_menu_kind[g_menu_wheel_n] = 2, g_menu_wheel[g_menu_wheel_n++] = down > 0 ? mh4n::kPadDown : mh4n::kPadUp;
    for (int k = 0; k < std::abs(right); k++)
        g_menu_kind[g_menu_wheel_n] = 2, g_menu_wheel[g_menu_wheel_n++] = right > 0 ? mh4n::kPadRight : mh4n::kPadLeft;
    return true;
}
void controls_menu_hover_pending(int *down, int *right) {
    *down = *right = 0;
    for (int k = 0; k < g_menu_wheel_n; k++) {
        if (g_menu_kind[k] != 2) continue;
        const u32 b = g_menu_wheel[k];
        *down += b == mh4n::kPadDown ? 1 : b == mh4n::kPadUp ? -1 : 0;
        *right += b == mh4n::kPadRight ? 1 : b == mh4n::kPadLeft ? -1 : 0;
    }
}
bool controls_menu_hover_settled(int frames) {
    if (g_menu_wheel_hold || g_menu_wheel_n > 0) return false;
    return static_cast<int>(Port::Hooks::CurrentGameState().frame - g_menu_release_frame) >= frames;
}
bool controls_menu_presses_busy() { return g_menu_wheel_n > 0 || g_menu_wheel_hold != 0; }
bool controls_menu_mouse_engaged() {
    if (!g_set.menu_mouse) return false;
    const Port::Hooks::GameState g = Port::Hooks::CurrentGameState();
    return g.menu == 1 || g.front_end == 1;
}
#endif

void controls_capture(bool on, bool mouse) {
    if (on && !g_capture) g_captured = -1;
    g_capture = on, g_capture_mouse = on && mouse;
}

int controls_take_key() {
    const int c = g_captured;
    g_captured = -1;
    return c;
}

int controls_combo_pad_value(const std::string& text) {
    for (int i = 1; i < (int)std::size(kComboPadKeys); i++)
        if (!SDL_strcasecmp(text.c_str(), kComboPadKeys[i])) return i;
    if (!SDL_strncasecmp(text.c_str(), "Raw", 3) && text.size() > 3 && text.size() <= 5 &&
        text.find_first_not_of("0123456789", 3) == std::string::npos) {
        const int i = std::atoi(text.c_str() + 3);
        if (i >= 0 && i < kComboPadRaws) return kComboPadRaw + i;
    }
    return 0;
}
std::string controls_combo_pad_key(int value) {
    if (value >= kComboPadRaw && value < kComboPadRaw + kComboPadRaws) return "Raw" + std::to_string(value - kComboPadRaw);
    return value > 0 && value < (int)std::size(kComboPadKeys) ? kComboPadKeys[value] : kComboPadKeys[0];
}
void controls_pad_capture(bool on) {
    if (on == g_pad_capture) return;
    g_pad_capture = on, g_pad_captured = -1, g_snap.clear();
    if (on)
        for (const Pad& p : g_pads) g_snap.push_back(snap_of(p));
    else if (Pad* p = find_pad(g_active); p && any_button(p->pad))
        g_remapped = p->id;  // (the button pressed for it, still held: not the menu's until let go)
    imgui_pad();
    std::fprintf(stderr, "[Info] Controls: a controller button for a combined button: %s\n", on ? "waiting" : "done");
}
int controls_take_pad() {
    const int v = g_pad_captured;
    g_pad_captured = -1;
    return v;
}
