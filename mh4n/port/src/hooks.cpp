#include "hooks.h"

#include "game_addr.h"
#include "hunt_aids.h"
#ifndef __ANDROID__
#include "presence.h"  // (where the player is: the PC app's Discord Rich Presence)
#endif
#include "weapon_tree.h"
#include "onescreen.h"
#include "swkbd_bridge.h"
#include "gather.h"  // (gather everything in one press, 1.0.1)

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <initializer_list>
#include <iterator>
#include <memory>
#include <mutex>
#include <sstream>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>
#include <fmt/format.h>
#if __has_include("mh4n/pacing_trace.h")
#include "mh4n/guest_sleep.h"
#include "mh4n/pacing_trace.h"
#define PACE_MARK(kind, value) mh4n::pacing::Mark(mh4n::pacing::kind, (value))
#define PACE_GAME_FRAME(value) mh4n::pacing::g_game_frame.store((value), std::memory_order_relaxed)
#else
#define PACE_MARK(kind, value) ((void)0)
#define PACE_GAME_FRAME(value) ((void)0)
#endif

// Guest memory is read and written like recompiled code does, in the mode the build selects
// (RC_PAGED for Azahar's page table, flat otherwise: see tools/recomp/runtime/recomp.h).
extern "C" {
#include "recomp.h"
}

namespace Port::Hooks {

namespace {

// ── The platform: everything the hooks use from the program that runs the game (platform.h).

/// What the hooks do when no platform was set: nothing.
class NullPlatform final : public Platform {
public:
    void Log(LogLevel, const std::string&) override {}
    std::string UserDir() override { return {}; }
    void SetRefreshRate(double) override {}
    void SetTopScreenRows(std::uint32_t) override {}
    double GameSeconds() override { return 0.0; }
    bool IsRunning() override { return false; }
    void RefreshScreenLayout() override {}
    void SetScreenOverlay(const ScreenOverlay&) override {}
    void SetTopScreenWidth(std::uint32_t) override {}
    bool SetOption(const std::string&, const std::string&) override { return false; }
    std::string GetOption(const std::string&) override { return {}; }
    void InstallNetSync(NetSyncMode, double, std::vector<std::string>&) override {}
    void VoteEndSkip(bool) override {}
    bool EndSkipAgreed() override { return true; }  // no room, no peers
};
NullPlatform null_platform;
Platform* platform = &null_platform;

Platform& P() {
    return *platform;
}

template <typename... Args>
void LogInfo(fmt::format_string<Args...> format, Args&&... args) {
    P().Log(LogLevel::Info, fmt::format(format, std::forward<Args>(args)...));
}

// USA v1.3.0 addresses and offsets (docs/research/system-services.md, widescreen.md). The addresses are GameAddrs
// (game_addr.h, config/port_addresses.txt): another version's library gives each one's address in that version.
GameAddr SMAIN_INSTANCE{0x01057194};  // sMhMain*: the engine's main system (an sMain)
constexpr u32 SMAIN_RATE = 0x2c;            // f32: the unit of delta, in frames per second (60)
constexpr u32 SMAIN_CAP = 0x30;             // f32: frame-rate cap of the frame limiter
constexpr u32 SMAIN_FPS = 0x34;             // f32: measured frame rate, refreshed each second
constexpr u32 SMAIN_DELTA = 0x5c;           // f32: last frame's length in 1/rate s
GameAddr VBLANK_TOP{0x0110d004};      // VBlank counters kept by the GX library
GameAddr VBLANK_BOTTOM{0x0110d008};
GameAddr FRAMES_SUBMITTED{0x010571d4};
GameAddr SLTRENDER_INSTANCE{0x010572cc};
constexpr u32 SLTRENDER_DISPLAY_SKIP = 0x8aa8;  // u32[2] mDisplaySkip: top, bottom
// Render settings word: bits set by sLtRender's property setters (0x00bf685c registers them):
// 0x1 mVSyncEdit, 0x4 mTripleBufferRenderWaitEdit, 0x8 mUpsideToTopEdit, 0x10 mYFlipEdit,
// 0x40 mULCDEnableEdit, 0x100 mParallelRenderingEdit, 0x400 mFSAA_2D,
// 0x100000 mDitherDisplay0, 0x200000 mDitherDisplay1, 0x400000 mProfileRFPS
constexpr u32 SLTRENDER_RENDER_FLAGS = 0x6ba8;
constexpr u32 RENDER_DITHER = 0x300000;         // mDitherDisplay0 | mDitherDisplay1
constexpr u32 RENDER_STEREO = 0x40;             // mULCDEnableEdit: the top screen drawn once per eye
constexpr u32 RENDER_ANTIALIASING = 0x4400;     // mFSAA_2D (0x400) and 0x4000: the game's anti-aliasing
                                                // (the community's Trinity Disabler clears both; without
                                                // them the edges are jagged)
GameAddr SAREA_INSTANCE{0x01057298};      // sMhArea*: the game areas alive (scene-observable.md)
GameAddr SCAMERA_INSTANCE{0x0105729c};    // sMhCamera*
constexpr u32 SCAMERA_VIEWPORTS = 0x18;         // 8 viewports of 0x1a8 bytes
constexpr u32 VIEWPORT_SIZE = 0x1a8;
constexpr u32 VIEWPORT_CAMERA = 0x04;           // uCamera*
constexpr u32 VIEWPORT_DISPLAY = 0x16;          // u8: 0 top screen, 1 bottom screen
constexpr u32 VIEWPORT_SCENE_TEXTURE = 0x0c;    // sub-scene texture: region from its size
constexpr u32 VIEWPORT_Y0 = 0x28, VIEWPORT_Y1 = 0x30;  // region rows (the screen's width)
constexpr u32 VIEWPORT_MODE = 0x15;             // u8 mMode: 0 the whole 400 rows, 2..9 halves or
                                                // quarters of them, 1 and >= 10 a region its
                                                // owner sets (0xa: the virtual-rect mode)
constexpr u32 SLTRENDER_SCENE = 0x6c28;         // nDraw::Scene*: the main render target
constexpr u32 SLTRENDER_TOP_TRANSFER_Y = 0x6e1c;   // u32: first row of the top screen's image in
                                                   // the composited target (512 - 400 = 112)
constexpr u32 SLTRENDER_BOTTOM_TRANSFER_Y = 0x6e24;  // u32: the same for the bottom screen's (112)
constexpr u32 SCENE_TARGET = 0x50, TARGET_TEXTURES = 0x34, TEXTURE_SIZE = 0x18;
constexpr u32 TOP_ROWS = 400, LCD_COLUMNS = 240;   // top screen in framebuffer orientation
constexpr float NATIVE_ASPECT = 400.0f / 240.0f;

float ReadF32(RCtx* ctx, u32 addr) {
    const u32 v = rd32(ctx, addr);
    float f;
    std::memcpy(&f, &v, sizeof(f));
    return f;
}

void WriteF32(RCtx* ctx, u32 addr, float f) {
    u32 v;
    std::memcpy(&v, &f, sizeof(v));
    wr32(ctx, addr, v);
}

/// Options from <Azahar user dir>/mh4u.ini, overridden by environment variables.
struct Options {
    float fps_cap = 0;      // fps / MH4U_FPS: frame-rate cap, 0 = the game's own
    // pace / MH4U_PACE: what starts a frame. vblank: the top screen's emulated VBlank, as a console's vsync does (one
    // frame start a VBlank, or every n-th one for a cap of 1/n of the refresh rate; a frame that runs past its VBlank
    // starts the next at once, so a slow scene is not halved); limiter: the game's own limiter alone (its clock, so
    // its frames drift against the VBlank and the display's vsync, and a picture now and then is shown twice or never).
    // limiter unless set (the Android app sets vblank): the deterministic runs keep the reference's timeline
    bool pace_vblank = false;
    // limiter_sleep / MH4U_LIMITER_SLEEP: the game's limiter sleeps whole milliseconds and then spins on the clock for
    // the rest (1 to 2 ms a frame at full speed: a core busy for nothing, and heat); on: the port sleeps most of it,
    // to within a fraction of a millisecond, and the limiter spins only that (off unless set, as pace)
    bool limiter_sleep = false;
    // steady / MH4U_STEADY (with pace = vblank): when the game cannot hold the cap, it runs at an even half (a third...)
    // of it, every 2nd (3rd...) VBlank, instead of swinging between them (on a 120 Hz screen: 60 steady instead of 70 to
    // 110); back up once its frames have room for the faster rate again, or a try of it holds. Off unless set: the
    // player's choice
    bool steady = false;
    float refresh_rate = 0; // refresh_rate / MH4U_REFRESH_RATE: emulated LCD Hz, 0 = the 3DS's
    // job_poll_us / MH4U_JOB_POLL_US: with a frame-rate cap above 60, the game's job workers look for work every that
    // many microseconds instead of every 1 ms (their SleepThread in the loop at JOB_POLL_SLEEP_RET); the main thread
    // waits on them each frame. 0 (the default): the game's own millisecond
    u32 job_poll_us = 0;
    // job_poll_all / MH4U_JOB_POLL_ALL (a measurement aid for the phones): job_poll_us at any cap, 60 and below too
    bool job_poll_all = false;
                            // (or, with an fps above 60, that fps: see RefreshRate)
    float widescreen = 0;   // widescreen / MH4U_WIDESCREEN: top-screen aspect ratio, 0 = native
    bool widescreen_match = false;  // widescreen = match: the top screen takes the frontend's
                                    // window shape (SetWindowSize), resolved by Install
    bool wide_render = false;  // wide_render / MH4U_WIDE_RENDER: render the wider image itself
    u32 trace_every = 0;    // trace_frames / MH4U_TRACE_FRAMES: log frame timing every n frames
    bool trace_panels = false;  // trace_panels / MH4U_TRACE_PANELS: log touch-panel activity
    u32 render_set = 0, render_clear = 0;  // render_flags_set/_clear: bits of the render word
    bool dither = true;     // dither / MH4U_DITHER: the game's dither pattern on both screens
    bool stereo_3d = false; // stereo_3d / MH4U_STEREO_3D: the game's stereoscopic 3D (a second pass
                            // of the top screen for the right eye, even with the 3D slider at 0)
    bool antialiasing = true;  // antialiasing / MH4U_ANTIALIASING: the game's own anti-aliasing (off
                               // saves its pass at a high internal resolution, where it matters less)
    float fov = 1.0f;       // fov / MH4U_FOV: the top screen's cameras' vertical field of view times
                            // this, 0.5 to 2 (GetProjMatrix; the MHGU port's Field of view)
    u32 kick_button = 0;    // kick / MH4U_KICK: 3DS button that kicks (the game's pad bits)
    u32 target_button = 0;  // target / MH4U_TARGET: 3DS button for the target camera panel
    u32 skip_button = 0x800;  // skip / MH4U_SKIP: 3DS button that taps the touch screen's Skip
                              // once a quest is complete (ZR unless set: the kick does nothing then)
    u32 skip_end_buttons = 0x400 | 0x800;  // skip_end / MH4U_SKIP_END: buttons held together to end
                                           // the wait after a quest (ZL+ZR), with everyone's say-so online
    float skip_end_hold = 1.0f;  // skip_end_hold / MH4U_SKIP_END_HOLD: seconds they are held
    u32 skip_panel = 0xb;   // skip_panel: the touch-screen button whose tap the skip button makes
                            // (the panel manager's Skip, 0xb, as the stylus's tap on it shows)
    int skip_hint = 1;      // skip_hint / MH4U_SKIP_HINT: 0 off, 1 a hint on screen, 2 flashing
    ScreenOverlay touch_overlay;  // touch_overlay / MH4U_TOUCH_OVERLAY (custom layout)
    PanelView quest_overlay{true};   // quest_overlay / MH4U_QUEST_OVERLAY: in quests, the map
                                     // alone, at its size and place
    PanelView target_overlay{true};  // target_overlay / MH4U_TARGET_OVERLAY: with it, the
                                     // target camera panel in a view of its own
    int quest_overlay_test = -1;  // quest_overlay_test / MH4U_QUEST_OVERLAY_TEST: show the map's
                                  // part of slot n all the time (to check the drawing)
    bool quick_items = false;     // quick_items / MH4U_QUICK_ITEMS (1.0.1.1): the quest's item shortcuts panel for
                                  // the app to show on the main screen (GameState::items_slot)
    bool bow_aim = true;          // bow_aim / MH4U_BOW_AIM (1.0.1.1): a bow's shot goes to the monster as it is let go
                                  // (BowAimStep), on unless "off"
    bool hud_edges = true;  // hud_edges / MH4U_HUD_EDGES: with wide_render, HUD to the edges
    float hud_anchor = 0;   // hud_anchor (the PC app's HUD anchor): the HUD's sides no further out than this aspect
                            // ratio's width ("16:9", "21:9", "32:9"; 0, "whole": the picture's edges)
    u32 trace_layout = 0;   // trace_layout / MH4U_TRACE_LAYOUT: log HUD objects every n frames
    NetSyncMode net_sync = NetSyncMode::Off;  // net_sync / MH4U_NET_SYNC (1.0.2: off unless turned on; on: Session)
    float net_sync_slack = 0;  // net_sync_slack / MH4U_NET_SYNC_SLACK: ms, 0 = the default
    u32 filters_off = 0;    // bloom, motion_blur, depth_of_field, radial_blur, haze = off: the
                            // screen filters (FILTER_* bits) the port skips
    bool trace_filters = false;  // trace_filters / MH4U_TRACE_FILTERS: log the filters drawn
    bool trace_state = false;    // trace_state / MH4U_TRACE_STATE: log the game's state (GameState) as it changes
    bool trace_state_actions = false;  // trace_state = actions: the hunter's every action too
    u32 hud_probe = 0;      // hud_probe (tests): the top-screen layout object with this hash drawn off the screen
    // Comforts after jM5557's MH4U QOL mods (Qol* below), each off unless set: qol_hold_gather (holding A carves,
    // gathers, mines and catches bugs again and again), qol_flex_cancel (moving, rolling or another action ends the flex
    // after a drink), qol_sharpen_cancel (B while sharpening rolls out of it), qol_rewards_no_limit (the rewards
    // screen's countdown stands still)
    bool qol_hold_gather = false, qol_flex_cancel = false, qol_sharpen_cancel = false, qol_rewards_no_limit = false;
    // rewards_send_all: choosing "Send to Item Box" on the quest's rewards screen sends every reward that fits at once
    // (Alfonso's idea, S43; QolRewardsSendAll below), off unless set
    bool rewards_send_all = false;
    // supply_box_wait (tests, 1.0.2): the supply box keeps the game's wait between items (SupplyBoxStep below: without
    // it, always, each item can be followed by the next at once); off unless set, and live
    bool supply_box_wait = false;
    // dlc_flags (1.0.1): with the game's DLC installed, the save's DLC flag set so that the game uses it in every save
    // (DlcFlagsStep below), on unless "off"; read at the start
    bool dlc_flags = true;
    // single_screen / MH4U_SINGLE_SCREEN: the touch screen's menus drawn on the top screen by the game (onescreen.cpp,
    // after Heavenfall's arrangement); off unless set
    bool single_screen = false;
    bool effects = true;    // effects / MH4U_EFFECTS = off: the game's particle effects are not drawn (Effects below)
    // hud_<part> = dx dy: a part of the hunting HUD moved by this much (top-screen pixels, right and down: the app's
    // layout editor drags it; item_bar is hud_items as an earlier version wrote it)
    float hud_dx[HUD_PART_COUNT] = {}, hud_dy[HUD_PART_COUNT] = {};
    // (1.0.2) hud_<part> = dx dy size hidden: the part's own size, HUD_PART_MIN .. HUD_PART_MAX (1 unless given), and
    // hidden (1; 0 unless given): the editor's - / + and Hide. "dx dy" alone, as up to 1.0.1.1, is both at their defaults
    float hud_k[HUD_PART_COUNT] = {1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f};
    bool hud_hidden[HUD_PART_COUNT] = {};
    // (1.0.2) hud_size / MH4U_HUD_SIZE: the HUD's size, 60 to 100 % (Graphics & Audio > Screen and HUD), each part toward
    // its corner times its own size, and the quests' talk and yes / no windows with the game's other HUD (HUD_GROUPS)
    float hud_size = 1.0f;
};
static_assert(HUD_PART_COUNT == 7, "Options::hud_k's defaults");
constexpr float HUD_PART_MIN = 0.5f, HUD_PART_MAX = 2.0f, HUD_SIZE_MIN = 0.6f;

// The screen filters an option can turn off (see SCREEN_FILTERS below), by option name.
constexpr u32 FILTER_BLOOM = 1u << 0, FILTER_MOTION_BLUR = 1u << 1, FILTER_DEPTH_OF_FIELD = 1u << 2,
              FILTER_RADIAL_BLUR = 1u << 3, FILTER_HAZE = 1u << 4;
constexpr std::pair<const char*, u32> FILTER_OPTIONS[] = {{"bloom", FILTER_BLOOM},
                                                          {"motion_blur", FILTER_MOTION_BLUR},
                                                          {"depth_of_field", FILTER_DEPTH_OF_FIELD},
                                                          {"radial_blur", FILTER_RADIAL_BLUR},
                                                          {"haze", FILTER_HAZE}};

/// The 3DS buttons by name, and the bit sPad::processInput gives each in the held word.
constexpr std::pair<const char*, u32> PAD_BITS[] = {
    {"A", 0x2000}, {"B", 0x4000},  {"X", 0x1000},  {"Y", 0x8000},  {"L", 0x100},
    {"R", 0x200},  {"ZL", 0x400},  {"ZR", 0x800},  {"START", 0x8}, {"UP", 0x10},
    {"DOWN", 0x40}, {"LEFT", 0x80}, {"RIGHT", 0x20}};

/// A 3DS button name -> the bit sPad::processInput gives it in the held word.
u32 PadBit(std::string name) {
    std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return std::toupper(c); });
    for (const auto& [n, bit] : PAD_BITS) {
        if (name == n) {
            return bit;
        }
    }
    return 0;
}

/// The name of the 3DS button with that bit ("ZR"), or "".
std::string PadName(u32 bit) {
    for (const auto& [n, b] : PAD_BITS) {
        if (b == bit) {
            return n;
        }
    }
    return "";
}

/// "ZL+ZR" -> the bits of those buttons (0 for a name that isn't one, or "off").
u32 PadBits(const std::string& names) {
    u32 bits = 0;
    std::stringstream in(names);
    std::string name;
    while (std::getline(in, name, '+')) {
        name.erase(std::remove_if(name.begin(), name.end(), [](unsigned char c) { return std::isspace(c); }),
                   name.end());
        const u32 bit = PadBit(name);
        if (bit == 0) {
            return 0;
        }
        bits |= bit;
    }
    return bits;
}

/// The names of the buttons in `bits`, "ZL+ZR".
std::string PadNames(u32 bits) {
    std::string names;
    for (const auto& [n, b] : PAD_BITS) {
        if (bits & b) {
            names += (names.empty() ? "" : "+") + std::string(n);
        }
    }
    return names;
}

bool IsOn(const std::string& value) {
    return value == "1" || value == "true" || value == "on" || value == "yes";
}

bool IsOff(const std::string& value) {
    return value == "0" || value == "false" || value == "off" || value == "no";
}

/// The HUD's parts the player can move (HUD_PARTS below), by their keys: hud_<key> in mh4u.ini.
constexpr const char* HUD_KEYS[HUD_PART_COUNT] = {"clock", "bars", "sharpness", "party", "map", "target", "items"};

/// "hud_bars" -> the part's index, else -1.
int HudPartIndex(const std::string& key) {
    if (key.compare(0, 4, "hud_") != 0) {
        return -1;
    }
    for (int k = 0; k < HUD_PART_COUNT; ++k) {
        if (key.compare(4, std::string::npos, HUD_KEYS[k]) == 0) {
            return k;
        }
    }
    return -1;
}
Options options;
u64 frames = 0;
int missing_hook_points = 0;  // in the code library Install saw last
std::atomic<bool> quest_map_off{false};  // ToggleQuestMap: the whole touch screen in quests too

// The frontend's surface shape (Port::SetWindowSize), for `widescreen = match`.
u32 window_width = 0;
u32 window_height = 0;
// The part of the top screen's picture the frontend shows, a fraction of its width centred (Port::SetShownWidth; 0: all
// of it): the PC app's window narrower than the picture the game was started with
std::atomic<float> shown_width{0.0f};

// An overlay or widescreen read at boot has to have the screen layout worked out again once
// the game draws (see Frame): Android works the layout out as the surface appears, before
// the game starts and Install() reads the options. The portrait flag is captured in Install
// too, which runs on the Java thread; the frame hook runs on the guest fiber and must not
// call JNI.
bool relayout_for_overlay = false;
bool relayout_portrait = false;

/// "16:9", "1.7778", "off"/"0" -> aspect ratio (0 = native).
float ParseAspect(const std::string& v) {
    const auto colon = v.find(':');
    if (colon != std::string::npos) {
        const float w = std::strtof(v.c_str(), nullptr);
        const float h = std::strtof(v.c_str() + colon + 1, nullptr);
        return h > 0 ? w / h : 0.0f;
    }
    return std::max(0.0f, std::strtof(v.c_str(), nullptr));
}

void Set(Options& o, const std::string& key, const std::string& value) {
    if (key == "fps") {
        o.fps_cap = std::max(0.0f, std::strtof(value.c_str(), nullptr));
    } else if (key == "pace") {
        o.pace_vblank = value != "limiter";
    } else if (key == "limiter_sleep") {
        o.limiter_sleep = IsOn(value);
    } else if (key == "steady") {
        o.steady = IsOn(value);
    } else if (key == "refresh_rate") {
        o.refresh_rate = std::max(0.0f, std::strtof(value.c_str(), nullptr));
    } else if (key == "job_poll_all") {
        o.job_poll_all = IsOn(value);
    } else if (key == "job_poll_us") {
        o.job_poll_us = static_cast<u32>(std::clamp(std::strtol(value.c_str(), nullptr, 10), 0L, 1000L));
    } else if (key == "widescreen") {
        // match: the frontend passes its window's shape (Port::SetWindowSize) and Install
        // resolves it; the other values are the aspect ratio itself
        o.widescreen_match = value == "match" || value == "auto" || value == "screen";
        o.widescreen = o.widescreen_match ? 0.0f : ParseAspect(value);
    } else if (key == "wide_render") {
        o.wide_render = IsOn(value);
    } else if (key == "dither") {
        o.dither = IsOn(value);
    } else if (key == "stereo_3d") {
        o.stereo_3d = IsOn(value);
    } else if (key == "antialiasing") {
        o.antialiasing = IsOn(value);
    } else if (key == "fov") {
        const float f = std::strtof(value.c_str(), nullptr);
        o.fov = f > 0.0f ? std::clamp(f, 0.5f, 2.0f) : 1.0f;
    } else if (key == "render_flags_set") {
        o.render_set = static_cast<u32>(std::strtoul(value.c_str(), nullptr, 0));
    } else if (key == "render_flags_clear") {
        o.render_clear = static_cast<u32>(std::strtoul(value.c_str(), nullptr, 0));
    } else if (key == "trace_panels") {
        o.trace_panels = IsOn(value);
    } else if (key == "kick") {
        o.kick_button = PadBit(value);
    } else if (key == "target") {
        o.target_button = PadBit(value);
    } else if (key == "skip") {
        o.skip_button = PadBit(value);
    } else if (key == "skip_end") {
        o.skip_end_buttons = PadBits(value);
    } else if (key == "skip_end_hold") {
        o.skip_end_hold = std::clamp(std::strtof(value.c_str(), nullptr), 0.2f, 10.0f);
    } else if (key == "skip_panel") {
        o.skip_panel = static_cast<u32>(std::clamp(std::strtol(value.c_str(), nullptr, 0), 0L, 0xffL));
    } else if (key == "skip_hint") {
        o.skip_hint = IsOff(value) ? 0 : value == "flash" ? 2 : 1;
    } else if (key == "touch_overlay") {
        o.touch_overlay = ParseOverlay(value);
    } else if (key == "quest_overlay") {
        o.quest_overlay = ParseQuestOverlay(value);
    } else if (key == "target_overlay") {
        o.target_overlay = ParseTargetOverlay(value);
    } else if (key == "quick_items") {
        o.quick_items = IsOn(value);
    } else if (key == "bow_aim") {
        o.bow_aim = !IsOff(value);
    } else if (key == "quest_overlay_test") {
        // a slot the map can start in: 0, 1, 3 or 4
        const long slot = std::strtol(value.c_str(), nullptr, 10);
        o.quest_overlay_test = slot >= 0 && slot <= 4 && slot != 2 ? static_cast<int>(slot) : -1;
    } else if (key == "net_sync") {
        o.net_sync = ParseNetSyncMode(value);
    } else if (key == "net_sync_slack") {
        o.net_sync_slack = std::max(0.0f, std::strtof(value.c_str(), nullptr));
    } else if (key == "hud_edges") {
        o.hud_edges = IsOn(value);
    } else if (key == "hud_anchor") {
        o.hud_anchor = value == "whole" || value == "off" ? 0.0f : ParseAspect(value);
    } else if (key == "trace_layout") {
        o.trace_layout = static_cast<u32>(std::max(0L, std::strtol(value.c_str(), nullptr, 10)));
    } else if (key == "trace_frames") {
        o.trace_every = static_cast<u32>(std::max(0L, std::strtol(value.c_str(), nullptr, 10)));
    } else if (key == "trace_filters") {
        o.trace_filters = IsOn(value);
    } else if (Gather::SetOption(key, value)) {
        // gather_all, gather_trace (gather.cpp keeps them)
    } else if (key == "qol_hold_gather") {
        o.qol_hold_gather = IsOn(value);
    } else if (key == "qol_flex_cancel") {
        o.qol_flex_cancel = IsOn(value);
    } else if (key == "qol_sharpen_cancel") {
        o.qol_sharpen_cancel = IsOn(value);
    } else if (key == "qol_rewards_no_limit") {
        o.qol_rewards_no_limit = IsOn(value);
    } else if (key == "rewards_send_all") {
        o.rewards_send_all = IsOn(value);
    } else if (key == "supply_box_wait") {
        o.supply_box_wait = IsOn(value);
    } else if (key == "dlc_flags") {
        o.dlc_flags = !IsOff(value);
    } else if (key == "single_screen") {
        o.single_screen = IsOn(value);
    } else if (key == "effects") {
        o.effects = !IsOff(value);
    } else if (HuntAids::SetOption(key, value)) {
        // monsters_on_map, damage_numbers (hunt_aids.cpp keeps them)
    } else if (WeaponTree::SetOption(key, value)) {
        // weapon_tree, weapon_tree_trace (weapon_tree.cpp keeps them)
    } else if (key == "trace_state") {
        o.trace_state = IsOn(value) || value == "actions";
        o.trace_state_actions = value == "actions";
    } else if (key == "hud_probe") {
        o.hud_probe = static_cast<u32>(std::strtoul(value.c_str(), nullptr, 16));
    } else if (key == "hud_size") {
        // (percent, 60 to 100; a fraction, 0.6 to 1, too)
        float v = std::strtof(value.c_str(), nullptr);
        if (v > 2.0f) v /= 100.0f;
        o.hud_size = v > 0 ? std::clamp(v, HUD_SIZE_MIN, 1.0f) : 1.0f;
    } else if (const int part = key == "item_bar" ? HUD_PART_COUNT - 1 : HudPartIndex(key); part >= 0) {
        float dx = 0, dy = 0, k = 1.0f;
        int hidden = 0;
        std::istringstream in(value);
        in >> dx >> dy;
        if (!(in >> k) || !(k > 0)) k = 1.0f;  // ("dx dy" alone: as up to 1.0.1.1)
        if (!(in >> hidden)) hidden = 0;
        o.hud_dx[part] = std::clamp(dx, -400.0f, 400.0f);
        o.hud_dy[part] = std::clamp(dy, -240.0f, 240.0f);
        if (key != "item_bar") {  // (the item bar's place as an earlier version wrote it: its place alone)
            o.hud_k[part] = std::clamp(k, HUD_PART_MIN, HUD_PART_MAX);
            o.hud_hidden[part] = hidden != 0;
        }
#ifndef __ANDROID__
        // (the PC's first 1.0.2 test builds wrote "dx dy hidden": hidden too)
        if (key != "item_bar" && value.find("hidden") != std::string::npos) o.hud_hidden[part] = true;
#endif
    } else {
        for (const auto& [name, bit] : FILTER_OPTIONS) {
            if (key == name) {
                // on (the game's own, as on a 3DS) unless turned off
                o.filters_off = IsOff(value) ? o.filters_off | bit : o.filters_off & ~bit;
            }
        }
    }
}

std::string Trim(const std::string& s) {
    const auto b = s.find_first_not_of(" \t\r\n");
    const auto e = s.find_last_not_of(" \t\r\n");
    return b == std::string::npos ? "" : s.substr(b, e - b + 1);
}

Options LoadOptions(std::vector<std::string>& log) {
    Options o;
    Gather::Reset();  // (gather.cpp's options are read with these: off unless set)
    Gather::SetLog([](const std::string& line) { LogInfo("{}", line); });
    const std::string path = P().UserDir() + "mh4u.ini";
    // through the platform, not std::ifstream: on Android the user folder is not the host's
    // root, and only the host's file layer translates the guest path to the file under it.
    std::vector<std::string> lines;
    if (P().ReadTextLines(path, lines)) {
        for (auto& line : lines) {
            line = Trim(line.substr(0, line.find('#')));
            const auto eq = line.find('=');
            if (eq != std::string::npos) {
                Set(o, Trim(line.substr(0, eq)), Trim(line.substr(eq + 1)));
            }
        }
        log.push_back("options from " + path);
    }
    const std::pair<const char*, const char*> env[] = {
        {"MH4U_FPS", "fps"},
        {"MH4U_REFRESH_RATE", "refresh_rate"},
        {"MH4U_JOB_POLL_US", "job_poll_us"},
        {"MH4U_JOB_POLL_ALL", "job_poll_all"},
        {"MH4U_PACE", "pace"},
        {"MH4U_LIMITER_SLEEP", "limiter_sleep"},
        {"MH4U_STEADY", "steady"},
        {"MH4U_WIDESCREEN", "widescreen"},
        {"MH4U_WIDE_RENDER", "wide_render"},
        {"MH4U_TRACE_FRAMES", "trace_frames"},
        {"MH4U_TRACE_PANELS", "trace_panels"},
        {"MH4U_KICK", "kick"},
        {"MH4U_TARGET", "target"},
        {"MH4U_SKIP", "skip"},
        {"MH4U_SKIP_END", "skip_end"},
        {"MH4U_SKIP_END_HOLD", "skip_end_hold"},
        {"MH4U_SKIP_HINT", "skip_hint"},
        {"MH4U_TOUCH_OVERLAY", "touch_overlay"},
        {"MH4U_QUEST_OVERLAY", "quest_overlay"},
        {"MH4U_TARGET_OVERLAY", "target_overlay"},
        {"MH4U_QUEST_OVERLAY_TEST", "quest_overlay_test"},
        {"MH4U_QUICK_ITEMS", "quick_items"},
        {"MH4U_BOW_AIM", "bow_aim"},
        {"MH4U_HUD_EDGES", "hud_edges"},
        {"MH4U_HUD_SIZE", "hud_size"},
        {"MH4U_DITHER", "dither"},
        {"MH4U_STEREO_3D", "stereo_3d"},
        {"MH4U_ANTIALIASING", "antialiasing"},
        {"MH4U_FOV", "fov"},
        {"MH4U_RENDER_FLAGS_SET", "render_flags_set"},
        {"MH4U_RENDER_FLAGS_CLEAR", "render_flags_clear"},
        {"MH4U_TRACE_LAYOUT", "trace_layout"},
        {"MH4U_NET_SYNC", "net_sync"},
        {"MH4U_NET_SYNC_SLACK", "net_sync_slack"},
        {"MH4U_BLOOM", "bloom"},
        {"MH4U_MOTION_BLUR", "motion_blur"},
        {"MH4U_DEPTH_OF_FIELD", "depth_of_field"},
        {"MH4U_RADIAL_BLUR", "radial_blur"},
        {"MH4U_HAZE", "haze"},
        {"MH4U_TRACE_FILTERS", "trace_filters"},
        {"MH4U_TRACE_STATE", "trace_state"},
        {"MH4U_QOL_HOLD_GATHER", "qol_hold_gather"},
        {"MH4U_GATHER_ALL", "gather_all"},
        {"MH4U_QOL_FLEX_CANCEL", "qol_flex_cancel"},
        {"MH4U_QOL_SHARPEN_CANCEL", "qol_sharpen_cancel"},
        {"MH4U_QOL_REWARDS_NO_LIMIT", "qol_rewards_no_limit"},
        {"MH4U_REWARDS_SEND_ALL", "rewards_send_all"},
        {"MH4U_DLC_FLAGS", "dlc_flags"},
        {"MH4U_SINGLE_SCREEN", "single_screen"},
        {"MH4U_EFFECTS", "effects"},
        {"MH4U_MONSTERS_ON_MAP", "monsters_on_map"},
        {"MH4U_DAMAGE_NUMBERS", "damage_numbers"}};
    for (const auto& [var, key] : env) {
        if (const char* value = std::getenv(var)) {
            Set(o, key, value);
        }
    }
    if (Gather::On()) log.push_back("gather everything in one press: on");
    return o;
}

/// The emulated screen refresh rate to use: refresh_rate when set; otherwise an fps above 60
/// (the game presents at most once per VBlank, so more frames need more VBlanks), else 0 (the
/// 3DS's 59.83 Hz).
float RefreshRate() {
    if (options.refresh_rate > 0) {
        return options.refresh_rate;
    }
    return options.fps_cap > 60.0f ? options.fps_cap : 0.0f;
}

GameAddr SVC_SLEEP_THREAD{0x0010d934};  // nn::svc::SleepThread(s64 ns), r0:r1 (the limiter's own sleep)
// The return address of the job workers' SleepThread(1 ms) between their looks for work (the loop of 0x00bfa7ec, which
// compares two threads' ids and sleeps when the caller is not the one that hands the work out)
GameAddr JOB_POLL_SLEEP_RET{0x00bfa898};

/// job_poll_us (guest_sleep.h): that sleep no longer than the option says while the cap is above 60
std::int64_t JobPollSleep(std::uint32_t return_address, std::int64_t ns) {
    const std::int64_t most = static_cast<std::int64_t>(options.job_poll_us) * 1000;
    if (return_address == JOB_POLL_SLEEP_RET && most > 0 && ns > most && (options.fps_cap > 60.0f || options.job_poll_all)) {
        return most;
    }
    return ns;
}
constexpr float NATIVE_REFRESH = 59.831f;     // the 3DS's LCD

#if __has_include("mh4n/pacing_trace.h")
/// The emulated VBlank: its next host time and period (the GSP publishes them); false while not known.
bool VBlankGrid(u64& next, u64& period) {
    next = mh4n::pacing::g_next_vblank_ns.load(std::memory_order_relaxed);
    period = mh4n::pacing::g_vblank_period_ns.load(std::memory_order_relaxed);
    return next != 0 && period != 0;
}
/// The GPU's time so far (the renderer's timestamps), 0 while not known.
u64 GpuTotalNs() {
    return mh4n::pacing::g_gpu_total_ns.load(std::memory_order_relaxed);
}
/// The VBlanks a frame takes now, for the app's buffer times (0: the frames are not on the VBlank's grid).
void PublishFrameVBlanks(int n) {
    mh4n::pacing::g_frame_vblanks.store(n, std::memory_order_relaxed);
}
#else
bool VBlankGrid(u64&, u64&) {
    return false;
}
u64 GpuTotalNs() {
    return 0;
}
void PublishFrameVBlanks(int) {}
#endif

u64 HostNs() {
    return static_cast<u64>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                                std::chrono::steady_clock::now().time_since_epoch())
                                .count());
}

/// Calls a game function with r0:r1, its registers left as they were (UpdateFrameTiming's own address as the return).
GameAddr CALL_GAME_RETURN{0x006442f8};  // the return address the game's functions are called with (updateFrameTiming)

void CallGame64(RCtx* ctx, u32 function, u64 arg) {
    u32 regs[16];
    std::copy(std::begin(ctx->r), std::end(ctx->r), regs);
    const u32 flags[4] = {ctx->fn, ctx->fz, ctx->fc, ctx->fv};
    const u32 expect_next = ctx->expect_next;
    ctx->expect_next = 0;
    ctx->r[0] = static_cast<u32>(arg);
    ctx->r[1] = static_cast<u32>(arg >> 32);
    ctx->r[14] = CALL_GAME_RETURN;
    rc_call(ctx, function);
    std::copy(std::begin(regs), std::end(regs), ctx->r);
    ctx->fn = flags[0];
    ctx->fz = flags[1];
    ctx->fc = flags[2];
    ctx->fv = flags[3];
    ctx->expect_next = expect_next;
}

u64 pace_start_ns = 0;     // when the last frame started, on the VBlank's grid when it waited for one (pace = vblank)

/// steady: the VBlanks a frame now takes (1: the cap's own rate). A frame's cost is the longer of its own time (start to
/// the limiter, without the wait for the VBlank) and the GPU's time a frame (pacing::g_gpu_total_ns, over the last 8: its
/// timestamps come a frame or two late, a few at once): a GPU-bound phone's game thread only waits. A step down when more
/// than 1 frame in 10 of the last 60 cost more than the current interval; a step up when 95 % of the last 120 would have
/// fit the faster one with 15 % to spare. The GPU's clock drops with its load, so at the slower rate its time a frame
/// grows and may never show the room it has at full clock: after 20 s at a slower step the faster one is tried anyway
/// (back at once if it does not hold, and the next try waits twice as long, up to about 3 minutes).
struct Steady {
    int step = 1;
    u64 work[120] = {};
    int count = 0, next = 0;
    int since_change = 0;
    u64 gpu_at[9] = {};  // g_gpu_total_ns at the last 9 notes
    int gpu_count = 0;
    int probe_after = 0;   // frames at a slower step before the faster one is tried (0: not set yet)
    bool probing = false;  // the step was lowered by a try, not by the costs
    void Reset() { step = 1, count = next = since_change = gpu_count = probe_after = 0, probing = false; }
    void Note(u64 ns, u64 gpu_total) {
        for (int i = 8; i > 0; --i) gpu_at[i] = gpu_at[i - 1];
        gpu_at[0] = gpu_total;
        gpu_count = std::min(gpu_count + 1, 9);
        if (gpu_count == 9 && gpu_at[8] != 0 && gpu_total >= gpu_at[8]) {
            ns = std::max(ns, (gpu_total - gpu_at[8]) / 8);
        }
        work[next] = ns;
        next = (next + 1) % 120;
        count = std::min(count + 1, 120);
        ++since_change;
    }
    int Update(u64 period, int base, int max_step) {
        if (since_change < 60) return step;
        const auto nth = [&](int last, double share) {
            u64 v[120];
            const int n = std::min(last, count);
            for (int i = 0; i < n; ++i) v[i] = work[(next - 1 - i + 120) % 120];
            std::sort(v, v + n);
            return v[std::min(n - 1, static_cast<int>(n * share))];
        };
        const u64 interval = static_cast<u64>(base * step) * period;
        const int per_second = static_cast<int>(1e9 / static_cast<double>(interval));
        if (step < max_step && nth(60, 0.90) > interval + period / 8) {
            // (a failed try doubles the wait for the next one; slower for the costs: the first wait)
            probe_after = probing ? std::min(probe_after * 2, 9 * 20 * per_second / 2) : 0;
            probing = false;
            ++step, since_change = 0;
        } else if (step > 1 && since_change >= 120 &&
                   nth(120, 0.95) * 100 < static_cast<u64>(base * (step - 1)) * period * 85) {
            --step, since_change = 0, probe_after = 0, probing = false;
        } else if (step > 1) {
            if (probe_after == 0) probe_after = 20 * per_second;
            if (since_change >= probe_after) {
                --step, since_change = 0, probing = true;
            }
        } else if (since_change >= 600) {
            probing = false;  // (held the faster rate a while: a try that worked)
        }
        return step;
    }
};
Steady steady;
u64 limiter_done_ns = 0;   // when the limiter last let a frame go (limiter_sleep)
u64 sleep_late_ns = 300000;  // how late the sleeps wake up, a slow average (the margin left to the limiter's spin)

/// sMain::updateFrameTiming(this): the frame limiter. Delta time is counted in 1/60 s
/// whatever the cap, and gameplay scales with it, so the cap is what limits the frame rate.
///
/// Pacing (pace = vblank, the app's default): a frame that is early starts on the next VBlank when that comes by a
/// quarter of a period after the start the cap asks for (one a VBlank, or one every n when the cap is 1/n of the
/// refresh rate), else at that start. The game hands its picture over
/// during the next frame and the GSP latches it at a VBlank, so frames that start on the VBlank reach the screen one each
/// VBlank; frames timed by the limiter's own clock drift against the VBlank, and where they cross it a VBlank gets two
/// pictures (one never shown) and the next none (the last one shown twice). A frame that is on time or late starts the
/// next at once: no wait at all, so a scene that cannot hold the rate loses nothing (waiting for the next VBlank there
/// put a Moto g06 at 3x on whole steps of vsyncs: 48.7 -> 65.8 ms a frame). The VBlank's times come from the GSP
/// (pacing::g_next_vblank_ns), not from the game's VBlank counter, which moves only once the game's interrupt thread has
/// run. The limiter then only measures the frame (its cap is set half again above the rate: it never waits itself).
/// Otherwise (pace = limiter, or a cap the VBlank does not divide) the limiter waits, and with limiter_sleep most of
/// its wait is a sleep to within a fraction of a millisecond instead of its spin on the clock.
void UpdateFrameTiming(RCtx* ctx, RFunc original) {
    PACE_MARK(kLimiterIn, 0);
    const u32 cap_addr = ctx->r[0] + SMAIN_CAP;
    const float cap = options.fps_cap > 0 ? options.fps_cap : ReadF32(ctx, cap_addr);
    u64 vb_next = 0, vb_period = 0;
    const bool grid = options.pace_vblank && VBlankGrid(vb_next, vb_period);
    const float refresh = grid ? static_cast<float>(1e9 / static_cast<double>(vb_period))
                               : RefreshRate() > 0 ? RefreshRate() : NATIVE_REFRESH;
    const int every = cap > 0 ? std::max(1, static_cast<int>(std::lround(refresh / cap))) : 1;
    const bool on_vblank = grid && cap > 0 && std::fabs(refresh / every - cap) <= 0.02f * cap;
    if (on_vblank) {
        WriteF32(ctx, cap_addr, cap * 1.5f);
        const s64 now = static_cast<s64>(HostNs()), p = static_cast<s64>(vb_period);
        s64 start = now;
        int frame_every = every;
        if (options.steady && pace_start_ns != 0) {
            steady.Note(static_cast<u64>(now - static_cast<s64>(pace_start_ns)), GpuTotalNs());
            frame_every = every * steady.Update(vb_period, every, std::max(1, static_cast<int>(refresh / 20.0f) / every));
        } else {
            steady.Reset();
        }
        PublishFrameVBlanks(frame_every);
        if (pace_start_ns != 0) {
            // the start the cap asks for; on time or late: now. Early: on the next VBlank if it comes by a quarter of a
            // period after that start (the frames fall back onto the VBlank's grid whenever they have the slack), else
            // at that start (the cap's own cadence, off the grid for now)
            const s64 wanted = static_cast<s64>(pace_start_ns) + frame_every * p;
            if (now + 100000 < wanted) {
                // (the first VBlank after now and not more than a quarter of a period before that start: with a cap of
                // 1/n of the rate, one n VBlanks on)
                const s64 d = std::max(now + 100000, wanted - p / 4) - static_cast<s64>(vb_next);
                const s64 k = d >= 0 ? (d + p - 1) / p : -((-d) / p);
                const s64 vblank = static_cast<s64>(vb_next) + k * p;
                start = vblank <= wanted + p / 4 ? vblank : wanted;
                CallGame64(ctx, SVC_SLEEP_THREAD, static_cast<u64>(start - now + (start == vblank ? 150000 : 0)));
                PACE_MARK(kSleep, static_cast<u32>((start - now) / 1000));
            }
        }
        pace_start_ns = static_cast<u64>(start);
    } else {
        PublishFrameVBlanks(0);
        if (options.fps_cap > 0) {
            WriteF32(ctx, cap_addr, options.fps_cap);
        }
        if (options.limiter_sleep && cap > 0 && limiter_done_ns != 0) {
            const u64 period = static_cast<u64>(1e9 / cap);
            const u64 margin = std::clamp<u64>(sleep_late_ns + 100000, 200000, 2000000);
            const u64 start = HostNs(), target = limiter_done_ns + period;
            if (start + margin + 500000 < target) {
                const u64 want = target - margin - start;
                CallGame64(ctx, SVC_SLEEP_THREAD, want);
                const u64 slept = HostNs() - start;
                const u64 late = slept > want ? slept - want : 0;
                sleep_late_ns = (sleep_late_ns * 15 + std::min<u64>(late, 3000000)) / 16;
                PACE_MARK(kSleep, static_cast<u32>(want / 1000));
            }
        }
    }
    original(ctx);
    limiter_done_ns = HostNs();
    PACE_MARK(kLimiterOut, 0);
}

/// sMhMain::frame(this): one iteration of the main loop.
void WideTransfer(RCtx* ctx);
void UpdateQuestOverlay(RCtx* ctx);
void UpdateGameState(RCtx* ctx);
void ItemBarStep(RCtx* ctx);
void TraceFilters();
void EffectsApply(RCtx* ctx);
bool GameFunctionsKnown();  // (EffectsApply's check: the game's vtables hold the functions the port's addresses name)
bool QolRewardsHold(RCtx* ctx, u32* screen, u32* left, u32* part);  // (jM5557's comforts, below)
void QolRewardsKeep(RCtx* ctx, u32 screen, u32 left, u32 part);
void QolRewardsSendAll(RCtx* ctx);  // (Send to Item Box sends every reward, below)
void DlcFlagsStep(RCtx* ctx);       // (the installed DLC in every save, below)
void SupplyBoxStep(RCtx* ctx);      // (the supply box without the wait between items, below)
u32 WideRows();                     // (wide_render's width of the top screen, or 0: below)
u32 EdgeRows();                     // (the width the HUD's sides go to: below)

std::atomic<int> test_stall_ms{0};  // (tests: test_stall, the runner's --set)

void Frame(RCtx* ctx, RFunc original) {
    PACE_MARK(kFrameStart, static_cast<u32>(frames));
    PACE_GAME_FRAME(static_cast<u32>(frames));
    if (relayout_for_overlay) {
        // The renderer works the screen layout out when the window changes. Android does that
        // as the surface appears, before the game starts and Install() reads the touch
        // overlay and widescreen options, so they would not take effect until the next resize
        // (seen on the device). Work the layout out again on the first frame, renderer up.
        relayout_for_overlay = false;
        P().RefreshScreenLayoutFor(relayout_portrait);
    }
    if (frames == 0 && RefreshRate() > 0) {
        // the game presents at most once per VBlank: more VBlanks allow more than 60 fps
        P().SetRefreshRate(RefreshRate());
    }
    const u32 clear = options.render_clear | (options.dither ? 0 : RENDER_DITHER) |
                      (options.stereo_3d ? 0 : RENDER_STEREO) | (options.antialiasing ? 0 : RENDER_ANTIALIASING);
    if (options.render_set || clear) {
        // the game reads these bits every frame (the community's quality cheats write the same
        // word); without the dither bits it draws no dither pattern, which an upscaled picture
        // shows as a screen-door grid; without the stereo bit it draws the top screen once (one
        // eye) instead of twice, as the community's "3D off" cheat does
        if (const u32 r = rd32(ctx, SLTRENDER_INSTANCE)) {
            const u32 flags = rd32(ctx, r + SLTRENDER_RENDER_FLAGS);
            wr32(ctx, r + SLTRENDER_RENDER_FLAGS, (flags & ~clear) | options.render_set);
        }
    }
    WideTransfer(ctx);
    EffectsApply(ctx);
    Gather::Before(ctx);  // (gather everything in one press: gather.cpp)
    if (const std::string line = Keyboard::Frame(ctx); !line.empty()) LogInfo("{}", line);  // (the phone's keyboard)
    // (single-screen mode calls two of the game's functions: never with the addresses of another version; in a wider
    // picture its menus are cut to the console's 400 pixels, MH4N_ONESCREEN_NO_CUT=1 shows them as 1.0 did, for A/B)
    static const bool onescreen_no_cut = std::getenv("MH4N_ONESCREEN_NO_CUT") != nullptr;
    if (const std::string line = OneScreen::Frame(ctx, options.single_screen && GameFunctionsKnown(),
                                                  WideRows() > TOP_ROWS && !onescreen_no_cut);
        !line.empty())
        LogInfo("{}", line);
    u32 rewards = 0, rewards_left = 0, rewards_part = 0;
    const bool rewards_held = QolRewardsHold(ctx, &rewards, &rewards_left, &rewards_part);
    DlcFlagsStep(ctx);
    SupplyBoxStep(ctx);
    if (test_stall_ms > 0) {  // (the runner's --set, for tests: this frame stalls that long, once)
        const int ms = test_stall_ms.exchange(0);
        LogInfo("test stall: {} ms", ms);
        std::this_thread::sleep_for(std::chrono::milliseconds(ms));
    }
    P().NetSyncFrame();  // (net_sync: may wait for a port console in the room that stalled)
    original(ctx);
    if (rewards_held) {
        QolRewardsKeep(ctx, rewards, rewards_left, rewards_part);
    }
    QolRewardsSendAll(ctx);
    Gather::After(ctx);
    ++frames;
    UpdateQuestOverlay(ctx);
    UpdateGameState(ctx);
    ItemBarStep(ctx);
    HuntAids::Frame(ctx);  // (monsters on the map, damage numbers: hunt_aids.cpp)
#ifndef __ANDROID__
    Presence::Frame(ctx);  // (where the player is, for the PC app's Discord Rich Presence: presence.cpp)
#endif
    WeaponTree::Frame(ctx);  // (the Smithy's weapon tree: weapon_tree.cpp)
    if (options.trace_filters) {
        TraceFilters();
    }
    if (options.trace_every == 0 || frames % options.trace_every != 0) {
        return;
    }
    const u32 main = rd32(ctx, SMAIN_INSTANCE);
    const u32 render = rd32(ctx, SLTRENDER_INSTANCE);
    if (main == 0 || render == 0) {
        return;
    }
    LogInfo("frame {}: delta {:.3f} fps {:.2f} rate {:.1f} cap {:.1f} vblanks {}/{} "
            "submitted {} display skip {}/{} render flags {:08X}",
            frames, ReadF32(ctx, main + SMAIN_DELTA), ReadF32(ctx, main + SMAIN_FPS),
            ReadF32(ctx, main + SMAIN_RATE), ReadF32(ctx, main + SMAIN_CAP), rd32(ctx, VBLANK_TOP),
            rd32(ctx, VBLANK_BOTTOM), rd32(ctx, FRAMES_SUBMITTED),
            rd32(ctx, render + SLTRENDER_DISPLAY_SKIP),
            rd32(ctx, render + SLTRENDER_DISPLAY_SKIP + 4),
            rd32(ctx, render + SLTRENDER_RENDER_FLAGS));
}

/// Whether `camera` is shown on the bottom screen (only top-screen views get widened).
bool OnBottomScreen(RCtx* ctx, u32 camera) {
    const u32 scamera = rd32(ctx, SCAMERA_INSTANCE);
    if (scamera == 0) {
        return false;
    }
    for (u32 i = 0; i < 8; ++i) {
        const u32 vp = scamera + SCAMERA_VIEWPORTS + i * VIEWPORT_SIZE;
        if (rd32(ctx, vp + VIEWPORT_CAMERA) == camera && rd8(ctx, vp + VIEWPORT_DISPLAY) == 1) {
            return true;
        }
    }
    return false;
}

/// The cameras' getProjMatrix(): returns the projection by value (result pointer in r0,
/// the camera in r1). Widescreen: divide m00 so the view gets wider by target/native
/// (Hor+); culling and stereo are derived from this matrix, so they follow. The frontend
/// shows the top screen stretched to the same aspect ratio (Azahar's aspect setting). An
/// aspect ratio narrower than the 3DS's (16:10, 4:3) narrows the view the same way, so that
/// the picture squeezed to that shape keeps its proportions.
u32 WideRows();

void GetProjMatrix(RCtx* ctx, RFunc original) {
    const u32 out = ctx->r[0];
    const u32 camera = ctx->r[1];
    original(ctx);
    // with wide_render the game's own aspect is already W/240; what is left (a target wider
    // than the widest render target, or narrower than the 3DS's) is done here and the frontend
    // stretches or squeezes the picture to it
    const float rendered = WideRows() ? WideRows() / static_cast<float>(LCD_COLUMNS) : NATIVE_ASPECT;
    if (options.widescreen > 0.0f && std::fabs(options.widescreen - rendered) > 0.001f &&
        !OnBottomScreen(ctx, camera)) {
        WriteF32(ctx, out, ReadF32(ctx, out) * rendered / options.widescreen);
    }
    // fov: the vertical angle times the factor, as the MHGU port's camera_fovy (the horizontal one
    // follows through the aspect). A perspective matrix only (m33 0; m11 = cot(fovy / 2)), on the
    // top screen; m00 and m11 scaled alike, so the aspect and an off-centre frustum stay as they are
    if (options.fov != 1.0f && !OnBottomScreen(ctx, camera) && ReadF32(ctx, out + 60) == 0.0f) {
        const float m11 = ReadF32(ctx, out + 20);
        if (m11 > 0.0f) {
            const float fovy = 2.0f * std::atan(1.0f / m11);
            const float wanted = std::clamp(fovy * options.fov, 0.05f, 3.0f);
            const float k = std::tan(fovy * 0.5f) / std::tan(wanted * 0.5f);
            WriteF32(ctx, out, ReadF32(ctx, out) * k);
            WriteF32(ctx, out + 20, m11 * k);
        }
    }
    if (HuntAids::DamageNumbersOn() && !OnBottomScreen(ctx, camera)) {
        HuntAids::Projection(ctx, camera, out);  // (where the damage numbers go: hunt_aids.cpp)
    }
}

// ── True widescreen (wide_render, experimental): the top screen is rendered W pixels wide
// instead of 400 (docs/research/widescreen.md, "What has to grow"). The aspect ratio,
// projection, culling, GPU viewport and display transfer all follow from the sizes below.

/// W: the widescreen width rounded to whole 8-pixel tiles, or 0 when off. The scene target is
/// a texture with a power-of-two number of rows: 512 up to W = 512, then 1024 (twice the VRAM,
/// which the game has room for). PICA framebuffers have at most 1024 rows, so that is the limit;
/// a wider aspect ratio would get the rest from the projection (anamorphic).
constexpr u32 MAX_WIDE_ROWS = 1024;
u32 WideRows() {
    if (!options.wide_render || options.widescreen <= NATIVE_ASPECT) {
        return 0;
    }
    const u32 rows = static_cast<u32>(std::lround(LCD_COLUMNS * options.widescreen / 8.0f)) * 8;
    return std::min(rows, MAX_WIDE_ROWS);
}

/// The width the hunting HUD's sides go to (hud_edges), in the wide picture's pixels, or 0 (where the game puts them):
/// the picture's edges, or nearer when the frontend shows only its middle (SetShownWidth) or the HUD anchor
/// (hud_anchor) says so; never inside the console's 400.
u32 EdgeRows() {
    const u32 rows = options.hud_edges ? WideRows() : 0u;
    if (rows == 0) {
        return 0;
    }
    float limit = static_cast<float>(rows);
    const float shown = shown_width.load(std::memory_order_relaxed);
    if (shown > 0.0f && shown < 1.0f) {
        limit = std::min(limit, rows * shown);
    }
    if (options.hud_anchor > 0.0f) {
        limit = std::min(limit, LCD_COLUMNS * options.hud_anchor);
    }
    return std::max<u32>(TOP_ROWS, static_cast<u32>(std::lround(limit)));
}

/// nDraw::Scene::Scene(this, params): params {columns, rows, ...}; the main scene target.
void SceneCtor(RCtx* ctx, RFunc original) {
    const u32 rows = WideRows();
    const u32 params = ctx->r[1];
    if (rows && rd32(ctx, params) == LCD_COLUMNS && rd32(ctx, params + 4) == TOP_ROWS) {
        wr32(ctx, params + 4, rows);
        LogInfo("wide render: scene target {}x{}", rows, LCD_COLUMNS);
    }
    original(ctx);
}

/// nDraw::DisplayBuffer::init(this, columns, rows, format, ...): the top screen's buffers;
/// Azahar's LCD then has to show that many rows.
void DisplayBufferInit(RCtx* ctx, RFunc original) {
    const u32 rows = WideRows();
    if (rows && ctx->r[1] == LCD_COLUMNS && ctx->r[2] == TOP_ROWS) {
        ctx->r[2] = rows;
        P().SetTopScreenRows(rows);
    }
    original(ctx);
}

/// The rows each viewport with a region of its owner's was last given here, so that the region
/// is moved once and not again on every call.
struct OwnerRegion {
    u32 viewport, y0, y1;
};
std::vector<OwnerRegion> owner_regions;

/// sCamera::Viewport::updateRegion(this): top-screen viewports drawn into the scene target.
/// The regions updateRegion computes from the 400 rows (modes 0 and 2..9, every call) are
/// scaled to the wider target. A region its owner set (mode 1, >= 10), such as the weapon
/// preview at the smithy, stays as it is between calls; it frames a 3D view inside a HUD box,
/// and the HUD is centred in the wider picture, so it moves by half the extra rows, once (a
/// region over the whole 400 rows is widened instead).
void UpdateRegion(RCtx* ctx, RFunc original) {
    const u32 viewport = ctx->r[0];
    original(ctx);
    const u32 rows = WideRows();
    if (!rows || rd8(ctx, viewport + VIEWPORT_DISPLAY) != 0 ||
        rd32(ctx, viewport + VIEWPORT_SCENE_TEXTURE) != 0) {
        return;
    }
    const u32 render = rd32(ctx, SLTRENDER_INSTANCE);
    if (render == 0 || rd32(ctx, render + SLTRENDER_SCENE) == 0) {
        return;
    }
    const u8 mode = rd8(ctx, viewport + VIEWPORT_MODE);
    if (mode == 0 || (mode >= 2 && mode <= 9)) {
        for (const u32 field : {VIEWPORT_Y0, VIEWPORT_Y1}) {
            const u32 y = rd32(ctx, viewport + field);
            if (y <= TOP_ROWS) {
                wr32(ctx, viewport + field, y * rows / TOP_ROWS);
            }
        }
        return;
    }
    if (mode == 0xa) {
        return; // setupDraw puts its own rectangle in (a tunable makes it W rows)
    }
    const u32 y0 = rd32(ctx, viewport + VIEWPORT_Y0);
    const u32 y1 = rd32(ctx, viewport + VIEWPORT_Y1);
    auto it = std::find_if(owner_regions.begin(), owner_regions.end(),
                           [viewport](const OwnerRegion& r) { return r.viewport == viewport; });
    if (it != owner_regions.end() && it->y0 == y0 && it->y1 == y1) {
        return; // moved already
    }
    if (y0 > y1 || y1 > TOP_ROWS) {
        return; // not a region of the native 400 rows
    }
    const bool whole = y0 == 0 && y1 == TOP_ROWS;
    const u32 shift = (rows - TOP_ROWS) / 2;
    const u32 new_y0 = whole ? 0 : y0 + shift;
    const u32 new_y1 = whole ? rows : y1 + shift;
    wr32(ctx, viewport + VIEWPORT_Y0, new_y0);
    wr32(ctx, viewport + VIEWPORT_Y1, new_y1);
    if (it == owner_regions.end()) {
        owner_regions.push_back({viewport, new_y0, new_y1});
    } else {
        it->y0 = new_y0;
        it->y1 = new_y1;
    }
}

/// The display transfer copies the top screen from row `512 - 400` of the composited target
/// (the GPU draws from the bottom up, so the image ends at the last row). With W rows, the
/// image starts at `height - W`; the sLtRender constructor writes 112, so set it every frame.
/// The bottom screen is drawn into the same target afterwards, in the region (0, 80)-(240, 400)
/// (viewport 7), and copied from row `height - 400`: still 112 while the target has 512 rows,
/// but 624 once a W over 512 makes it 1024 rows tall.
void WideTransfer(RCtx* ctx) {
    const u32 rows = WideRows();
    const u32 render = rows ? rd32(ctx, SLTRENDER_INSTANCE) : 0;
    const u32 scene = render ? rd32(ctx, render + SLTRENDER_SCENE) : 0;
    const u32 target = scene ? rd32(ctx, scene + SCENE_TARGET) : 0;
    const u32 textures = target ? rd32(ctx, target + TARGET_TEXTURES) : 0;
    const u32 texture = textures ? rd32(ctx, textures) : 0;
    if (texture == 0) {
        return;
    }
    const u32 height = (rd32(ctx, texture + TEXTURE_SIZE) >> 16) & 0x7FFF;
    if (height >= rows && rd32(ctx, render + SLTRENDER_TOP_TRANSFER_Y) != height - rows) {
        wr32(ctx, render + SLTRENDER_TOP_TRANSFER_Y, height - rows);
        LogInfo("wide render: top screen transferred from row {} of {}", height - rows, height);
    }
    if (height >= TOP_ROWS && rd32(ctx, render + SLTRENDER_BOTTOM_TRANSFER_Y) != height - TOP_ROWS) {
        wr32(ctx, render + SLTRENDER_BOTTOM_TRANSFER_Y, height - TOP_ROWS);
        LogInfo("wide render: bottom screen transferred from row {} of {}", height - TOP_ROWS,
                height);
    }
}

// ── The HUD in wide render (docs/research/widescreen.md, "2D HUD"). The rLayout HUD keeps
// its 400-pixel layout space, centred in the wider picture. Each layout object's translation
// goes to the GPU as a shader constant written by 0x00ae65a4; the objects that make up the
// sides of the hunting HUD get theirs moved by half the extra width, out to the edges. They
// are told apart by the hash at the start of each object (its name's, it seems: the same
// objects have the same hashes in every run). Layout x grows to the left: pixel = 200 - x.
constexpr u32 CDRAW_OBJECT_CONSTANTS = 0x83c;  // cDraw: where 0x00ae65a4 put (x, y, z, 1), or 0
constexpr u32 CDRAW_SCREEN = 0x1bc;             // cDraw: bits 1-5, the screen being drawn (0 top)
constexpr u32 LAYOUT_TOUCH_SCREEN = 7;          //   (7 the touch screen's: viewport 7)
//
// The parts of the hunting HUD, which the player can move (the app's layout editor: hud_<key> in mh4u.ini) and which
// keep to their side of a wider picture (hud_edges). Each is a group of layout objects, by hash, and the box its art
// takes on the 400x240 screen where the game puts it: measured on the runner's screenshots (USA v1.3.0, the
// single-screen mod's target camera too) by drawing each object off the screen for a frame and taking the pixels that
// changed. The other top-screen objects of a hunt are the markers over the world (the A prompt, the arrows), the
// windows (a talk, the quest's start) and objects that drew nothing in the runs.
//   clock    the quest's clock: 2E7FA61D
//   bars     health (its fill, 8293D551) and stamina (the frame of both, D07F4AA2)
//   sharpness  the weapon's sharpness (BD56507D), a bow's gauge in its place (FF5A1702), and two objects drawn
//            beside them that showed nothing (B2DA1296, 138BE89E, a bow's)
//   party    the name plates: the hunter 8AC1CCC4, the Palico FDC6FC52, a second hunter and their Palico in local
//            play (64CFADE8, 13C89D7E), and four rows that were empty with two players (4639C2C3, 60497133,
//            174E41A5, 892AD406: a larger party's); the box is the first row's
//   map      the area's map at the top screen's right (not in the Arena; 1.0.2: the whole map of the hunting ground,
//            which the game draws there when the player's touch panels have no Map, below): an object per area of each map, named
//            ui<map>a<area>_l_<layer> (the area itself was ui293a00_l_area_2, 65DD1792, on an expedition, with its
//            numbers ui293a00_l_suuji, DA514713; the names are in the code image, MapObjectHashes below); the box is
//            the area's on that expedition, a little larger. Its icons are layout ui250's (MapIconHashes: the hunters
//            and Palicoes, the monsters, the traps, the call circles), drawn on the top screen's map on an expedition
//            (A82B82DA ui250_l_icon_004 is this hunter's arrow); they go with the part, but say nothing of whether it
//            is drawn: a quest that shows no map on the top screen draws them there too. Before, the area moved alone:
//            moved in the layout editor, the map left the hunter's arrow, the monsters and the ivy (ui293a06_l_tsuta)
//            behind (4u-native #65, an expedition). 4273292C, once in this part, is ui222_point, the expedition's
//            points log at the left: it stays where the game puts it
//   target   the target camera on the top screen (the single-screen mod's, 42A3E03D)
//   items    the item bar: the item selection (1833E2C8), its name (3C598C15), the selected item's count (D329C787,
//            drawn while the item has one: found on the phone with trace_layout, the box from the screenshots) and,
//            with a bow or a bowgun, the coating or the ammo above it (18AFCC8C)
// A part's box is the union of the boxes of its objects drawn in the last frames (the first of each part when none is).
// The names behind the hashes are in the layouts (romfs <language>\lyt\quest\ui202, ui203, ui205, ui601: each object's
// record starts with its name's hash and a pointer to the name): ui202 is the left block (ui202_time the clock,
// ui202_tairyoku and ui202_stamina the bars, ui202_kireaji the sharpness, ui202_tati 'B2DA1296' the long sword's gauge,
// ui202_aucher00 and ui202_a_bin the bow's), ui203 the name plates, ui205 the item bar (ui205_archer_base 18AFCC8C the
// bow's coating). The other weapons' gauges of ui202, all drawn below or beside the sharpness (the layout puts their
// panes 34 to 107 pixels from the left, 21 to 39 down), and the bowgun's ammo above the item bar (ui205_bowgun_base, in
// the bow's place) were left where the game puts them in its 400 pixels while the rest went to the edges: a Charge
// Blade's phials 68 pixels right of the sharpness they belong under (Discord, an Oppo Reno 4 with "HUD at the screen's
// edges"). They go with their part now (after the measured ones, so HUD_MAP_AREA stays). Not moved: ui202_max
// (7D586A04: panes at 377 pixels in the layout, on the bars' rows; never seen drawn).
constexpr int HUD_CLOCK = 0, HUD_BARS = 1, HUD_SHARPNESS = 2, HUD_PARTY = 3, HUD_MAP = 4, HUD_TARGET = 5, HUD_ITEMS = 6;
// -1 the left side, 1 the right (hud_edges), 0 where the game puts it in its 400 pixels: the map and the target camera,
// as before they were parts (at the right edge they would be under the touch controls' right thumb)
constexpr int HUD_SIDE[HUD_PART_COUNT] = {-1, -1, -1, -1, 0, 0, 1};
struct HudObject {
    u32 hash;
    int part;
    float x0, y0, x1, y1;  // its art at the game's place, 400x240 pixels (0: not known, it adds nothing to the box)
};
constexpr HudObject HUD_OBJECTS[] = {
    {0x2E7FA61D, HUD_CLOCK, 2, 1, 43, 42},
    {0xD07F4AA2, HUD_BARS, 44, 1, 277, 14},
    {0x8293D551, HUD_BARS, 44, 4, 277, 8},
    {0xBD56507D, HUD_SHARPNESS, 46, 15, 91, 27},
    {0xFF5A1702, HUD_SHARPNESS, 50, 17, 87, 30},
    {0xB2DA1296, HUD_SHARPNESS, 0, 0, 0, 0},
    {0x138BE89E, HUD_SHARPNESS, 0, 0, 0, 0},
    {0x8AC1CCC4, HUD_PARTY, 3, 46, 89, 57},
    {0xFDC6FC52, HUD_PARTY, 0, 0, 0, 0},
    {0x64CFADE8, HUD_PARTY, 0, 0, 0, 0},
    {0x13C89D7E, HUD_PARTY, 0, 0, 0, 0},
    {0x4639C2C3, HUD_PARTY, 0, 0, 0, 0},
    {0x60497133, HUD_PARTY, 0, 0, 0, 0},
    {0x174E41A5, HUD_PARTY, 0, 0, 0, 0},
    {0x892AD406, HUD_PARTY, 0, 0, 0, 0},
    {0, HUD_MAP, 300, 44, 366, 120},  // (the area objects: MapObjectHashes)
    {0x42A3E03D, HUD_TARGET, 361, 13, 388, 38},
    {0x1833E2C8, HUD_ITEMS, 296, 193, 347, 224},
    {0x3C598C15, HUD_ITEMS, 273, 223, 377, 238},
    {0x18AFCC8C, HUD_ITEMS, 269, 179, 389, 192},
    {0xD329C787, HUD_ITEMS, 331, 210, 351, 228},  // (the selected item's count, drawn while it has one)
    // (from the layouts, above: the other weapons' gauges at the sharpness, the Frenzy at the bars, a bowgun's ammo)
    {0x8D5C9685, HUD_BARS, 0, 0, 0, 0},       // ui202_virus (the Frenzy virus, at the bars' left end)
    {0x74EDBE16, HUD_SHARPNESS, 0, 0, 0, 0},  // ui202_kireaji_down (the sharpness going down)
    {0x836F2760, HUD_SHARPNESS, 0, 0, 0, 0},  // ui202_mushi (the insect glaive's extracts)
    {0x33733FB2, HUD_SHARPNESS, 0, 0, 0, 0},  // ui202_slash_axe (the switch axe's gauge)
    {0x7F2F0061, HUD_SHARPNESS, 0, 0, 0, 0},  // ui202_souken (the dual blades' demon gauge)
    {0xED4909B6, HUD_SHARPNESS, 0, 0, 0, 0},  // ui202_bowgun00 (a bowgun's loaded ammo)
    {0x9A4E3920, HUD_SHARPNESS, 0, 0, 0, 0},  // ui202_bowgun01
    {0x363B1363, HUD_SHARPNESS, 0, 0, 0, 0},  // ui202_hue (the hunting horn's notes)
    {0x60E2CD34, HUD_SHARPNESS, 0, 0, 0, 0},  // ui202_gunlance (its shells)
    {0xAF07386B, HUD_SHARPNESS, 0, 0, 0, 0},  // ui202_guard_axe (the charge blade's phials and shield)
    {0x506257B6, HUD_SHARPNESS, 0, 0, 0, 0},  // ui202_reload (a bowgun's reload)
    {0x4C5C38E3, HUD_SHARPNESS, 0, 0, 0, 0},  // ui202_tamakazu30
    {0xFBC91CF3, HUD_SHARPNESS, 0, 0, 0, 0},  // ui202_b_tama (a bowgun's ammo)
    {0x81F165C8, HUD_SHARPNESS, 0, 0, 0, 0},  // ui202_panel_bin
    {0xFFC7E011, HUD_SHARPNESS, 0, 0, 0, 0},  // ui202_panel_tama
    {0x68DBFF2A, HUD_ITEMS, 269, 179, 389, 192},  // ui205_bowgun_base (a bowgun's ammo above the item bar)
    // (1.0.2) the whole map of a hunting ground: drawn on the top screen by the game when the player's touch panels have
    // no Map (and by single-screen code mods), ui<map>_l_area and ui<map>_l_map (WholeMapHashes below); up to 1.0.1.1 it
    // was in no part, so the part moved the hunter's arrow and left this map behind (4u-native #72, #75, #76). The box:
    // the 128x128 map of every whole map's layout (ui251 .. ui300: m01_map0 to m21_map, each ui<map>_l_map 0,0 - 128,128)
    // at the game's base for the map, -272, -16 (as the area map's), checked with hud_probe on the Ancestral Steppe
    // (B4A50FA3 ui251_l_area, AB99C880 ui251_l_map)
    {0, HUD_MAP, 272, 16, 399, 143},
};
constexpr int HUD_OBJECT_COUNT = static_cast<int>(std::size(HUD_OBJECTS));
constexpr int HUD_MAP_AREA = 15;  // (HUD_OBJECTS' index of the area objects)
constexpr int HUD_MAP_WHOLE = HUD_OBJECT_COUNT - 1;  // (and of the whole map's)
static_assert(HUD_OBJECTS[HUD_MAP_AREA].hash == 0 && HUD_OBJECTS[HUD_MAP_AREA].part == HUD_MAP);
static_assert(HUD_OBJECTS[HUD_MAP_WHOLE].hash == 0 && HUD_OBJECTS[HUD_MAP_WHOLE].part == HUD_MAP);

// (1.0.2) The HUD's size (hud_size, and each part's own: hud_<part>'s third number): a part is drawn smaller or larger
// toward its corner of the 400x240 screen, at the game's place (after Heavenfall's smaller HUD, core/interface/hud: the
// clock, the bars, the sharpness and the names at the top left, the item bar at the bottom right, the map and the target
// camera at the top right). The anchor moves with the part (hud_edges, the player's offset). The scale goes into the
// projection of the object's copy of the pass's constants (OneScreen::ScaleObject, as the single-screen menus'), so what
// the game's code places inside the part (the map's icons, a weapon's gauge, the counts) follows with no patch.
constexpr float HUD_ANCHOR[HUD_PART_COUNT][2] = {{0, 0}, {0, 0}, {0, 0}, {0, 0}, {400, 0}, {400, 0}, {400, 240}};
// The game's other HUD in a quest, with hud_size alone, each toward its own anchor (their layouts' boxes, USA v1.3.0,
// eng/data/core_quest.arc and core_common.arc): the grab, fishing and mounting bars (ui204: bottom middle; its Frenzy at
// the names, top left), the "Quest Complete" stamp (ui207: the middle), the yes / no windows (ui220, ui221: the middle),
// an expedition's points (ui222: bottom left), the talk windows (ui005: bottom left). Not the bowgun's scope (ui200,
// ui201: the whole screen), the markers over the world, nor a menu (the item pouch, the supply box, the rewards).
struct HudGroup {
    const char* name;
    float x, y;
};
constexpr HudGroup HUD_GROUPS[] = {
    {"ui204_hold", 200, 240}, {"ui204_fish", 200, 240}, {"ui204_nori", 200, 240}, {"ui204_virus", 0, 0},
    {"ui207_hanko", 200, 120},
    {"ui220_listwaku00", 200, 120}, {"ui220_mozi00", 200, 120}, {"ui220_yn_cursor", 200, 120}, {"ui220_mozi01", 200, 120},
    {"ui221_listwaku00", 200, 120}, {"ui221_mozi00", 200, 120}, {"ui221_yn_cursor", 200, 120}, {"ui221_mozi01", 200, 120},
    {"ui222_point", 0, 240},
    {"ui005_kaiwa00", 0, 240}, {"ui005_kaiwa01", 0, 240}, {"ui005_kaiwa02", 0, 240}, {"ui005_kaiwa03", 0, 240},
    {"ui005_kaiwa04", 0, 240}, {"ui005_chat", 0, 240},
};

/// The layout's name hash: the CRC-32 of the name without its final inversion (makeNameKey 0x005ed628).
u32 LayoutNameHash(std::string_view name) {
    u32 crc = 0xFFFFFFFF;
    for (const char c : name) {
        crc ^= static_cast<u8>(c);
        for (int b = 0; b < 8; ++b) {
            crc = crc & 1 ? (crc >> 1) ^ 0xEDB88320 : crc >> 1;
        }
    }
    return crc;
}

/// The hashes of every area map's objects (sorted): ui<270-302>a<00-12>_l_ and the layers the code image names (area,
/// area_1 .. area_6, icon, map1, map2, yaji, koware, suuji) and tsuta (the ivy), and the areas' objects named without
/// the _l_ (koware, rajyan); the names that don't exist cost nothing. (The maps' layouts, eng/data/*_map.arc of USA
/// v1.3.0: every root object of an area's layout, ui<map>a<area>, is one of these, up to ui302's.)
const std::vector<u32>& MapObjectHashes() {
    static const std::vector<u32> hashes = [] {
        std::vector<u32> v;
        static constexpr const char* layers[] = {"area", "area_1", "area_2", "area_3", "area_4", "area_5", "area_6",
                                                 "icon", "map1", "map2", "yaji", "koware", "suuji", "tsuta"};
        static constexpr const char* bare[] = {"koware", "rajyan"};
        for (int map = 270; map <= 302; ++map) {
            for (int area = 0; area <= 12; ++area) {
                for (const char* layer : layers) {
                    v.push_back(LayoutNameHash(fmt::format("ui{}a{:02}_l_{}", map, area, layer)));
                }
                for (const char* layer : bare) {
                    v.push_back(LayoutNameHash(fmt::format("ui{}a{:02}_{}", map, area, layer)));
                }
            }
        }
        std::sort(v.begin(), v.end());
        return v;
    }();
    return hashes;
}

/// The hashes of the whole maps' objects (sorted): ui<250-302>_l_area, _l_map, _l_map01, _l_map02, the root groups of
/// each hunting ground's map (eng/data/m<NN>_map*.arc of USA v1.3.0: m01_map0 ui251 ... m13_map ui300, m20_map ui272;
/// m06, m14 and m21 with _l_map01 and _l_map02); the names that don't exist cost nothing. With MapObjectHashes, every
/// root group of the quests' map layouts (the towns' v*_map.arc hold menus, not maps).
const std::vector<u32>& WholeMapHashes() {
    static const std::vector<u32> hashes = [] {
        std::vector<u32> v;
        for (int map = 250; map <= 302; ++map) {
            for (const char* layer : {"area", "map", "map01", "map02"}) {
                v.push_back(LayoutNameHash(fmt::format("ui{}_l_{}", map, layer)));
            }
        }
        std::sort(v.begin(), v.end());
        return v;
    }();
    return hashes;
}

/// The hashes of the area map's icons (sorted): layout ui250's ui250_l_icon_000 .. 017 (the traps, this hunter's arrow
/// at 004, the other hunters and the Palicoes, the monsters) and ui250_sign_1 .. 4 (the call circles).
const std::vector<u32>& MapIconHashes() {
    static const std::vector<u32> hashes = [] {
        std::vector<u32> v;
        for (int i = 0; i <= 17; ++i) {
            v.push_back(LayoutNameHash(fmt::format("ui250_l_icon_{:03}", i)));
        }
        for (int i = 1; i <= 4; ++i) {
            v.push_back(LayoutNameHash(fmt::format("ui250_sign_{}", i)));
        }
        std::sort(v.begin(), v.end());
        return v;
    }();
    return hashes;
}

#ifndef __ANDROID__
// The area map's layout last drawn (ui<n>, MapObjectHashes' n), for the PC app's Discord Rich Presence: its map. A hash
// is looked up only when it is one of the map's (one of a few objects a frame)
std::atomic<int> map_layout_seen{-1};
void NoteMapLayout(u32 hash) {
    static const std::vector<std::pair<u32, int>> layouts = [] {
        std::vector<std::pair<u32, int>> v;
        static constexpr const char* layers[] = {"area", "area_1", "area_2", "area_3", "area_4", "area_5", "area_6",
                                                 "icon", "map1", "map2", "yaji", "koware", "suuji", "tsuta"};
        for (int map = 270; map <= 302; ++map)
            for (int area = 0; area <= 12; ++area)
                for (const char* layer : layers) v.emplace_back(LayoutNameHash(fmt::format("ui{}a{:02}_l_{}", map, area, layer)), map);
        std::sort(v.begin(), v.end());
        return v;
    }();
    const auto it = std::lower_bound(layouts.begin(), layouts.end(), std::make_pair(hash, 0));
    if (it != layouts.end() && it->first == hash) map_layout_seen.store(it->second, std::memory_order_relaxed);
}
#endif

/// HUD_OBJECTS' index of a top-screen layout object, or -1.
int HudObjectOf(u32 hash) {
    for (int i = 0; i < HUD_OBJECT_COUNT; ++i) {
        if (HUD_OBJECTS[i].hash == hash && hash != 0) {
            return i;
        }
    }
    if (std::binary_search(MapObjectHashes().begin(), MapObjectHashes().end(), hash)) {
#ifndef __ANDROID__
        NoteMapLayout(hash);  // (which map: the PC app's Discord Rich Presence)
#endif
        return HUD_MAP_AREA;
    }
    return std::binary_search(WholeMapHashes().begin(), WholeMapHashes().end(), hash) ? HUD_MAP_WHOLE : -1;
}

/// HUD_GROUPS' anchor of a top-screen layout object (the 400x240 screen's pixels, x then y), or nullptr.
const float* HudGroupAnchor(u32 hash) {
    static const std::vector<std::pair<u32, int>> groups = [] {
        std::vector<std::pair<u32, int>> v;
        for (int i = 0; i < static_cast<int>(std::size(HUD_GROUPS)); ++i) {
            v.emplace_back(LayoutNameHash(HUD_GROUPS[i].name), i);
        }
        std::sort(v.begin(), v.end());
        return v;
    }();
    const auto it = std::lower_bound(groups.begin(), groups.end(), std::make_pair(hash, -1));
    return it != groups.end() && it->first == hash ? &HUD_GROUPS[it->second].x : nullptr;
}

bool hud_in_quest = false;  // (UpdateGameState: the area on top is a quest's, not yet at its rewards: HUD_GROUPS' size)

/// The top screen's picture in HUD pixels: wide_render's width, else the console's 400.
float PictureRows() {
    return WideRows() ? static_cast<float>(WideRows()) : static_cast<float>(TOP_ROWS);
}

/// A top-screen object drawn at `scale` about `anchor` (the 400x240 screen's pixels at the game's place) moved by (dx,
/// dy), as the object itself is: the copy of the pass's constants that does it (OneScreen::ScaleObject).
void ScaleAbout(RCtx* ctx, u32 object, u32 draw, float scale, const float* anchor, float dx, float dy) {
    if (scale == 1.0f) {
        return;
    }
    const float rows = PictureRows();
    const float ax = anchor[0] + (rows - TOP_ROWS) / 2.0f + dx, ay = anchor[1] + dy;
    OneScreen::ScaleObject(ctx, object, draw, scale, (1.0f - scale) * (ax - rows / 2.0f),
                           (1.0f - scale) * (ay - LCD_COLUMNS / 2.0f));
}

bool WatchingQuestMap();                         // the quest's touch panels (below)
bool WatchingQuestItems();
void NoteTouchScreenObject(float x, float y);
void NoteHudObject(int object);                  // the game's state (below)

/// 0x00ae65a4(object, cDraw): uploads a layout object's translation and colour.
void LayoutObjectConstants(RCtx* ctx, RFunc original) {
    const u32 object = ctx->r[0];
    const u32 draw = ctx->r[1];
    original(ctx);
    const u32 rows = EdgeRows();
    const bool trace = options.trace_layout && frames % options.trace_layout == 0;
    const u32 constants = rd32(ctx, draw + CDRAW_OBJECT_CONSTANTS);
    const u32 screen = rd32(ctx, draw + CDRAW_SCREEN) >> 1 & 0x1f;
    OneScreen::ObjectScissor(ctx, object, draw, screen);  // (every object: the scissor goes back after a cut one)
    if (constants == 0) {
        return;
    }
    const u32 hash = rd32(ctx, object);
    OneScreen::ObjectConstants(ctx, object, draw, constants, screen);
    if (trace) {
        LogInfo("layout: frame {} object {:08X} hash {:08X} screen {} at {:.1f}, {:.1f}", frames, object,
                hash, screen, ReadF32(ctx, constants), ReadF32(ctx, constants + 4));
    }
    if (screen == LAYOUT_TOUCH_SCREEN) {
#ifndef __ANDROID__
        // (the touch screen's map panel names the map too: a HUD without the top screen's area map)
        if (std::binary_search(MapObjectHashes().begin(), MapObjectHashes().end(), hash)) NoteMapLayout(hash);
#endif
        if (WatchingQuestMap() || WatchingQuestItems()) {
            NoteTouchScreenObject(ReadF32(ctx, constants), ReadF32(ctx, constants + 4));
        }
        return;
    }
    if (screen != 0) {
        return;
    }
    if (options.hud_probe != 0 && hash == options.hud_probe) {
        WriteF32(ctx, constants + 4, ReadF32(ctx, constants + 4) + 2000.0f);
    }
    const int object_index = HudObjectOf(hash);
    // (the map's icons go with the map, and are not counted as the map drawn: MapIconHashes)
    const bool map_icon = object_index < 0 &&
                          std::binary_search(MapIconHashes().begin(), MapIconHashes().end(), hash);
    if (object_index < 0 && !map_icon) {
        // (1.0.2) the game's other HUD in a quest, at the HUD's size
        if (hud_in_quest && options.hud_size != 1.0f) {
            if (const float* anchor = HudGroupAnchor(hash)) {
                ScaleAbout(ctx, object, draw, options.hud_size, anchor, 0, 0);
            }
        }
        return;
    }
    // the part at its side's edge of a wider picture, and where the player put it (pixels right and down; layout x
    // grows to the left, y up)
    const int part = map_icon ? HUD_MAP : HUD_OBJECTS[object_index].part;
    const float dx = HUD_SIDE[part] * (rows != 0 ? (static_cast<float>(rows) - TOP_ROWS) / 2.0f : 0.0f) +
                     options.hud_dx[part];
    const float dy = options.hud_dy[part];
    if (dx != 0 || dy != 0) {
        WriteF32(ctx, constants, ReadF32(ctx, constants) - dx);
        WriteF32(ctx, constants + 4, ReadF32(ctx, constants + 4) - dy);
    }
    if (!map_icon) {
        NoteHudObject(object_index);
    }
    // (1.0.2) hidden (the editor's Hide, the map's button): drawn off the screen, as hud_probe's; else at its size
    if (options.hud_hidden[part]) {
        WriteF32(ctx, constants + 4, ReadF32(ctx, constants + 4) + 2000.0f);
        return;
    }
    ScaleAbout(ctx, object, draw, options.hud_size * options.hud_k[part], HUD_ANCHOR[part], dx, dy);
}

/// Sets every tunable with this name (config/tunables.txt); returns how many there were.
u32 SetTunables(const RCodeInfo& info, std::string_view name, u32 value) {
    u32 set = 0;
    for (u32 i = 0; i < info.tunable_count; ++i) {
        if (info.tunable_names[i] && name == info.tunable_names[i]) {
            info.tunables[i] = value;
            ++set;
        }
    }
    return set;
}

/// Shows the top screen at the widescreen aspect ratio: every screen layout gets a top
/// screen that wide, and the single-screen layout uses the matching aspect setting.
void SetScreenAspect(float aspect, std::vector<std::string>& log) {
    P().SetTopScreenWidth(static_cast<u32>(std::lround(LCD_COLUMNS * aspect)));
    // the platform's names for the aspect ratios the single-screen layout knows
    const std::pair<float, const char*> known[] = {{16.0f / 9.0f, "16:9"},
                                                   {16.0f / 10.0f, "16:10"},
                                                   {21.0f / 9.0f, "21:9"},
                                                   {4.0f / 3.0f, "4:3"}};
    std::string choice = "stretch";
    for (const auto& [value, ratio] : known) {
        if (std::fabs(aspect - value) < 0.01f) {
            choice = ratio;
        }
    }
    P().SetOption("aspect_ratio", choice);
    log.push_back(choice == "stretch"
                      ? "screen layouts show the top screen wider; single screen stretches it to the window"
                      : "screen layouts show the top screen at that aspect ratio");
}

// ── Touch panels (docs/research/second-screen.md): tracing, to map panel ids to actions
// before binding them to buttons.
GameAddr PANEL_MANAGER{0x0109a350};
constexpr u32 PANEL_FLAGS = 0xcc;     // u16: event flags of the last touch (0x0200 tapped)
constexpr u32 PANEL_ID = 0xce;        // u16: id of the panel touched
constexpr u32 SMHPAD_INJECTED = 0x3f0;   // u32: gameplay action bits set by panels
constexpr u32 SMHPAD_INJECTED_MENU = 0x3f4;
constexpr u32 SPAD_HELD = 0x2c + 0x60;   // u32: buttons held, as sPad::processInput encodes them
constexpr u32 ACTION_KICK = 0x0001;      // the action no button produces: panel 7, the kick
u32 last_panel_touch = 0xFFFFFFFF;
// The target camera panel (panel type 13). Each frame the quest HUD's target driver
// (0x00b94804) runs the panel's taps through 0x00b8d024, which also takes a request byte
// as a tap: with one monster it toggles the target camera on it, with two it cycles
// first, second, off (a monster not yet seen gets the "no" sound). The HUD clears the byte
// at the end of the same update (0x00b9dfe0), and the game sets it itself from a menu
// action in one control mode only. sCamera+0xed5 is the result: 0 off, n monster n.
GameAddr QUEST_HUD{0x0108260c};     // static (getQuestHud 0x0013f230)
constexpr u32 HUD_TARGET_REQUEST = 0x27e;  // u8: toggle the target camera as a tap would
// The quest HUD's update (0x00b9dfe0) switches on its state: in state 2 (hunting) it runs the
// panels' state machine (0x00b9ba38) unless the panel manager is busy (0x002a4da0, as it is
// while the area changes), and that runs the small panels in its states 0 and 1, a big panel
// in 2 and the way back in 3. START takes the HUD to states 3 and 4 while the quest menu is
// open (its touch screen has Customize Panels, Panel Schemes and the like); 0 and 1 set the
// HUD up again afterwards. While someone talks the HUD isn't updated at all.
constexpr u32 HUD_STATE = 0x2a8;        // u8
constexpr u8 HUD_HUNTING = 2, HUD_MENU_OPENING = 3, HUD_MENU = 4;
constexpr u8 HUD_BOX_OPENING = 9, HUD_BOX = 10;  // the supply box (or the item box at camp) open, traced on the Galaxy
// (1.0.2) The delivery box's window (Deliver, the quantity to hand in): the quest HUD's update (0x00b9dfe0) goes from
// hunting (2) to 11 and then 12 for it, as to 9 and 10 for the supply box: the same opening steps, asked by the HUD's
// byte +0x1c5 (the supply box's +0x1be) or by the quest's +0x9de (the supply box's +0x9dc). 4u-native #73: the hunt's
// layout stayed over it, without the menu pad for the quantity.
constexpr u8 HUD_DELIVERY_OPENING = 11, HUD_DELIVERY = 12;
constexpr u32 HUD_PANEL_STATE = 0x2a9;  // u8
constexpr u8 PANELS_BIG = 2;
constexpr u32 PANEL_BUSY = 0xac;        // u8 (panel manager)
u32 target_held = 0;
std::atomic<bool> target_tap_asked{false};  // TapTargetCamera
std::atomic<bool> close_big_asked{false};   // CloseHuntBigPanel
std::atomic<int> open_big_asked{0};         // OpenHuntBigPanel: the type, 0 none
// The skip after a quest (docs/research/second-screen.md, "Skipping the wait after a quest").
// Once the quest is complete the touch screen shows "Skip" (the panel manager's fixed
// button 0xb) while the scene of the monster's end plays, and a tap on it skips the scene;
// the game handles that tap inside PanelManager::processTouch (0x002951fc), in the state
// machine that follows the hit test (0x00292ea4: for 0xb the camera's skip), not through
// isTapped. So the skip button's tap is made where the hit test leaves its result:
// processTouch calls 0x0028f2f0 (whether touches are allowed) with the hit in r5, the index
// of the touched button plus event flags; the hook on it puts the Skip button's index there
// for three frames, "pressed", "held" and "released on it, activated", as the maintainer's
// log shows the stylus's tap (4001, 1001, 0A01), and processTouch goes on as for a real tap.
// UpdateSkip (below, once a frame) works out when the skip is offered.
constexpr u16 PANEL_TAP_FLAGS = 0x0a00;  // released on the button pressed (0x0800), activated
                                         // (0x0200)
constexpr u16 PANEL_PRESS_FLAGS = 0x4000;  // pressed on the button
constexpr u16 PANEL_HELD_FLAGS = 0x1000;   // still on it
constexpr u32 PANEL_MODE = 0xb1;         // u8: which buttons the touch screen has (the id table)
GameAddr PANEL_ID_TABLES{0x00df5410};  // u32[4] per mode: the slot of each hit index
constexpr u32 PANEL_SLOT_IDS = 0xb4;     // u8[]: the id of the panel in each slot (processTouch 0x00295800)
GameAddr PANEL_TOUCH_ALLOWED{0x0028f2f0};  // the call processTouch makes with the hit in r5
GameAddr PANEL_PROCESS_TOUCH{0x002951fc};  // PanelManager::processTouch
GameAddr PANEL_TOUCH_ALLOWED_RETURN{0x002957a4};  // its return address in processTouch
// That return address in the running version of the game: Install moves it with processTouch,
// whose code is the same in the other versions (only where it sits differs)
u32 panel_touch_allowed_return = PANEL_TOUCH_ALLOWED_RETURN;
// The wait itself (aQuest::playing 0x0065c18c, hooked as QuestPlaying below)
constexpr u32 AQUEST_WAIT_LEFT = 0x3c;    // s32: units of the wait left (loaded from the holder's
                                          // +0xad60: 20 s × sMain+0x2c)
constexpr u32 AQUEST_END_STAGE = 0x48;    // u32: the end sequence's stage, 0 while waiting
constexpr u32 AQUEST_END_REWARDS = 3;     // that stage once the rewards are up (UpdateGameState)
constexpr u32 QUEST_STATE_PHASE = 0x24;   // u8 in the state block: 0 playing, 1 waiting, then over
constexpr u8 QUEST_PHASE_WAITING = 1;
std::atomic<bool> skip_offered{false};   // SkipOffered()
bool skip_held = false;                  // the skip button, last frame
int skip_tap = 0;                        // frames of the tap left: 3 pressed, 2 held, 1 released
bool skip_tap_direct = false;            // the tap couldn't go through the hit test: write
                                         // the id and flags after processTouch instead
bool skip_tap_seen = false;              // isTapped has reported that tap
u32 skip_polls = 0;                      // isTapped asked about the button while offered
// The end of the wait (skip_end): the buttons held for skip_end_hold seconds ask for it; the
// wait is cut once every port console in the session asks (NetSync), by QuestPlaying
double end_hold_since = 0;               // emulated seconds when the hold began, 0 while not held
std::atomic<float> end_hold_fraction{0}; // EndSkipHold(): 0..1 of the hold, 1 once asked
std::atomic<bool> end_requested{false};  // EndSkipRequested(): this player asked
bool end_cut = false;                    // the wait was cut this quest
void UpdateSkip(RCtx* ctx);
double EmulatedSeconds();

/// The hit index that is the button `panel` on the touch screen now, or -1. processTouch
/// turns a hit index into a slot through the mode's table (0x00df5410) and the slot into
/// the panel's id through the manager's slot bytes (+0xb4 + slot); the maintainer's log
/// showed a hit on index 2 (slot 7 in mode 0) becoming panel 0, so both steps are taken here.
int PanelIndex(RCtx* ctx, u32 panel) {
    const u32 mode = rd8(ctx, PANEL_MANAGER + PANEL_MODE);
    for (u32 index = 0; index < 4; ++index) {
        const u32 slot = rd32(ctx, PANEL_ID_TABLES + mode * 16 + index * 4) & 0xFF;
        if (slot != 0 && rd8(ctx, PANEL_MANAGER + PANEL_SLOT_IDS + slot) == panel) {
            return static_cast<int>(index);
        }
    }
    return -1;
}

/// 0x0028f2f0 (whether touches are allowed), called by processTouch with the hit test's
/// result in r5 (kept in r5 across the call): while the skip button's tap is being made, the
/// Skip button's index goes there, pressed one frame and released the next, so processTouch
/// handles it as it would the stylus.
void PanelTouchAllowed(RCtx* ctx, RFunc original) {
    const bool from_process_touch = ctx->r[14] == panel_touch_allowed_return;
    original(ctx);
    if (!from_process_touch || skip_tap == 0) {
        return;
    }
    const int index = PanelIndex(ctx, options.skip_panel);
    if (index < 0) {
        // no such button on this touch screen: the direct write after processTouch instead
        const u32 mode = rd8(ctx, PANEL_MANAGER + PANEL_MODE);
        LogInfo("skip: no hit index is button {} (mode {}: slots {} {} {} {}, their panels {} {} {} {}); the tap "
                "is written after processTouch instead",
                options.skip_panel, mode, rd32(ctx, PANEL_ID_TABLES + mode * 16) & 0xFF,
                rd32(ctx, PANEL_ID_TABLES + mode * 16 + 4) & 0xFF, rd32(ctx, PANEL_ID_TABLES + mode * 16 + 8) & 0xFF,
                rd32(ctx, PANEL_ID_TABLES + mode * 16 + 12) & 0xFF,
                rd8(ctx, PANEL_MANAGER + PANEL_SLOT_IDS + (rd32(ctx, PANEL_ID_TABLES + mode * 16) & 0xFF)),
                rd8(ctx, PANEL_MANAGER + PANEL_SLOT_IDS + (rd32(ctx, PANEL_ID_TABLES + mode * 16 + 4) & 0xFF)),
                rd8(ctx, PANEL_MANAGER + PANEL_SLOT_IDS + (rd32(ctx, PANEL_ID_TABLES + mode * 16 + 8) & 0xFF)),
                rd8(ctx, PANEL_MANAGER + PANEL_SLOT_IDS + (rd32(ctx, PANEL_ID_TABLES + mode * 16 + 12) & 0xFF)));
        skip_tap_direct = true;
        return;
    }
    const u16 flags = skip_tap == 3 ? PANEL_PRESS_FLAGS : skip_tap == 2 ? PANEL_HELD_FLAGS : PANEL_TAP_FLAGS;
    const u32 hit = static_cast<u32>(index) | flags;
    ctx->r[5] = hit;
    LogInfo("skip: {} the touch screen's button {} (hit {:04X}, touches {})",
            skip_tap == 3 ? "pressing" : skip_tap == 2 ? "holding" : "releasing", options.skip_panel, hit,
            ctx->r[0] ? "allowed" : "not allowed");
    --skip_tap;
}

/// PanelManager::processTouch(): runs the touch groups, leaves the touched panel's id.
void PanelProcessTouch(RCtx* ctx, RFunc original) {
    original(ctx);
    if (skip_tap_direct) {
        skip_tap_direct = false;
        skip_tap = 0;
        skip_tap_seen = false;
        wr8(ctx, PANEL_MANAGER + PANEL_ID, options.skip_panel);
        wr16(ctx, PANEL_MANAGER + PANEL_FLAGS, PANEL_TAP_FLAGS);
        LogInfo("skip: a tap on the touch screen's button {} (written after processTouch)",
                options.skip_panel);
        return;
    }
    const bool skipping = skip_offered.load(std::memory_order_relaxed);
    if (!options.trace_panels && !skipping) {
        return;
    }
    const u32 touch = rd16(ctx, PANEL_MANAGER + PANEL_ID) | rd16(ctx, PANEL_MANAGER + PANEL_FLAGS) << 16;
    if (touch != last_panel_touch && !(touch >> 16 & 0x8000)) {
        // while the skip is offered, taps are logged anyway: a tap on the touch screen's Skip
        // says which button it is (skip_panel)
        LogInfo("{}: touch on panel {} flags {:04X}", skipping ? "skip" : "panels",
                touch & 0xFF, touch >> 16);
    }
    last_panel_touch = touch;
}

/// PanelManager::isTapped(id): polled by the code that reacts to each panel.
void PanelIsTapped(RCtx* ctx, RFunc original) {
    const u32 id = ctx->r[0];
    const u32 caller = ctx->r[14];
    original(ctx);
    if (id == options.skip_panel && skip_offered.load(std::memory_order_relaxed)) {
        ++skip_polls;
        if (ctx->r[0] != 0 && !skip_tap_seen) {
            skip_tap_seen = true;
            LogInfo("skip: button {} tapped, handled at {:08X}", id, caller);
            return;
        }
    }
    if (options.trace_panels && ctx->r[0] != 0) {
        LogInfo("panels: panel {} tapped, handled at {:08X}", id, caller);
    }
}

/// sMhPad::update(this): turns pad state and the panels' injected bits into actions.
/// The kick button injects the kick for the next update, like the touch panel does (the
/// button keeps its own action too, so pick one the game doesn't use).
std::atomic<u32> host_triggers{0};  // SetHostTriggers: ZL 0x400 and ZR 0x800, as the held word has them

void ItemBarHold(RCtx* ctx);  // (the item bar by touch, below)
void LockShotStep(RCtx* ctx, u32 held);  // (a bow's or a bowgun's shot to the monster locked on, below)
void QolPadStep(RCtx* ctx, u32 pad);  // (jM5557's comforts, below)

bool japanese_controls = false;  // (MH4G JPN v1.2: its own addresses, mh4g::)
// The quest HUD: 4U's QUEST_HUD, or MH4G's (getQuestHud 0x0013f380 there: mh4g::QUEST_HUD), whose target request
// (+0x27e, read by its target driver at 0x00b770b8) and state (+0x2a8) are 4U's offsets
u32 QuestHudHere() {
    return japanese_controls ? 0x01062ed4u : static_cast<u32>(QUEST_HUD);
}

void MhPadUpdate(RCtx* ctx, RFunc original) {
    const u32 pad = ctx->r[0];
    if (options.trace_panels) {
        const u32 gameplay = rd32(ctx, pad + SMHPAD_INJECTED);
        const u32 menu = rd32(ctx, pad + SMHPAD_INJECTED_MENU);
        if (gameplay || menu) {
            LogInfo("panels: injected actions {:04X}, menu actions {:04X}", gameplay, menu);
        }
    }
    original(ctx);
    PACE_MARK(kPadRead, rd32(ctx, pad + SPAD_HELD));  // (the pacing trace: the frame that reads a press)
    // (the app's ZL and ZR too: the game has them only through the Circle Pad Pro, with its option on)
    const u32 held = rd32(ctx, pad + SPAD_HELD) | host_triggers.load(std::memory_order_relaxed);
    if (options.kick_button && (held & options.kick_button)) {
        wr32(ctx, pad + SMHPAD_INJECTED, rd32(ctx, pad + SMHPAD_INJECTED) | ACTION_KICK);
    }
    if (options.target_button) {
        // a press, not a hold: one request per press, as one tap
        const u32 now = held & options.target_button;
        if (now && !target_held) {
            wr8(ctx, QuestHudHere() + HUD_TARGET_REQUEST, 1);
        }
        target_held = now;
    }
    if (target_tap_asked.exchange(false) && rd8(ctx, QuestHudHere() + HUD_STATE) == HUD_HUNTING) {
        wr8(ctx, QuestHudHere() + HUD_TARGET_REQUEST, 1);  // (the app's tap on the icon; only while hunting: the HUD clears it)
    }
    ItemBarHold(ctx);
    QolPadStep(ctx, pad);
    LockShotStep(ctx, held);
    UpdateSkip(ctx);
    const bool offered = skip_offered.load(std::memory_order_relaxed);
    // the end of the wait: the combo held for skip_end_hold seconds, once per quest
    const u32 combo = options.skip_end_buttons;
    const bool combo_held = combo && (held & combo) == combo;
    if (offered && combo_held && !end_requested.load(std::memory_order_relaxed)) {
        const double now = EmulatedSeconds();
        if (end_hold_since == 0) {
            end_hold_since = now;
        }
        const float fraction = std::min(1.0f, static_cast<float>((now - end_hold_since) / options.skip_end_hold));
        end_hold_fraction.store(fraction, std::memory_order_relaxed);
        if (fraction >= 1.0f) {
            end_requested.store(true, std::memory_order_relaxed);
            P().VoteEndSkip(true);
            LogInfo("skip: {} held {:.1f} s: asking to end the wait", PadNames(combo),
                    options.skip_end_hold);
        }
    } else {
        end_hold_since = 0;
        if (!end_requested.load(std::memory_order_relaxed)) {
            end_hold_fraction.store(0.0f, std::memory_order_relaxed);
        }
    }
    // the touch screen's Skip: a press while it is offered, one tap per press; not while the
    // rest of the combo is held (a combo that includes this button is the end, not the skip)
    const u32 rest = combo & ~options.skip_button;
    const bool rest_held = rest && (held & rest) == rest;
    const bool skip_now = options.skip_button && (held & options.skip_button);
    if (skip_now && !skip_held && offered && !rest_held) {
        skip_tap = 3;
        skip_tap_seen = false;
        LogInfo("skip: {} pressed", PadName(options.skip_button));
    }
    skip_held = skip_now;
}

/// aQuest's playing state (this, state block), once a frame during a quest. Once the quest is
/// complete, state +0x24 is 1 while the wait before the return runs (the carving time): +0x40
/// of the quest area accumulates the frame's delta (sMain+0x5c) and takes one off the counter
/// at +0x3c per whole unit; when the counter is 0 or less the game sets sGameControl+0x2f89
/// and its end sequence (0x0065a378, stage at +0x48, 0 while waiting) goes on to the "Quest
/// Complete" stamp. Once this player has asked to end the wait (skip_end held) and every port
/// console in the session has too, the counter is set to 0 here: what running out of time does.
void QuestPlaying(RCtx* ctx, RFunc original) {
    const u32 quest = ctx->r[0];
    const u32 state = ctx->r[1];
    if (end_requested.load(std::memory_order_relaxed) && !end_cut && P().EndSkipAgreed()) {
        const std::int32_t left = static_cast<std::int32_t>(rd32(ctx, quest + AQUEST_WAIT_LEFT));
        if (rd8(ctx, state + QUEST_STATE_PHASE) == QUEST_PHASE_WAITING &&
            rd32(ctx, quest + AQUEST_END_STAGE) == 0 && left > 0) {
            wr32(ctx, quest + AQUEST_WAIT_LEFT, 0);
            end_cut = true;
            LogInfo("skip: everyone asked; the wait ended with {} units left", left);
        }
    }
    original(ctx);
}

// ── Quest start (docs/research/system-services.md, "A loading race at the start of a
// quest"). Right before a quest starts, 0x0069b21c builds a list of quest-file resources by
// asking the resource manager for each id of a table (0x0069af14); 0x00b7c010 then has
// 0x0069b4d0 copy the quest's data out of that list and releases it (0x006bc838). A file
// that is still being set up at that moment is left out of the list. At 60 fps that is a
// quest nobody starts; at higher frame rates it is often the one being started, which
// then runs on an empty stage: the hunter falls into a void and the quest fails. Until its
// quest is in the list, startQuest is put off a frame and the list released, so that the
// game builds it again.
GameAddr QUEST_HOLDER{0x00fbeffc};      // the object that holds the current quest
constexpr u32 QUEST_TABLE = 0xe604;           // holder: u16 quest ids, 0-terminated
constexpr u32 QUEST_LIST = 0xe608;            // holder: the resources found for them
constexpr u32 QUEST_LIST_COUNT = 0xe610;
constexpr u32 RESOURCE_BUFFER = 0x64;         // resource: its file contents
GameAddr QUEST_FLOW_PARAMS{0x00edbe90}; // [this]+0x9788: what 0x00b7c010 starts
GameAddr QUEST_LIST_RELEASE{0x006bc838};
GameAddr QUEST_START{0x00b7c010};
constexpr u32 QUEST_HOLD_MAX_FRAMES = 600;

/// The quest id 0x00b7c010 is about to set up (its three branches), or 0.
u32 NextQuestId(RCtx* ctx) {
    const u32 base = rd32(ctx, QUEST_FLOW_PARAMS);
    if (!base) {
        return 0;
    }
    const u32 p = base + 0x9788;
    if (rd8(ctx, p + 0x18)) {
        const u32 id = rd16(ctx, p + 0x1a);
        if (id != 0xffff) {
            return id;
        }
        const u32 which = rd8(ctx, p + 0x19);
        return which < 3 ? 0xafc8 + which : 0;
    }
    return rd8(ctx, p + 0x89) ? rd16(ctx, p + 0x8c) : rd16(ctx, p + 0x3c);
}

/// Whether the list was built from a table with quest `id` but doesn't have it: the quest's
/// file was not ready when 0x0069af14 asked for it (0x006ae870 reads an entry's quest id at
/// buffer + [buffer] + 0x20).
bool QuestLeftOut(RCtx* ctx, u32 holder, u32 id) {
    const u32 list = rd32(ctx, holder + QUEST_LIST);
    const u32 table = rd32(ctx, holder + QUEST_TABLE);
    const u32 count = list ? rd32(ctx, holder + QUEST_LIST_COUNT) : 0;
    if (!list || !table || count > 4096) {
        return false;
    }
    bool in_table = false;
    for (u32 i = 0; i < 4096; ++i) {
        const u32 t = rd16(ctx, table + 2 * i);
        if (t == 0) {
            break;
        }
        in_table = in_table || t == id;
    }
    if (!in_table) {
        return false;
    }
    for (u32 i = 0; i < count; ++i) {
        const u32 res = rd32(ctx, list + 4 * i);
        const u32 data = res ? rd32(ctx, res + RESOURCE_BUFFER) : 0;
        const u32 header = data ? rd32(ctx, data) : 0;
        if (header != 0 && header < 0x10000 && rd16(ctx, data + header + 0x20) == id) {
            return false;
        }
    }
    return true;
}

/// Calls a recompiled game function with one argument, leaving the caller's registers as
/// they were.
void CallGame(RCtx* ctx, u32 function, u32 arg) {
    u32 regs[16];
    std::copy(std::begin(ctx->r), std::end(ctx->r), regs);
    const u32 flags[4] = {ctx->fn, ctx->fz, ctx->fc, ctx->fv};
    const u32 expect_next = ctx->expect_next;
    ctx->expect_next = 0;
    ctx->r[0] = arg;
    ctx->r[14] = QUEST_START;
    rc_call(ctx, function);
    std::copy(std::begin(regs), std::end(regs), ctx->r);
    ctx->fn = flags[0];
    ctx->fz = flags[1];
    ctx->fc = flags[2];
    ctx->fv = flags[3];
    ctx->expect_next = expect_next;
}

u32 quest_start_held = 0;

/// QuestFlow::startQuest(this).
void StartQuest(RCtx* ctx, RFunc original) {
    const u32 holder = rd32(ctx, QUEST_HOLDER);
    const u32 id = NextQuestId(ctx);
    if (holder && id && quest_start_held < QUEST_HOLD_MAX_FRAMES && QuestLeftOut(ctx, holder, id)) {
        if (quest_start_held++ == 0) {
            LogInfo("quest {}: its file wasn't ready for the quest list; building the list again",
                    id);
        }
        CallGame(ctx, QUEST_LIST_RELEASE, holder);
        rc_hook_return(ctx);
        return;
    }
    if (quest_start_held) {
        LogInfo("quest {}: started after {} more frames{}", id, quest_start_held,
                quest_start_held >= QUEST_HOLD_MAX_FRAMES ? " (gave up)" : "");
        quest_start_held = 0;
    }
    original(ctx);
}

// ── The wait after a quest is complete (docs/research/second-screen.md, "Skipping the wait
// after a quest"). The quest holder's status byte says how the quest stands: 3 and 7 complete
// (0x006a62c8 reads 3, 4 and 7 as complete, 5 and 6 as failed and abandoned). From the moment
// it is complete, the quest area (aQuest, 0x0065c18c) counts down the 20 seconds before the
// return (from the holder's +0xad60, set by 0x006b2de0); when they are over it sets
// sGameControl+0x2f89 and its end sequence (0x0065a378) plays the "Quest Complete" stamp and
// sets the status to 4. So the skip is offered while the status is 3 or 7, until 0x2f89 is
// set (if it wasn't at the start), and for 25 seconds at most: quests that end at once (the
// arena, training) leave the status as it was without a wait.
constexpr u32 QUEST_STATUS = 0xad24;             // u8 in the quest holder
GameAddr GAME_CONTROL{0x00fb6b7c};         // sGameControl*
constexpr u32 GAME_CONTROL_RETURN_DUE = 0x2f89;  // u8: the wait is over
constexpr double SKIP_MOST_SECONDS = 25.0;
bool skip_complete = false;     // last frame: the quest complete
double skip_since = 0;          // when it was
u32 skip_due_at_start = 0;      // GAME_CONTROL_RETURN_DUE then

/// Once a frame (sMhPad::update): whether the game offers the skip now.
void UpdateSkip(RCtx* ctx) {
    const u32 holder = rd32(ctx, QUEST_HOLDER);
    const u32 status = holder ? rd8(ctx, holder + QUEST_STATUS) : 0;
    const bool complete = status == 3 || status == 7;
    const u32 control = rd32(ctx, GAME_CONTROL);
    const u32 due = control ? rd8(ctx, control + GAME_CONTROL_RETURN_DUE) : 0;
    const double now = EmulatedSeconds();
    if (complete && !skip_complete) {
        skip_since = now;
        skip_due_at_start = due;
        skip_polls = 0;
        LogInfo("skip: quest complete (status {}, return {})", status, due ? "due" : "not due");
    }
    skip_complete = complete;
    const bool offered =
        complete && now - skip_since < SKIP_MOST_SECONDS && !(skip_due_at_start == 0 && due != 0);
    if (offered != skip_offered.load(std::memory_order_relaxed)) {
        skip_offered.store(offered, std::memory_order_relaxed);
        if (offered) {
            LogInfo("skip: offered ({} taps the touch screen's button {})",
                    options.skip_button ? PadName(options.skip_button) : "no button", options.skip_panel);
        } else {
            LogInfo("skip: no longer offered after {:.1f} s (status {}, return {}); the game asked about "
                    "button {} {} times",
                    now - skip_since, status, due ? "due" : "not due", options.skip_panel, skip_polls);
        }
        skip_tap = 0;
        skip_tap_direct = false;
        end_hold_since = 0;
        end_hold_fraction.store(0.0f, std::memory_order_relaxed);
        if (end_requested.exchange(false)) {
            P().VoteEndSkip(false);
        }
        end_cut = false;
    }
}

// ── The touch screen during a quest (docs/research/second-screen.md, "The quest's touch
// panels"). While the quest's small touch panels are up, the HUD's panel state machine
// (0x00b9ba38) runs them once a frame through 0x00b92e24; it doesn't while a big panel
// (the full map and the like) covers the touch screen. The panels sit in six slots, two
// columns of three under the touch screen's top bar; a panel takes one slot, or two one
// above the other (the slot below is then marked hidden), or two side by side. The map is
// one shape only, two slots tall. With quest_overlay, the touch screen in the corner of
// the custom layout shows the map alone while the panels are up, and with target_overlay the
// target camera panel in a view of its own beside it.
GameAddr QUEST_PANELS{0x01082cec};  // (getter 0x001287a4)
constexpr u32 PANEL_TYPES = 0x7a;         // u16 per slot
constexpr u32 PANEL_HIDDEN = 0xb1;        // u8: a bit per slot covered by the panel before it
constexpr u32 PANEL_SLOTS = 6;
constexpr u32 PANEL_TYPE_MAP = 6;
constexpr u32 PANEL_TYPE_TARGET = 13;     // one slot only
constexpr u32 PANEL_TYPE_ITEMS = 16;      // the item shortcuts: one slot (type 17 its wide form, the slot and the one
constexpr u32 PANEL_TYPE_ITEMS_WIDE = 17; // beside it, in the left column), second-screen.md's "Panel shapes"
constexpr int SLOT_WIDTH = PANEL_SLOT_WIDTH, SLOT_HEIGHT = PANEL_SLOT_HEIGHT;  // touch-screen pixels
constexpr int SLOTS_TOP = PANEL_SLOTS_TOP;
bool quest_panels_ran = false;  // this frame
int quest_map_slot = -1;        // the map's slot the last time the panels ran, -1 none
int quest_target_slot = -1;     // the target camera's then, -1 none
int map_slot_seen = -1;         // the last slot a quest had the map in (the layout editor's)
int target_slot_seen = -1;      // and the target camera
bool quest_map_drawn = false;   // this frame: the map panel drawn on the touch screen
bool layout_editing = false;    // SetLayoutEditing
QuestOverlayChoice quest_choice;
int applied_map_slot = -1, applied_target_slot = -1;  // what the touch overlay shows
// quick_items (1.0.1.1): the item shortcuts panel, as the map's (the same choice: shown while the small panels are up,
// kept through short breaks and while it is still drawn, gone with the quest menu, a big panel or the quest's end)
int quest_items_slot = -1;      // its slot the last time the panels ran, -1 none
bool quest_items_wide = false;  // and in its wide form
bool quest_items_drawn = false; // this frame: drawn on the touch screen
bool items_wide_shown = false;  // the form of the slot items_choice shows
QuestOverlayChoice items_choice;
QuestOverlayChoice touch_items_choice;  // (the same, whatever quick_items says: GameState::touch_items_slot)
bool touch_items_wide = false;
u32 quest_panel_types[PANEL_SLOTS] = {};  // the panels' types the last time they ran, and the slots covered (+0xb1)
u32 quest_panel_hidden = 0;
u64 items_missing_logged = 0;  // (the panels last said to have no item shortcuts panel: once per layout)
u32 last_panel_states = 0xFFFFFFFF;  // trace_panels: the HUD's states last frame

/// Whether the touch screen's layout objects are looked at for the map panel's. While someone
/// talks the HUD isn't updated, so the panels don't run, but the touch screen still shows them.
bool WatchingQuestMap() {
    return quest_map_slot >= 0 && !quest_map_drawn && options.quest_overlay.on &&
           options.touch_overlay.height > 0;
}
/// The same for the item shortcuts panel (quick_items).
bool WatchingQuestItems() {
    return quest_items_slot >= 0 && !quest_items_drawn && options.quick_items;
}

/// A layout object drawn on the touch screen at (x, y) (layout units, which grow to the left
/// and up): every object of a panel sits at its slot's corner.
void NoteTouchScreenObject(float x, float y) {
    const auto at_slot = [x, y](int slot) {
        const int column = slot / 3, row = slot % 3;
        return std::fabs(x + static_cast<float>(SLOT_WIDTH * column)) < 0.5f &&
               std::fabs(y + static_cast<float>(SLOTS_TOP + SLOT_HEIGHT * row)) < 0.5f;
    };
    if (WatchingQuestMap() && at_slot(quest_map_slot)) {
        quest_map_drawn = true;
    }
    if (WatchingQuestItems() && at_slot(quest_items_slot)) {
        quest_items_drawn = true;
    }
}

/// QuestHud::updatePanels(): the quest's small touch panels, once a frame while they are up.
void QuestPanels(RCtx* ctx, RFunc original) {
    original(ctx);
    quest_panels_ran = true;
    quest_map_slot = -1;
    quest_target_slot = -1;
    quest_items_slot = -1;
    const u32 hidden = rd8(ctx, QUEST_PANELS + PANEL_HIDDEN);
    quest_panel_hidden = hidden;
    for (u32 slot = 0; slot < PANEL_SLOTS; ++slot) {
        quest_panel_types[slot] = rd16(ctx, QUEST_PANELS + PANEL_TYPES + 2 * slot);
        if (hidden >> slot & 1) {
            continue;
        }
        const u32 type = quest_panel_types[slot];
        if (type == PANEL_TYPE_MAP && slot % 3 < 2 && quest_map_slot < 0) {
            quest_map_slot = static_cast<int>(slot);
        } else if (type == PANEL_TYPE_TARGET && quest_target_slot < 0) {
            quest_target_slot = static_cast<int>(slot);
        } else if ((type == PANEL_TYPE_ITEMS || (type == PANEL_TYPE_ITEMS_WIDE && slot < 3)) && quest_items_slot < 0) {
            quest_items_slot = static_cast<int>(slot);
            quest_items_wide = type == PANEL_TYPE_ITEMS_WIDE;
        }
    }
    if (quest_map_slot >= 0) {
        map_slot_seen = quest_map_slot;
        target_slot_seen = quest_target_slot;
    }
}

/// Emulated time in seconds.
double EmulatedSeconds() {
    return P().GameSeconds();
}

/// The map's slot the touch overlay shows, -1 for the whole touch screen.
int ShownMapSlot() {
    if (options.touch_overlay.height <= 0 || !options.quest_overlay.on) {
        return -1;
    }
    if (layout_editing) {
        return map_slot_seen >= 0 ? map_slot_seen : 0;  // the default layout's (Type A)
    }
    return quest_choice.Shown();
}

/// The target camera panel's slot shown beside the map in `map_slot`, -1 none.
int ShownTargetSlot(int map_slot) {
    if (map_slot < 0 || !options.target_overlay.on) {
        return -1;
    }
    const bool stand_in = layout_editing || options.quest_overlay_test >= 0;
    const int seen = layout_editing ? target_slot_seen : quest_target_slot;
    if (seen >= 0 || !stand_in) {
        return seen;
    }
    // the slot of the map's column the map leaves (in the default layout, the target's)
    return map_slot / 3 * 3 + (map_slot % 3 == 0 ? 2 : 0);
}

/// The touch overlay as the options and the quest's panels now say.
void ApplyQuestOverlay(bool force) {
    const int map = ShownMapSlot();
    const int target = ShownTargetSlot(map);
    if (!force && map == applied_map_slot && target == applied_target_slot) {
        return;
    }
    const bool changed = map != applied_map_slot || target != applied_target_slot;
    applied_map_slot = map;
    applied_target_slot = target;
    P().SetScreenOverlay(map < 0 ? options.touch_overlay
                                 : QuestOverlay(options.touch_overlay, map, options.quest_overlay,
                                                target, options.target_overlay));
    if (frames > 0 && P().IsRunning()) {
        // the screen layout is worked out when it changes, so work it out again
        P().RefreshScreenLayout();
    }
    if (!changed || options.touch_overlay.height <= 0) {
        return;
    }
    if (map < 0) {
        LogInfo("touch overlay: the whole touch screen");
    } else if (target < 0) {
        LogInfo("touch overlay: the quest's map (panel slot {})", map);
    } else {
        LogInfo("touch overlay: the quest's map (panel slot {}) and target camera (slot {})", map,
                target);
    }
}

/// Once a frame: the part of the touch screen the touch overlay shows in quests (see
/// QuestOverlayChoice).
void UpdateQuestOverlay(RCtx* ctx) {
    const bool panels = quest_panels_ran;
    const u8 hud = rd8(ctx, QUEST_HUD + HUD_STATE);
    const bool map_drawn = quest_map_drawn && hud == HUD_HUNTING;
    const bool items_drawn = quest_items_drawn && hud == HUD_HUNTING;
    quest_panels_ran = false;
    quest_map_drawn = false;
    quest_items_drawn = false;
    const u8 panel_state = rd8(ctx, QUEST_HUD + HUD_PANEL_STATE);
    {  // (the item shortcuts panel on the touch screen, whatever quick_items says: GameState::touch_items_slot)
        const bool touch_ui_now = hud == HUD_MENU_OPENING || hud == HUD_MENU ||
                                  (hud == HUD_HUNTING && panel_state == PANELS_BIG);
        touch_items_choice.Update(EmulatedSeconds(), panels, quest_items_slot, items_drawn, touch_ui_now);
        if (panels && quest_items_slot >= 0 && touch_items_choice.Shown() == quest_items_slot) touch_items_wide = quest_items_wide;
    }
    if (options.quick_items) {  // (the item shortcuts for the app's main screen: GameState::items_slot)
        const bool touch_ui_now = hud == HUD_MENU_OPENING || hud == HUD_MENU ||
                                  (hud == HUD_HUNTING && panel_state == PANELS_BIG);
        const int was = items_choice.Shown();
        items_choice.Update(EmulatedSeconds(), panels, quest_items_slot, items_drawn, touch_ui_now,
                            quest_map_off ? -1 : QuestOverlayChoice::FREE);
        if (panels && quest_items_slot >= 0 && items_choice.Shown() == quest_items_slot) {
            items_wide_shown = quest_items_wide;  // (the form the player's layout has now)
        }
        if (items_choice.Shown() != was) {
            if (items_choice.Shown() >= 0) items_wide_shown = quest_items_wide;
            if (items_choice.Shown() >= 0) {
                LogInfo("quick items: f{} the item shortcuts (panel slot {}{}) on the main screen",
                        rd32(ctx, FRAMES_SUBMITTED), items_choice.Shown(), items_wide_shown ? ", wide" : "");
            } else {
                LogInfo("quick items: f{} none shown", rd32(ctx, FRAMES_SUBMITTED));
            }
        }
        if (panels && quest_items_slot >= 0) {
            items_missing_logged = 0;
        } else if (panels) {  // (the small panels run without an item shortcuts panel: say what they are, once a layout)
            u64 key = u64{quest_panel_hidden} << 48 | 1;
            for (u32 slot = 0; slot < PANEL_SLOTS; ++slot) key ^= u64{quest_panel_types[slot] & 0xff} << (8 * slot);
            if (key != items_missing_logged) {
                items_missing_logged = key;
                std::string slots;
                for (u32 slot = 0; slot < PANEL_SLOTS; ++slot) {
                    const u32 t = quest_panel_types[slot];
                    slots += fmt::format(" {}:{}{}", slot, t,
                                         quest_panel_hidden >> slot & 1 ? " (covered)"
                                         : t == PANEL_TYPE_MAP          ? " map"
                                         : t == PANEL_TYPE_TARGET       ? " target camera"
                                         : t == 1                       ? " camera pad"
                                         : t == 14                      ? " special attack"
                                                                        : "");
                }
                LogInfo("quick items: f{} this quest's touch panels have no item shortcuts panel (type {} or {}); slots{}",
                        rd32(ctx, FRAMES_SUBMITTED), PANEL_TYPE_ITEMS, PANEL_TYPE_ITEMS_WIDE, slots);
            }
        }
    } else if (items_choice.Shown() >= 0 || items_missing_logged != 0) {  // (off: nothing kept for when it is on again)
        if (items_choice.Shown() >= 0) LogInfo("quick items: f{} off, none shown", rd32(ctx, FRAMES_SUBMITTED));
        items_choice = {};
        items_missing_logged = 0;
    }
    if (options.trace_panels) {
        const u32 states = hud | panel_state << 8 | rd8(ctx, PANEL_MANAGER + PANEL_BUSY) << 16 |
                           (panels ? 1u : 0u) << 24 | (map_drawn ? 1u : 0u) << 25;
        if (states != last_panel_states) {
            LogInfo("panels: at {:.2f} s HUD state {}, panel state {}, panel manager {}, small panels {}, "
                    "map {}, target camera {}",
                    EmulatedSeconds(), hud, panel_state, states >> 16 & 0xFF ? "busy" : "free",
                    panels ? "ran" : "not run", map_drawn ? "drawn" : "not drawn",
                    panels ? fmt::format("in slot {}", quest_target_slot) : std::string("-"));
            last_panel_states = states;
        }
    }
    if (!options.quest_overlay.on || options.touch_overlay.height <= 0) {
        return;
    }
    const bool touch_ui = hud == HUD_MENU_OPENING || hud == HUD_MENU ||
                          (hud == HUD_HUNTING && panel_state == PANELS_BIG);
    const int forced = quest_map_off                     ? -1
                       : options.quest_overlay_test >= 0 ? options.quest_overlay_test
                                                         : QuestOverlayChoice::FREE;
    quest_choice.Update(EmulatedSeconds(), panels, quest_map_slot, map_drawn, touch_ui, forced);
    ApplyQuestOverlay(false);
}

// ── Screen filters (docs/research/screen-filters.md). The engine's post-processing passes are
// units of uFilter's subclasses that register with sScene; each frame the scene calls their
// render(this, cDraw*) (virtual slot 12), which draws the pass into the scene's target: bloom
// adds a glow made from the bright parts of the picture at a quarter of its resolution, depth
// of field mixes in a blurred quarter-resolution copy by distance, motion blur blends in the
// frames before. A pass turned off returns at once, as if its filter weren't there (the
// community's "bloom off" cheat for MH4G writes a `bx lr` over the start of bloom's render).
// Classes are told apart by their vtable, since some share a render function.
struct ScreenFilter {
    GameAddr vtable;   // USA v1.3.0's (game_addr.h)
    const char* name;  // in the log
    u32 option;        // the FILTER_* bit that turns it off, 0 none
};
ScreenFilter SCREEN_FILTERS[] = {
    {0x00e5e7f4, "bloom", FILTER_BLOOM},
    {0x00e624d0, "motion blur", FILTER_MOTION_BLUR},
    {0x00e5bafc, "depth of field", FILTER_DEPTH_OF_FIELD},
    {0x00e5e844, "bokeh", FILTER_DEPTH_OF_FIELD},
    {0x00e62520, "radial blur", FILTER_RADIAL_BLUR},
    {0x00e6313c, "radial blur (MH)", FILTER_RADIAL_BLUR},
    {0x00e61e08, "multi blur", FILTER_MOTION_BLUR},
    {0x00e5d56c, "haze", FILTER_HAZE},
    {0x00e5ff74, "haze (MH)", FILTER_HAZE},
    {0x00e62f28, "colour correction", 0},
    {0x00e5e970, "colour", 0},
    {0x00e5d474, "fade", 0},
    {0x00e61cbc, "cross-fade", 0},
    {0x00e62480, "image plane", 0},
    {0x00e63ac4, "image plane range", 0},
    {0x00e60ff8, "outline", 0},
    {0x00e611a4, "TV noise", 0},
};
static_assert(std::size(SCREEN_FILTERS) <= 32);
u32 filters_drawn = 0, filters_skipped = 0;  // bits: SCREEN_FILTERS index, since the last log line
u32 filters_logged = 0xFFFFFFFF, skipped_logged = 0xFFFFFFFF;
double filters_since = 0;

/// render(this, cDraw*) of a screen filter class.
void FilterRender(RCtx* ctx, RFunc original) {
    const u32 vtable = rd32(ctx, ctx->r[0]);
    for (u32 i = 0; i < std::size(SCREEN_FILTERS); ++i) {
        // (a vtable the library's table has no address for is USA's, which may be another class's in that version)
        if (SCREEN_FILTERS[i].vtable != vtable || !SCREEN_FILTERS[i].vtable.Known()) {
            continue;
        }
        if (SCREEN_FILTERS[i].option & options.filters_off) {
            filters_skipped |= 1u << i;
            rc_hook_return(ctx);
            return;
        }
        filters_drawn |= 1u << i;
        break;
    }
    original(ctx);
}

std::string FilterNames(u32 bits) {
    std::string names;
    for (u32 i = 0; i < std::size(SCREEN_FILTERS); ++i) {
        if (bits >> i & 1) {
            names += (names.empty() ? "" : ", ") + std::string(SCREEN_FILTERS[i].name);
        }
    }
    return names.empty() ? "none" : names;
}

// ── Effects (1.0's S27: an option to turn the particles and effects off; players who turn it off lose the
// effects that warn of an attack too, the owner's call). The engine's effects are units of a few classes (the DTI
// table, config/mt_classes.tsv: uEffect and its subclasses uMhEffect, uMhStageEft, uCameraEffect, and uSimpleEffect,
// uMhSimpleEffect), each drawn by the scene through render(this, cDraw*), virtual slot 12 (+0x30), as the screen filters
// are; their particles (cParticleGenerator*) are drawn from there. Off, that slot of each class's vtable points at
// uFilter's empty render (`bx lr`, 0x00627bd8): the effects still play (their sounds, timing and what they do to the
// game), nothing of them is drawn. The game's code reads the slot from memory at every call, so the change applies at
// once, and On writes the original back. A vtable that holds neither value (another version or region of the game) is
// left alone and logged once. The vtables were found as the filters' (screen-filters.md: slot 5 of a class's vtable is
// its getDTI), USA v1.3.0.
struct EffectClass {
    GameAddr vtable;   // USA v1.3.0's (game_addr.h), as the screen filters'
    GameAddr render;   // its slot 12, as the game has it
    const char* name;  // in the log
};
GameAddr EMPTY_RENDER{0x00627bd8};  // uFilter::render: bx lr
EffectClass EFFECT_CLASSES[] = {
    {0x00e6b990, 0x00affcb4, "uEffect"},
    {0x00e6d12c, 0x00affcb4, "uMhEffect"},
    {0x00e5d8dc, 0x00affcb4, "uMhStageEft"},
    {0x00e5f5e8, 0x00affcb0, "uCameraEffect"},
    {0x00e60168, 0x00339890, "uSimpleEffect"},
    {0x00e618fc, 0x00339890, "uMhSimpleEffect"},
};
int effects_applied = -1;  // (the state written: 1 drawn, 0 left out, -1 not yet)
bool effects_unknown = false;

void EffectsApply(RCtx* ctx) {
    const int want = options.effects ? 1 : 0;
    if (want == effects_applied || effects_unknown) {
        return;
    }
    for (const EffectClass& e : EFFECT_CLASSES) {
        const u32 slot = rd32(ctx, e.vtable + 0x30);
        if (slot != e.render && slot != EMPTY_RENDER) {
            effects_unknown = true;
            LogInfo("effects: {}'s vtable {:08x} holds {:08x} where {:08x} was expected (another version of the game): "
                    "the Effects option does nothing", e.name, u32{e.vtable}, slot, u32{e.render});
            return;
        }
    }
    for (const EffectClass& e : EFFECT_CLASSES) {
        wr32(ctx, e.vtable + 0x30, want ? u32{e.render} : u32{EMPTY_RENDER});
    }
    LogInfo("effects: the game's particle effects {} ({} classes)", want ? "drawn" : "left out", std::size(EFFECT_CLASSES));
    effects_applied = want;
}

// false for a library of another version made without its addresses (EUR v1.1.0 made before 1.0): the vtables EffectsApply
// checks (at the first frame, before single-screen mode's step) don't hold what the port's addresses say, so
// single-screen mode, which calls two of the game's functions, stays off
bool GameFunctionsKnown() { return !effects_unknown; }

/// Once a frame with trace_filters: the filters drawn and skipped over the last second, logged
/// when they change (a filter can draw every other frame, so a frame alone says too little).
void TraceFilters() {
    const double now = EmulatedSeconds();
    if (now - filters_since < 1.0) {
        return;
    }
    if (filters_drawn != filters_logged || filters_skipped != skipped_logged) {
        LogInfo("screen filters at {:.1f} s: {}{}", now, FilterNames(filters_drawn),
                filters_skipped ? " (skipped: " + FilterNames(filters_skipped) + ")" : "");
        filters_logged = filters_drawn;
        skipped_logged = filters_skipped;
    }
    filters_drawn = filters_skipped = 0;
    filters_since = now;
}

// ── The mouse turns the camera (docs/research/camera.md) ──
//
// sMhCamera::turnByInput (0x00bfcfd8; this, input, invert flags) turns the camera's input
// angles by the camera buttons' bits (D-pad, C-stick, the touch screen's camera pad): the
// pitch at input+8 and the yaw at input+0xc, u16 angles (0x10000 = a turn), the pitch kept
// within +-0x3f00. The quest camera (sMhCamera::updatePlayerCamera 0x00c0095c) then eases its
// rig (sMhCamera+0xe40: pitch +0x80/+0x88, yaw +0x84/+0x8c) toward them. The hook adds the
// mouse's turn after the original: to the input angles, and for the main camera
// (input = sMhCamera+0xe80) to the rig as well, so that the turn shows in the same frame
// instead of being eased in.
constexpr u32 CAMERA_INPUT_MAIN = 0xe80;   // sMhCamera: the player camera's input angles
constexpr u32 CAMERA_RIG = 0xe40;          // sMhCamera: its rig
constexpr u32 INPUT_PITCH = 0x08, INPUT_YAW = 0x0c;
constexpr u32 RIG_PITCH = 0x80, RIG_PITCH_NOW = 0x88, RIG_YAW = 0x84, RIG_YAW_NOW = 0x8c;
constexpr int PITCH_LIMIT = 0x3f00;        // the game's own limit, either way
// "camera left" (pad action 0x0800, input bit 6) adds to the yaw, "camera up" (0x2000, bit 2)
// to the pitch: the mouse to the right turns the other way, the mouse up as "camera up"
constexpr float YAW_SIGN = -1.0f, PITCH_SIGN = 1.0f;
constexpr float UNITS_PER_DEGREE = 65536.0f / 360.0f;

std::atomic<double> camera_turn_yaw{0.0}, camera_turn_pitch{0.0};  // degrees not taken yet
std::atomic<s64> camera_hook_ran_at{0};    // steady-clock ns of its last run
float camera_rest_yaw = 0.0f, camera_rest_pitch = 0.0f;  // angle units' fractions left over

s64 SteadyNs() {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

u32 AddPitch(u32 pitch, int delta) {
    const int now = static_cast<s16>(static_cast<u16>(pitch));
    return static_cast<u16>(std::clamp(now + delta, -PITCH_LIMIT, PITCH_LIMIT));
}

// ── The game's state for the app's touch controls (docs/research/game-state.md) ──
//
// Worked out once a frame, after the main loop's frame, from the game's own objects: the area on
// top of sArea's list says where the game is (scene-observable.md); in a town the lobby's
// controller (cLbMain) has a byte that is set while a menu, a talk or the World Map has the
// buttons; in a quest the hunter is sPlayer's unit for this console's player number, a class per
// weapon, and the quest's START menu is the quest HUD's state. Every pointer is checked for the
// heap and every object for its class before a field of it is read, so another version of the
// game, or a moment between areas, reads as "not known" (-1).
constexpr u32 AREA_COUNT = 0x3818, AREA_TABLE = 0x3820;  // sArea: the areas alive, topmost last
constexpr u32 VT_AINIT = 0x00e64d94, VT_AGAMESYS = 0x00e6c100, VT_ADEMO = 0x00e64d5c,
              VT_ANEWGAME = 0x00e6c138, VT_ACONTINUE = 0x00e6c778, VT_AVILLAGE = 0x00e6c170,
              VT_AQUEST = 0x00e655c8, VT_AARENA = 0x00e650bc;  // USA v1.3.0's (UpdateGameState switches on
              // UsaAddress of the scene's vtable); the areas' classes (their vtables)
GameAddr LOBBY{0x00edbe90};          // cLbMain*: the towns' controller (null in quests)
GameAddr VT_CLBMAIN{0x00e6b544};
constexpr u32 LOBBY_BUSY = 0x225;          // u8: 1 while a menu, a talk or the map has the buttons
constexpr u32 LOBBY_PANEL = 0x172d5;       // u8: the touch screen's page (GameState::town_panel)
GameAddr SPLAYER{0x00fb83e8};        // sPlayer*
constexpr u32 SPLAYER_UNITS = 0xa98;       // uPlayer*[4], by player number
constexpr u32 GAME_CONTROL_PLAYER = 0x2f;  // s8: this console's player number
constexpr u32 GAME_CONTROL_NO_UNITS = 0x5a;  // u8: 1 where sPlayer has no units (the towns)
// The game's own "is a menu open" (0x005e7144, asked by the touch panels and the quest HUD): the START
// menu's byte, four window bits beside it, and in a town or a quest a byte of the quest HUD's
GameAddr GAME_MENU{0x0108b9bc};      // (its getter 0x0012580c)
constexpr u32 GAME_MENU_OPEN = 0x04;       // u8: the START menu is up (in towns and quests alike)
constexpr u32 GAME_MENU_WINDOWS = 0x1e;    // u16: bits 0-3
GameAddr HUD_MENU_PANEL{0x01083858}; // u8 (0x00b89288 reads it)
constexpr u32 GAME_CONTROL_MODE = 0x2b;    // u8: 1 a quest, 2 a town, 3 the Arena's equipment
// Whether the weapon is out: a byte of the hunter's state object ([hunter+0xe30], the one camera.md
// calls its input object), which the hunter's virtual 50 (0x00b2a598) sets and 0x00b084d0 tests for 1
// (123 callers; the touch screen's kick is refused with it)
constexpr u32 HUNTER_STATE = 0xe30;
constexpr u32 HUNTER_ACTION = 0x244;       // u16: the hunter's action (its virtual 33)
constexpr u32 STATE_WEAPON_OUT = 0x6f9;    // u8: 1 out, 0 sheathed
// The hunter's class, uWeapon00..14 in the game's weapon numbers (no 05 and 06): the vtables, from
// each class's getDTI (virtual 5) in config/mt_classes.tsv. 4 is both bowguns, 10 the bow.
GameAddr WEAPON_VTABLES[15] = {0x00e6edbc, 0x00e6ef2c, 0x00e6f09c, 0x00e6f20c, 0x00e6f37c, 0, 0,
                                    0x00e6f4ec, 0x00e6f65c, 0x00e6f7cc, 0x00e6f93c, 0x00e6faac,
                                    0x00e6fc1c, 0x00e6fd8c, 0x00e6fefc};
constexpr int WEAPON_BOWGUN = 4, WEAPON_BOW = 10;
// The HUD's parts (HUD_OBJECTS above): each is drawn while it is on the top screen, where the game draws it (its boxes)
// moved by the hooks (hud_edges, the player's offset), in the HUD's 400 pixels centred in a wider picture.
constexpr u64 HUD_PART_FRAMES = 3;         // drawn within this many frames: shown

std::mutex game_state_mutex;
GameState game_state;                      // CurrentGameState(), under the mutex
GameState game_state_logged;               // trace_state: the last state logged
u64 hud_drawn_at[HUD_PART_COUNT] = {};     // frames when each part was last drawn (0 never)
u64 hud_object_drawn_at[HUD_OBJECT_COUNT] = {};  // the same for each object
u64& item_bar_drawn_at = hud_drawn_at[HUD_ITEMS];
constexpr u64 ITEM_BAR_FRAMES = HUD_PART_FRAMES;

void NoteHudObject(int object) {
    hud_object_drawn_at[object] = frames;
    hud_drawn_at[HUD_OBJECTS[object].part] = frames;
}

/// A pointer to a game object in the application heap (or 0).
bool HeapPointer(u32 p) {
    return p >= 0x08000000 && p < 0x10000000 && (p & 3) == 0;
}

/// The local hunter's unit in a quest, or 0: sPlayer's unit for this console's player number, as
/// sPlayer::getPlayer (0x00af9a60) gives it, if its class is one of the weapons'.
u32 LocalHunter(RCtx* ctx, int* weapon) {
    const u32 control = rd32(ctx, GAME_CONTROL);
    const u32 players = rd32(ctx, SPLAYER);
    if (!HeapPointer(control) || !HeapPointer(players) || rd8(ctx, control + GAME_CONTROL_NO_UNITS) == 1) {
        return 0;
    }
    const s8 number = static_cast<s8>(rd8(ctx, control + GAME_CONTROL_PLAYER));
    if (number < 0 || number > 3) {
        return 0;
    }
    const u32 hunter = rd32(ctx, players + SPLAYER_UNITS + 4 * static_cast<u32>(number));
    if (!HeapPointer(hunter)) {
        return 0;
    }
    const u32 vtable = rd32(ctx, hunter);
    for (int i = 0; i < 15; ++i) {
        if (WEAPON_VTABLES[i] != 0 && WEAPON_VTABLES[i] == vtable) {
            *weapon = i;
            return hunter;
        }
    }
    return 0;
}

/// 1 the hunter's weapon is out, 0 sheathed, -1 not known.
int WeaponOut(RCtx* ctx, u32 hunter) {
    const u32 state = rd32(ctx, hunter + HUNTER_STATE);
    if (!HeapPointer(state)) {
        return -1;
    }
    const u8 out = rd8(ctx, state + STATE_WEAPON_OUT);
    return out <= 1 ? out : -1;
}

/// The game's own answer to "is a menu open" (0x005e7144).
bool GameMenuOpen(RCtx* ctx) {
    if (rd8(ctx, GAME_MENU + GAME_MENU_OPEN) != 0 || (rd16(ctx, GAME_MENU + GAME_MENU_WINDOWS) & 0xf) != 0) {
        return true;
    }
    const u32 control = rd32(ctx, GAME_CONTROL);
    const u8 mode = HeapPointer(control) ? rd8(ctx, control + GAME_CONTROL_MODE) : 0;
    return (mode == 1 || mode == 2) && rd8(ctx, HUD_MENU_PANEL) != 0;
}

// The game's Bow Controls: a byte of its options (option n is the byte sGameControl+0x64+n, as 0x002b02fc reads it; the
// bow's code asks option 0x14, 0x00cb40b0 and others), 1: R draws and shoots and X raises the aiming mode, 0: X draws and
// shoots and R aims. Seen on the PC runner with the hunter's actions (trace_state = actions; the test save has 1, and so
// had the RG406V's in 1.0's tests: "R pressed, 0569 until it is let go" was the draw).
constexpr u32 GAME_OPTION_BOW_CONTROLS = 0x64 + 0x14;
bool BowControlsR(RCtx* ctx) {
    const u32 control = rd32(ctx, GAME_CONTROL);
    return HeapPointer(control) && rd8(ctx, control + GAME_OPTION_BOW_CONTROLS) == 1;
}

/// Calls a game function with up to four arguments, the caller's registers and flags kept; returns its r0.
u32 CallGame(RCtx* ctx, u32 function, std::initializer_list<u32> args) {
    u32 regs[16];
    std::copy(std::begin(ctx->r), std::end(ctx->r), regs);
    const u32 flags[4] = {ctx->fn, ctx->fz, ctx->fc, ctx->fv};
    const u32 expect_next = ctx->expect_next;
    ctx->expect_next = 0;
    int i = 0;
    for (const u32 a : args) {
        ctx->r[i++] = a;
    }
    ctx->r[14] = function;  // (any address: the call ends when the function returns)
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

// ── The item bar by touch (the app's swipe on the bar) ──
//
// The hunter's item-bar handler (0x00b15394, from the player's update) turns the bar while L is held and Y or A is
// pressed: it plays sound 7, takes the next pouch slot that holds an item from 0x00b31fa4(hunter, slot, 0 the next
// slot up, A's way, the bar's right / 1 down, Y's, its left) into the selected slot of the hunter's item info
// ([hunter+0xa29c]+0x584) and sets bit 1 (A) or 2 (Y) of +0x589, the bar's turn. The pouch's slots 0-23 hold items,
// 44 is the bar's empty place, "(No Item)", between the last and the first. The touch screen's swipe on the bar
// (0x00ba6b38) takes the same step without L: the strip follows the finger (a swipe to the right brings the item on
// the left, Y's way). The app's swipe takes it here, after the game's frame, one step a frame, under the handler's own
// conditions (the hunter is this console's, not in the states the handler closes the bar in, the quest not ending):
// L is not pressed, so the camera is not turned behind the hunter at each step, as the buttons' way did.
constexpr u32 HUNTER_ITEMS = 0xa29c;        // the hunter's item info*
constexpr u32 ITEMS_SLOT = 0x584;           // u16: the selected pouch slot
constexpr u32 ITEMS_TURN = 0x589;           // u8: bit 1 turned left, bit 2 right (the bar's animation)
GameAddr FN_ITEM_NEXT{0x00b31fa4};    // (hunter, slot, 0 left / 1 right): the next slot with an item
GameAddr FN_IS_LOCAL{0x00d04f6c};     // (hunter): nonzero for this console's hunter
GameAddr FN_PLAY_SOUND{0x00312928};   // (the sound manager, sound)
GameAddr SOUND_MANAGER{0x00fccd6c};   // its pointer
constexpr u32 SOUND_ITEM_TURN = 7;
GameAddr FN_HOLDER_ASK{0x006b3fe0};   // (holder, 5): nonzero, no item now
GameAddr FN_HOLDER_ENDING{0x006b3c84};  // (holder): nonzero, no item now
constexpr u32 STATE_MODE = 0x371;           // u8 of the hunter's state object: 8 and 9, and 6 with
constexpr u32 STATE_MODE_ACTION = 0x372;    //   u16 0x1a here, close the bar; 0 with 0x78 or 0x79 too
constexpr s64 ITEM_STEP_KEEP = 600'000'000; // ns a step the hunter can't take now waits (a swing, a roll)
std::atomic<int> item_steps_asked{0};       // ScrollItemBar: steps not taken yet, > 0 to the right
std::atomic<int> item_pick_asked{-1};       // PickItemSlot: the pouch slot to select, -1 none
std::atomic<s64> item_pick_at{0};           // steady ns it was asked
std::atomic<u32> item_pick_done{0};         // ItemPicked: one more each time a slot was selected
constexpr u32 STATE_POUCH = 0x236;          // the hunter's state: the pouch, (u16 item, u16 count) a slot (gather.cpp)
constexpr u32 POUCH_ITEM_SLOTS = 24;
constexpr u32 BAR_ITEM_SLOTS = 46;          // (the item bar's: the pouch's, then the ammo's and the special items')        // (its items' slots; the ammo's after them)
std::atomic<s64> item_steps_at{0};          // steady ns of the last
int item_test_steps = 0;                    // the item_step option (tests)

/// Whether the hunter's item-bar handler would let the hunter pick an item now.
bool ItemSelectAllowed(RCtx* ctx, u32 hunter) {
    const u32 state = rd32(ctx, hunter + HUNTER_STATE);
    const u32 holder = rd32(ctx, QUEST_HOLDER);
    if (!HeapPointer(state) || !HeapPointer(holder) || CallGame(ctx, FN_IS_LOCAL, {hunter}) == 0) {
        return false;
    }
    const u8 mode = rd8(ctx, state + STATE_MODE);
    const u16 action = rd16(ctx, state + STATE_MODE_ACTION);
    if (mode == 8 || mode == 9 || (mode == 6 && action == 0x1a) || (mode == 0 && (action == 0x78 || action == 0x79))) {
        return false;
    }
    return CallGame(ctx, FN_HOLDER_ASK, {holder, 5}) == 0 && CallGame(ctx, FN_HOLDER_ENDING, {holder}) == 0;
}

// The bar open, as while L is held (its neighbours shown): the handler opens it when L is held or when bit 20 of the
// item info's +0xec is set, and closes it (sound 2) when neither is. HoldItemBarOpen sets the bit from sMhPad's update,
// before the player's, for as long as the app's finger holds the bar.
constexpr u32 ITEMS_FLAGS = 0xec;
constexpr u32 ITEMS_FLAG_OPEN = 0x100000;
std::atomic<bool> item_open_asked{false};   // HoldItemBarOpen
u32 item_open_set = 0;                      // the item info whose bit the hooks set, 0 none
// (the PC's wheel on the item bar: ShowItemBarNeighbours) The bar open the same way, until then (steady ns; 0 none): the
// game's expanded bar, the items on both sides shown, as while L is held and Y or A turns it, without L (which turns the
// camera behind the hunter)
std::atomic<s64> item_open_until{0};

bool ItemOpenTimed() {
    const s64 until = item_open_until.load(std::memory_order_relaxed);
    return until != 0 && SteadyNs() < until;
}

void ItemBarHold(RCtx* ctx) {
    const bool asked = item_open_asked.load(std::memory_order_relaxed) ||
                       (ItemOpenTimed() && item_bar_drawn_at != 0 && frames - item_bar_drawn_at <= ITEM_BAR_FRAMES);
    if (!asked && item_open_set == 0) {
        return;
    }
    int weapon = -1;
    const u32 hunter = asked ? LocalHunter(ctx, &weapon) : 0;
    const u32 items = hunter ? rd32(ctx, hunter + HUNTER_ITEMS) : 0;
    if (item_open_set != 0 && item_open_set != items) {
        // (let go, or another hunter's info now: the bit the hooks set goes, if that info is still a hunter's)
        if (HeapPointer(item_open_set)) {
            wr32(ctx, item_open_set + ITEMS_FLAGS, rd32(ctx, item_open_set + ITEMS_FLAGS) & ~ITEMS_FLAG_OPEN);
        }
        item_open_set = 0;
    }
    if (asked && HeapPointer(items)) {
        wr32(ctx, items + ITEMS_FLAGS, rd32(ctx, items + ITEMS_FLAGS) | ITEMS_FLAG_OPEN);
        item_open_set = items;
    }
}

/// Once a frame (Frame, after the original): one step of the item bar the app asked for, if the hunter can take it.
void ItemBarStep(RCtx* ctx) {
    if (item_test_steps != 0) {
        item_steps_asked += item_test_steps;
        item_steps_at = SteadyNs();
        item_test_steps = 0;
    }
    const int asked = item_steps_asked.load(std::memory_order_relaxed);
    if (asked == 0) {
        return;
    }
    const bool old = SteadyNs() - item_steps_at.load(std::memory_order_relaxed) > ITEM_STEP_KEEP;
    int weapon = -1;
    const u32 hunter = LocalHunter(ctx, &weapon);
    const u32 items = hunter ? rd32(ctx, hunter + HUNTER_ITEMS) : 0;
    const bool bar = item_bar_drawn_at != 0 && frames - item_bar_drawn_at <= ITEM_BAR_FRAMES;
    if (!HeapPointer(items) || !bar || GameMenuOpen(ctx) || !ItemSelectAllowed(ctx, hunter)) {
        if (old) {
            item_steps_asked = 0;  // (not now: dropped once it has waited a moment)
        }
        return;
    }
    const int dir = asked > 0 ? 1 : -1;
    item_steps_asked.fetch_sub(dir, std::memory_order_relaxed);
    const u32 slot = rd16(ctx, items + ITEMS_SLOT);
    // (to the right, A's way: the next slot up, 0x00b31fa4's 0, the turn's bit 1; to the left, Y's: 1, bit 2)
    const u32 next = CallGame(ctx, FN_ITEM_NEXT, {hunter, slot, dir > 0 ? 0u : 1u}) & 0xffff;
    wr16(ctx, items + ITEMS_SLOT, static_cast<u16>(next));
    wr8(ctx, items + ITEMS_TURN, static_cast<u8>(rd8(ctx, items + ITEMS_TURN) | (dir > 0 ? 2 : 4)));
    if (const u32 sound = rd32(ctx, SOUND_MANAGER); sound != 0) {
        CallGame(ctx, FN_PLAY_SOUND, {sound, SOUND_ITEM_TURN});
    }
    if (options.trace_state) {
        LogInfo("item bar: frame {} slot {} -> {} ({})", frames, slot, next, dir > 0 ? "right" : "left");
    }
}

// ── Comforts after jM5557's MH4U QOL mods (github.com/jM5557/MH4U-QOL-Cheats; their "USA v1.1" is this v1.3.0's code) ──
//
// Their code patches change the game's code, which this port runs translated ahead of time: a patch like theirs needs a
// code library made again with it. These do the same from the hooks instead, each behind its option (off unless set),
// with the same tests and the same game calls as their patches. Their patches run inside the hunter's update (at
// 0x00b14a44 and in the input copy at 0x00b1ceec); these run at the end of sMhPad's update, which comes before the
// hunter's in each frame, so the hunter's update sees what they did that same frame.
constexpr u32 SMHPAD_PRESSED = 0x94;           // u32: the buttons pressed this frame (SPAD_HELD's bits)
constexpr u32 SMHPAD_COMMANDS = 0x30c;         // u16: the game's commands held; +4 those pressed this frame (the hunter's
constexpr u32 SMHPAD_COMMANDS_PRESSED = 0x310; //   input takes both from here: 0x00b1ce88)
constexpr u32 SMHPAD_STICK = 0xff0000;         // the held word's circle pad directions
constexpr u32 SMHPAD_FACE_BUTTONS = 0xf000;    // A, B, X and Y
constexpr u32 STATE_REST_MODE = 0x370;         // u8 of the hunter's state object: the mode its actions go back to
constexpr u16 ACTION_NEUTRAL = 0x00, ACTION_NEUTRAL_MOVING = 0x18;  // (mode 0: standing, and walking)
constexpr u16 ACTION_FLEX = 0x57;              // (mode 0) the flex after a drink
constexpr u16 ACTION_SHARPEN = 0x5a;           // (mode 0) sharpening with a whetstone
GameAddr FN_SET_ACTION{0x00b1d764};      // (hunter, mode, 4, 0; a fifth argument on the stack, 0): the mode's
                                               // neutral action, as their patches end the flex or the sharpening
GameAddr FN_FACE_STICK{0x00b3d0d8};      // (hunter): turn to the circle pad (their patch, when it is pushed)
GameAddr FN_AFTER_SET_ACTION{0x00b67070};  // (hunter): their patch's call after FN_SET_ACTION
GameAddr FN_ROLL_REFUSED{0x00b185c8};    // (hunter): nonzero where the hunter can't roll now
GameAddr FN_ROLL{0x00b0d734};            // (hunter): the roll
// The gathering actions (mode 0): carving, gathering, mining and catching bugs (their patch's table of actions)
constexpr u16 GATHER_ACTIONS[] = {0x4d, 0x4e, 0x51, 0x52, 0x53, 0x54, 0x8f, 0x90, 0x94, 0x95, 0x96, 0xa7, 0xa8, 0xa9, 0xaa, 0xab, 0xac};
bool qol_gathering = false;     // the hunter was gathering with a button held (their patch's first flag)
bool qol_gather_again = false;  // a held button was taken as a press after a gathering (their second flag)
u8 qol_gather_rest_mode = 0;    // the rest mode while it gathered (their third byte)
bool qol_rewards_logged = false;

/// A game call with a fifth argument: four in registers and one in a word of stack below the caller's (the stack
/// pointer put back afterwards).
u32 CallGame5(RCtx* ctx, u32 function, std::initializer_list<u32> args, u32 fifth) {
    const u32 sp = ctx->r[13];
    ctx->r[13] = sp - 8;
    wr32(ctx, sp - 8, fifth);
    const u32 result = CallGame(ctx, function, args);
    ctx->r[13] = sp;
    return result;
}

bool GatherAction(u16 action) {
    return std::find(std::begin(GATHER_ACTIONS), std::end(GATHER_ACTIONS), action) != std::end(GATHER_ACTIONS);
}

/// "Hold A to Carve, Gather, Mine, Catch Bugs": while a gathering action runs, and the frame it ends, the commands held
/// count as pressed, so a held A starts the next one at once; if that press started anything but a gathering or the
/// neutral actions, the next frame sends the hunter back to its neutral action (both as their patch does).
void QolHoldGather(RCtx* ctx, u32 pad, u32 hunter, u32 state) {
    const u8 mode = rd8(ctx, state + STATE_MODE);
    const u16 action = rd16(ctx, state + STATE_MODE_ACTION);
    if (qol_gather_again) {
        qol_gather_again = false;
        if (mode != 0 || (action != ACTION_NEUTRAL && action != ACTION_NEUTRAL_MOVING && !GatherAction(action))) {
            qol_gathering = false;
            CallGame5(ctx, FN_SET_ACTION, {hunter, qol_gather_rest_mode, 4, 0}, 0);
            LogInfo("qol: the held button started action {:02X} mode {}, not a gathering: back to neutral", action, mode);
            return;
        }
    }
    const u16 held = rd16(ctx, pad + SMHPAD_COMMANDS);
    if ((held & 0x3fc) == 0 || mode != 0) {
        qol_gathering = false;
        return;
    }
    if (action == ACTION_NEUTRAL || action == ACTION_NEUTRAL_MOVING) {
        if (qol_gathering) {
            wr16(ctx, pad + SMHPAD_COMMANDS_PRESSED, rd16(ctx, pad + SMHPAD_COMMANDS_PRESSED) | held);
            qol_gather_again = true;
        }
    } else if (GatherAction(action)) {
        if (!qol_gathering) {
            LogInfo("qol: gathering (action {:02X}) with a button held", action);
        }
        qol_gathering = true;
        qol_gather_rest_mode = rd8(ctx, state + STATE_REST_MODE);
        wr16(ctx, pad + SMHPAD_COMMANDS_PRESSED, rd16(ctx, pad + SMHPAD_COMMANDS_PRESSED) | held);
    } else {
        qol_gathering = false;
    }
}

/// "Interruptable Flex" and "Whetstone Sharpening Cancel": the flex after a drink ends when the circle pad is pushed or
/// A, B, X or Y is pressed (not while L is held), and sharpening ends when B is pressed, with a roll where the hunter
/// can roll. The drink's effect has already been given when the flex starts.
void QolCancel(RCtx* ctx, u32 pad, u32 hunter, u32 state) {
    if (rd8(ctx, state + STATE_MODE) != 0) {
        return;
    }
    const u16 action = rd16(ctx, state + STATE_MODE_ACTION);
    const bool flex = options.qol_flex_cancel && action == ACTION_FLEX;
    const bool sharpen = options.qol_sharpen_cancel && action == ACTION_SHARPEN;
    if (!flex && !sharpen) {
        return;
    }
    const u32 held = rd32(ctx, pad + SPAD_HELD);
    const u32 pressed = rd32(ctx, pad + SMHPAD_PRESSED);
    const bool go = flex ? (held & SMHPAD_STICK) != 0 || ((held & 0x100) == 0 && (pressed & SMHPAD_FACE_BUTTONS) != 0)
                         : (pressed & 0x4000) != 0;  // (L 0x100, B 0x4000)
    if (!go) {
        return;
    }
    if (held & SMHPAD_STICK) {
        CallGame(ctx, FN_FACE_STICK, {hunter});
    }
    CallGame5(ctx, FN_SET_ACTION, {hunter, rd8(ctx, state + STATE_REST_MODE), 4, 0}, 0);
    CallGame(ctx, FN_AFTER_SET_ACTION, {hunter});
    bool rolled = false;
    if (sharpen && CallGame(ctx, FN_ROLL_REFUSED, {hunter}) == 0) {
        CallGame(ctx, FN_ROLL, {hunter});
        rolled = true;
    }
    LogInfo("qol: {} ended{}", flex ? "the flex" : "the sharpening", rolled ? " with a roll" : "");
}

/// Once a frame, at the end of sMhPad's update: the comforts that are on, for this console's hunter in a quest.
void QolPadStep(RCtx* ctx, u32 pad) {
    if (!options.qol_hold_gather) {
        qol_gathering = qol_gather_again = false;
    }
    if (!options.qol_hold_gather && !options.qol_flex_cancel && !options.qol_sharpen_cancel) {
        return;
    }
    int weapon = -1;
    const u32 hunter = LocalHunter(ctx, &weapon);
    const u32 state = hunter ? rd32(ctx, hunter + HUNTER_STATE) : 0;
    if (!HeapPointer(state) || CallGame(ctx, FN_IS_LOCAL, {hunter}) == 0) {
        qol_gathering = qol_gather_again = false;
        return;
    }
    if (options.qol_hold_gather) {
        QolHoldGather(ctx, pad, hunter, state);
    }
    QolCancel(ctx, pad, hunter, state);
}

// "No Time Limit on Rewards Screen": the rewards screen's update (0x00acccd0, called by 0x0065c590 with the object at
// REWARDS_SCREEN) in its states 1 and 2 (+4) gathers the frame's delta at +0x18, and each whole unit takes one off the
// countdown at +0x14 (1/60 s units: 10800 is the 180 the screen shows). Their patch skips the gathering; here the
// countdown is held at a value in the middle of its second, set before the game's frame and put back after it, so the
// one or two units a frame takes off never change the number shown (held on the second's edge, it showed 180 and 179
// in turns on the RG406V).
GameAddr REWARDS_SCREEN{0x00ef32b4};  // the rewards screen's object*
constexpr u32 REWARDS_STATE = 0x04;   // s8
constexpr u32 REWARDS_LEFT = 0x14;    // s32: the countdown
constexpr u32 REWARDS_PART = 0x18;    // f32: the part of a unit gathered
std::int32_t qol_rewards_value = 0;   // the value it is held at (qol_rewards_logged: holding)

bool QolRewardsHold(RCtx* ctx, u32* screen, u32* left, u32* part) {
    if (!options.qol_rewards_no_limit) {
        qol_rewards_logged = false;
        return false;
    }
    *screen = rd32(ctx, REWARDS_SCREEN);
    const s8 state = HeapPointer(*screen) ? static_cast<s8>(rd8(ctx, *screen + REWARDS_STATE)) : 0;
    if (state != 1 && state != 2) {
        qol_rewards_logged = false;
        return false;
    }
    const std::int32_t now = static_cast<std::int32_t>(rd32(ctx, *screen + REWARDS_LEFT));
    if (!qol_rewards_logged) {
        qol_rewards_value = now >= 90 ? now - now % 60 - 30 : now;
    }
    if (now != qol_rewards_value) {
        wr32(ctx, *screen + REWARDS_LEFT, static_cast<u32>(qol_rewards_value));
    }
    *left = static_cast<u32>(qol_rewards_value);
    *part = rd32(ctx, *screen + REWARDS_PART);
    return true;
}

void QolRewardsKeep(RCtx* ctx, u32 screen, u32 left, u32 part) {
    if (rd32(ctx, REWARDS_SCREEN) != screen) {
        return;
    }
    const s8 state = static_cast<s8>(rd8(ctx, screen + REWARDS_STATE));
    const std::int32_t now = static_cast<std::int32_t>(rd32(ctx, screen + REWARDS_LEFT));
    // (only the countdown's own step is undone: a new state or a fresh countdown is left alone)
    if ((state != 1 && state != 2) || now > static_cast<std::int32_t>(left) ||
        (now == static_cast<std::int32_t>(left) && rd32(ctx, screen + REWARDS_PART) == part)) {
        return;
    }
    wr32(ctx, screen + REWARDS_LEFT, left);
    wr32(ctx, screen + REWARDS_PART, part);
    if (!qol_rewards_logged) {
        qol_rewards_logged = true;
        LogInfo("qol: the rewards screen's countdown held at {}", static_cast<std::int32_t>(left));
    }
}

// ── "Send to Item Box" sends every reward at once (Alfonso's idea for MHGU, S43; the same in both ports) ──
//
// The rewards screen (REWARDS_SCREEN, its update 0x00acccd0) shows the quest's rewards in its states 1 and 2 (+4: the
// main list at +0x4a, the second at +0x10a; 48 slots of {u16 item, s16 count}, 8 a row). In each, sub-state 1 (+5) is
// its menu, Take Items / Send to Item Box / Sell Items & Exit (the cursor +6, 0..2); A there sets the sub-state to the
// cursor + 2 (0x00acd660), so 3 is Send to Item Box: from then on each A sends the reward under the cursor (+0x1ca
// column, +0x1cb row) to the item box (0x00acd968):
//   0x00af7954([0x00fb83e8]) is not 0 (nothing happens otherwise);
//   n = 0x00c1daa0(box, box + 0x5c); fits = 0x00c20540(box, item, box + 0x1ba, n), with box = [0x00fcf7ec];
//   an item whose entry in the item table (0x00f029e4, 20 bytes each) has bit 0x10 of +2: 0x00abfbe8(screen, slot);
//   else, if it fits: 0x00ab8b9c(screen, item), then left = 0x00c1ea00(box, item, count, out): 0 the slot is cleared,
//   else its count becomes left; if it does not fit: sound 3 and the slot stays;
//   sound 0x1f, and once 0x00ab4b10(screen, 0 / 1) says the list is empty: sub-state 1, cursor 2 (+9 = 1, redraw).
// Here, after the game's frame that entered sub-state 3, that same step runs for every slot of the list, in order, with
// the game's own calls (the box's room, what does not fit stays in the list, the item's own handling for those with bit
// 0x10), and the sound once. Emptied, the screen goes back to its menu as after the last A; with rewards left (the box
// full for them) it stays in Send to Item Box, as the game leaves it, so they can be seen and taken another way. The
// same writes the game makes: the box and the save change exactly as with one A a reward. jM5557's "Send All Rewards To
// Item Box (Hold X+Y)" code mod showed where this lives; this runs the game's own step instead.
//
// The Palico's lists too (1.0.1, Dark_Light's "Hacia el Baúl" in #suggestions: "se olvidó del gatito"). After the
// hunter's lists the screen shows the items the Palicos gathered, each list a state of its own with the same menu
// (0x00ad1094 picks the next state: 3 when the quest's holder [0x00fbeffc] has a count at +0xe553, 4 when +0xf2ac's low
// byte and the counts at +0xe556 or +0xe557 say so); their lists are in the quest's holder, not in the screen:
//   state 3, "Palico Items": 8 slots at holder + 0xe2e6, the cursor's column (+0x1ca) the slot. Its step (0x00ace0b0):
//     nothing when 0x00af7954 says there is nobody; the box's room and fit as above; an item with bit 0x10 of its
//     table entry: 0x00abfbe8(screen, slot); else, if it fits, 0x00c1ea00(box, item, count, out) (no 0x00ab8b9c here),
//     the slot cleared or left with what did not go in; if it does not fit: sound 3;
//   state 4: 32 slots at holder + 0xe386 (column + 8 x row, +0x1cb). Its step (0x00ace8dc) has no hunter check and calls
//     0x00ab8b9c(screen, item) before the box's add, as the hunter's lists do.
// Each then plays sound 0x1f, and once all its slots are empty (the step looks at every one) sets sub-state 1 and the
// cursor to 2, and +9 = 1 (redraw). The same step runs here for each slot, as for the hunter's lists.
constexpr u32 REWARDS_SUBSTATE = 0x05;     // s8: 1 the menu, 2 Take Items, 3 Send to Item Box, 4 Sell Items & Exit
constexpr u32 REWARDS_CURSOR = 0x06;       // s8: the menu's row
constexpr u32 REWARDS_REDRAW = 0x09;       // u8: 1 the screen's parts are laid out again
constexpr u32 REWARDS_LIST_MAIN = 0x4a, REWARDS_LIST_SECOND = 0x10a;  // 48 x {u16 item, s16 count}
constexpr u32 REWARDS_SLOTS = 48;
constexpr s8 REWARDS_SEND_TO_BOX = 3;
// (the game's addresses through GameAddr, listed in config/port_addresses.txt: they map in the other versions too)
const GameAddr& REWARDS_HUNTERS = SPLAYER;     // sPlayer*: FN_REWARDS_HAS_HUNTER(it) is 0 when there is nobody to give items to
GameAddr FN_REWARDS_HAS_HUNTER{0x00af7954};
GameAddr ITEM_BOX_OWNER{0x00fcf7ec};           // the item box's owner*
GameAddr FN_BOX_ROOM{0x00c1daa0};              // (box, box + 0x5c)
GameAddr FN_BOX_FITS{0x00c20540};              // (box, item, box + 0x1ba, room): 0 it does not fit
GameAddr FN_BOX_ADD{0x00c1ea00};               // (box, item, count, out*): what did not go in
GameAddr ITEM_TABLE{0x00f029e4};               // 20 bytes an item; +2 bit 0x10: an item the screen handles itself
GameAddr FN_REWARD_SPECIAL{0x00abfbe8};        // (screen, slot*)
GameAddr FN_REWARD_TAKEN{0x00ab8b9c};          // (screen, item)
GameAddr FN_REWARDS_EMPTY{0x00ab4b10};         // (screen, 0 main / 1 second): 1 the list is empty
constexpr u32 SOUND_REWARD_SENT = 0x1f;
// (the Palico's lists, in the quest's holder: QUEST_HOLDER)
constexpr u32 PALICO_ITEMS = 0xe2e6, PALICO_ITEMS_SLOTS = 8;            // state 3, "Palico Items"
constexpr u32 PALICO_SECOND = 0xe386, PALICO_SECOND_SLOTS = 32;         // state 4
u32 rewards_sent_screen = 0;  // the screen whose Send to Item Box was handled (0: none since it was left)

/// A list's step for every slot (Send to Item Box), with the game's own calls in the game's order: `taken` calls
/// FN_REWARD_TAKEN before the box's add (the hunter's lists and the Palico's second, not the Palico Items list).
/// Counts into sent (went in, wholly or partly), kept (still in the list) and special (the item's own handling).
void SendListToBox(RCtx* ctx, u32 screen, u32 list, u32 slots, bool taken, int& sent, int& kept, int& special) {
    // 0x00c1ea00's out* is a place in its caller's frame: a block below the guest's stack, the pointer put back after
    const u32 sp = ctx->r[13];
    const u32 out = (sp - 0x200) & ~7u;
    ctx->r[13] = out;
    for (u32 i = 0; i < slots; ++i) {
        const u32 slot = list + 4 * i;
        const u16 item = rd16(ctx, slot);
        if (item == 0) {
            continue;
        }
        const u32 room = CallGame(ctx, FN_BOX_ROOM, {rd32(ctx, ITEM_BOX_OWNER), rd32(ctx, ITEM_BOX_OWNER) + 0x5c});
        const u32 box = rd32(ctx, ITEM_BOX_OWNER);
        const u32 fits = CallGame(ctx, FN_BOX_FITS, {box, item, box + 0x1ba, room});
        if (rd8(ctx, ITEM_TABLE + 20u * item + 2) & 0x10) {
            CallGame(ctx, FN_REWARD_SPECIAL, {screen, slot});
            ++special;
            continue;
        }
        if (fits == 0) {
            ++kept;
            continue;
        }
        if (taken) {
            CallGame(ctx, FN_REWARD_TAKEN, {screen, item});
        }
        const s16 count = static_cast<s16>(rd16(ctx, slot + 2));
        const u32 left =
            CallGame(ctx, FN_BOX_ADD, {rd32(ctx, ITEM_BOX_OWNER), item, static_cast<u32>(static_cast<s32>(count)), out});
        if (left == 0) {
            wr16(ctx, slot, 0);
            wr16(ctx, slot + 2, 0);
        } else {
            wr16(ctx, slot + 2, static_cast<u16>(left));
            ++kept;
        }
        ++sent;
    }
    ctx->r[13] = sp;
}

void QolRewardsSendAll(RCtx* ctx) {
    const u32 screen = rd32(ctx, REWARDS_SCREEN);
    const s8 state = HeapPointer(screen) ? static_cast<s8>(rd8(ctx, screen + REWARDS_STATE)) : 0;
    const s8 sub = (state >= 1 && state <= 4) ? static_cast<s8>(rd8(ctx, screen + REWARDS_SUBSTATE)) : 0;
    if (options.trace_state) {  // (which of the screen's states a quest's end goes through)
        static s8 seen_state = 0, seen_sub = 0;
        const s8 any_sub = HeapPointer(screen) ? static_cast<s8>(rd8(ctx, screen + REWARDS_SUBSTATE)) : 0;
        if (state != seen_state || any_sub != seen_sub) {
            LogInfo("rewards screen: state {} sub-state {} (frame {})", state, any_sub, frames);
            seen_state = state, seen_sub = any_sub;
        }
    }
    if (sub != REWARDS_SEND_TO_BOX) {
        rewards_sent_screen = 0;  // (left: choosing it again runs again)
        return;
    }
    if (!options.rewards_send_all || rewards_sent_screen == screen) {
        return;
    }
    // (the hunter's lists and the Palico Items list do nothing with nobody to give items to; the Palico's second does
    // not ask, as the game's own step)
    const bool palico = state >= 3;
    if (state != 4 && CallGame(ctx, FN_REWARDS_HAS_HUNTER, {rd32(ctx, REWARDS_HUNTERS)}) == 0) {
        return;
    }
    const u32 holder = rd32(ctx, QUEST_HOLDER);
    if (palico && !HeapPointer(holder)) {
        return;
    }
    rewards_sent_screen = screen;
    const u32 list = state == 1   ? screen + REWARDS_LIST_MAIN
                     : state == 2 ? screen + REWARDS_LIST_SECOND
                     : state == 3 ? holder + PALICO_ITEMS
                                  : holder + PALICO_SECOND;
    const u32 slots = state <= 2 ? REWARDS_SLOTS : state == 3 ? PALICO_ITEMS_SLOTS : PALICO_SECOND_SLOTS;
    int sent = 0, kept = 0, special = 0;
    SendListToBox(ctx, screen, list, slots, state != 3, sent, kept, special);
    if (sent + special > 0) {
        CallGame(ctx, FN_PLAY_SOUND, {rd32(ctx, SOUND_MANAGER), SOUND_REWARD_SENT});
    }
    bool empty;
    if (palico) {  // (the Palico's steps look at every slot of their list themselves)
        empty = true;
        for (u32 i = 0; i < slots && empty; ++i) empty = rd16(ctx, list + 4 * i) == 0;
    } else {
        empty = CallGame(ctx, FN_REWARDS_EMPTY, {screen, state == 1 ? 0u : 1u}) != 0;
    }
    if (empty) {
        wr8(ctx, screen + REWARDS_SUBSTATE, 1);
        wr8(ctx, screen + REWARDS_CURSOR, 2);
    }
    wr8(ctx, screen + REWARDS_REDRAW, 1);
    static constexpr const char* lists[] = {"", "main", "second", "Palico Items", "Palico's second"};
    LogInfo("qol: Send to Item Box sent {} rewards at once ({} handled by the game's own step), {} left in the {} list{}",
            sent, special, kept, lists[state], empty ? ": back to the menu" : "");
}

// ── The supply box without the wait between items (1.0.2, S21: as the MHGU port has it) ──
//
// The supply box is the quest's holder's ([0x00fbeffc], QUEST_HOLDER): 40 slots of {u16 item, s16 count} at +0xdf66
// (row r and column c: slot 8r + c), the cursor's column and row at +0xe007 and +0xe008, and +0xe009 = 1 lays the
// window out again. Three timers in 1/60 s, each above 0 taken down by the frame's SMAIN_DELTA in the box's update
// (0x006a14c4, which the quest HUD runs while its +0x1be is set, in HUD_BOX): +0xe00c the wait for the host's answer,
// +0xe010 the box opening (20, from 0x006a1b44 as the hunter opens it) and +0xe014 the taken item's flight to the
// pouch. While any of them is above 0 the box's input step (0x0069f2c4) does nothing at all: no cursor, no A, no B.
//   - Alone (or a quest with flag 0x40000000): A on a slot asks the pouch's room (0x005e59cc); a count that doesn't fit
//     gets sound 3 and nothing else. Else +0xe00c = 0 and +0xe014 = 30, the flight starts (0x006a631c), the item goes
//     into the pouch (0x00b6d484), sound 9, the slot is emptied and +0xe009 = 1.
//   - Online: A on a slot not yet taken (+0xe018's bit) sends the request to the host (0x006ad66c), +0xe00c = 1800.
//     The host (0x006ad448, a request) marks the slot taken and answers everyone with it, or with 0xff when someone had
//     it first. The one who asked (0x006ad448, the answer) gets the item into the pouch and, with the box open, sound 9,
//     the flight and +0xe014 = 30; every console takes the host's taken slots and +0xe00c = 1.
// When +0xe014 runs out the update sets it to 0 and +0xe009 = 1 (0x006a1540), and the next press counts: that flight,
// half a second after every item, was the wait between items. Here, with the box open, a flight under way is left with
// 1/1024 to go before the game's frame: the box's update ends it in that frame, as it ends every flight, and the input
// step takes the next press. What is taken, the pouch's room, each item's limit, the requests and the host's answers
// online, and the waits for the opening and for the host, stay the game's. Memory only (the code library's id doesn't
// change): the game's addresses here are QUEST_HUD and QUEST_HOLDER. supply_box_wait = on (tests) leaves the flight.
constexpr u32 SUPPLY_SLOTS = 0xdf66, SUPPLY_SLOT_COUNT = 40;  // holder: {u16 item, s16 count}
constexpr u32 SUPPLY_FLIGHT = 0xe014;                          // holder: f32, the item's flight to the pouch (1/60 s)
constexpr float SUPPLY_FLIGHT_START = 30.0f;                    // (what 0x0069f47c and 0x006ad51c set)
constexpr float SUPPLY_FLIGHT_LAST = 1.0f / 1024;
constexpr u32 HUD_BOX_OPEN = 0x1be;                             // u8: the quest HUD runs the box's update
float supply_flight_seen = 0;  // +0xe014 after the last step: a larger one is a new item
u32 supply_taken = 0;          // the items taken since the box opened (trace_state's lines)
s64 supply_taken_ns = 0;       // when the last one was seen

void SupplyBoxStep(RCtx* ctx) {
    const u32 holder = rd32(ctx, QUEST_HOLDER);
    if (rd8(ctx, QUEST_HUD + HUD_STATE) != HUD_BOX || rd8(ctx, QUEST_HUD + HUD_BOX_OPEN) == 0 || !HeapPointer(holder)) {
        supply_flight_seen = 0, supply_taken = 0;
        return;
    }
    const float flight = ReadF32(ctx, holder + SUPPLY_FLIGHT);
    if (!(flight > 0.0f && flight <= SUPPLY_FLIGHT_START)) {  // (none under way; NaN or another value: not touched)
        supply_flight_seen = 0;
        return;
    }
    const bool taken = flight > supply_flight_seen;
    const bool cut = !options.supply_box_wait && flight > SUPPLY_FLIGHT_LAST;
    if (cut) {
        WriteF32(ctx, holder + SUPPLY_FLIGHT, SUPPLY_FLIGHT_LAST);
    }
    supply_flight_seen = cut ? SUPPLY_FLIGHT_LAST : flight;
    if (taken && options.trace_state) {
        u32 left = 0;
        for (u32 i = 0; i < SUPPLY_SLOT_COUNT; ++i) left += rd16(ctx, holder + SUPPLY_SLOTS + 4 * i) != 0;
        const s64 now = SteadyNs();
        const s64 since = ++supply_taken > 1 ? (now - supply_taken_ns) / 1000000 : 0;
        LogInfo("supply box: item {} taken (frame {}, {} ms after the last), {} slots with items; {}", supply_taken, frames,
                since, left, cut ? "its flight cut short" : "the game's flight");
        supply_taken_ns = now;
    }
}

// ── The installed DLC in every save (1.0.1, the owner's call: every save gets the DLC the player installed) ──
//
// The game asks the system about its add-on content title (am:app, then the NCCH archive: the DLC the player imported,
// mh4n fs/dlc_titles.h) only for a save whose flag 0xFE or 0xFF is set: 0x005daeb4 tests 0x00c1d860(save, 0xFE), then
// (save, 0xFF), and leaves the add-on content alone without either. 0x00c1d860(object, n) is bit n & 31 of the word at
// object + 0x30 + (n >> 5) * 4, and the save object is [0x00fcf7ec] (ITEM_BOX_OWNER). On the console the game's DLC
// menu sets the flags after an online step (frd:u RequestGameAuthentication) that no emulator answers, so a save that
// never got DLC on a console never asks, whatever is installed. The flags are the save's "system" file's (shared by
// the hunters). The order at a boot (the PC runner, build/save_hr): the boot's load of the system file in aGameSys at
// frame 9, the title screen's area from frame 27 (20 with --io-latency none), the title's own load of it again at
// frame 61 (40), and the question at frame ~180, before any hunter is chosen.
// dlc_flags (on unless "off", read at the start): with the game's add-on content title installed and readable
// (Platform::DlcInstalled), from the title screen's first frame on, whenever neither flag is set (the save's, or a
// load of a save without it), flag 0xFE is set in memory, before the game's frame. The first time in a run the save
// is copied to save_backups first (Platform::BackUpSave, where an import keeps the save it replaces) and one line
// says so; the game itself writes the flag into the save the next time it saves. A save that has the flag is neither
// copied nor logged. Without the copy (a save folder that can't be reached, no save yet) the flag is left clear in
// that run. 0xFF is left as it is: the game takes either. Why in memory and not answered at the check: the getter is
// one of the game's functions, and a hook point there would change the code library (config/hooks.txt is one of the
// files of its id). The community's cheat writes the same bit (the 4u-dlc test).
constexpr u32 SAVE_FLAG_WORDS = 0x30;    // u32[]: the save object's flags, bit n & 31 of word n >> 5
constexpr u32 DLC_FLAG = 0xfe, DLC_FLAG_OTHER = 0xff;  // (the DLC menu's two; the game asks with either)
int dlc_installed = -1;                  // Platform::DlcInstalled(), asked once (-1: not yet)
int dlc_flags_phase = 0;                 // 0 before the title screen, 1 from its first frame on
std::string dlc_flags_backup;            // the copy of the save made this run (empty: none yet)
bool dlc_flags_failed = false;           // the copy could not be made: the flag is left alone this run
u32 dlc_flags_set = 0;                   // how many times the flag was set this run (a load clears it again)

u32 TopAreaScene(RCtx* ctx) {  // (UsaAddress of the vtable of the area on top, as UpdateGameState works it out; 0)
    const u32 areas = rd32(ctx, SAREA_INSTANCE);
    const u32 count = HeapPointer(areas) ? rd32(ctx, areas + AREA_COUNT) : 0;
    const u32 top = count >= 1 && count <= 8 ? rd32(ctx, areas + AREA_TABLE + 4 * (count - 1)) : 0;
    return HeapPointer(top) ? UsaAddress(rd32(ctx, top)) : 0;
}

void DlcFlagsStep(RCtx* ctx) {
    static_assert(DLC_FLAG >> 5 == DLC_FLAG_OTHER >> 5);
    const bool wanted = options.dlc_flags && !dlc_flags_failed && dlc_installed != 0;
    if (!wanted && !options.trace_state) {
        return;
    }
    const u32 scene = TopAreaScene(ctx);
    if (dlc_flags_phase == 0 && scene != VT_ADEMO && !options.trace_state) {
        return;  // (before the title screen nothing of the game's is read but sArea's list)
    }
    const u32 save = rd32(ctx, ITEM_BOX_OWNER);
    const u32 word = save + SAVE_FLAG_WORDS + (DLC_FLAG >> 5) * 4;
    const u32 flags = HeapPointer(save) ? rd32(ctx, word) : 0;
    const u32 bit = 1u << (DLC_FLAG & 31), other = 1u << (DLC_FLAG_OTHER & 31);
    if (options.trace_state) {  // (the two flags as the areas change: where a save's come from)
        static u32 seen_scene = 1, seen_flags = 1;
        const u32 shown = HeapPointer(save) ? (flags & (bit | other)) >> (DLC_FLAG & 31) : 4;
        if (scene != seen_scene || shown != seen_flags) {
            const char* fe = shown == 4 ? "-" : (shown & 1) ? "on" : "off";
            const char* ff = shown == 4 ? "-" : (shown & 2) ? "on" : "off";
            LogInfo("dlc flags: area {:08X}, 0xFE {} 0xFF {} (frame {})", scene, fe, ff, frames);
            seen_scene = scene, seen_flags = shown;
        }
    }
    if (!wanted || !HeapPointer(save) || (dlc_flags_phase == 0 && scene != VT_ADEMO)) {
        return;
    }
    if (dlc_installed < 0) {
        dlc_installed = P().DlcInstalled() ? 1 : 0;
        if (dlc_installed == 0) return;
    }
    dlc_flags_phase = 1;  // (from the title screen's first frame on: the boot's load of the save is done)
    if ((flags & (bit | other)) != 0) {
        return;  // the save's own flag, or the one set here
    }
    if (dlc_flags_backup.empty()) {
        std::string error;
        dlc_flags_backup = P().BackUpSave("dlc-flags", &error);
        if (dlc_flags_backup.empty()) {
            dlc_flags_failed = true;
            LogInfo("dlc flags: the save was not copied ({}), so its DLC flag is left as it is in this run", error);
            return;
        }
    }
    wr32(ctx, word, flags | bit);
    if (dlc_flags_set++ == 0) {
        LogInfo("dlc flags: the save had no DLC flag: flag 0xFE set, so the game uses the installed DLC (it keeps the "
                "flag in the save when it saves); the save as it was is in {}", dlc_flags_backup);
    } else if (options.trace_state) {
        LogInfo("dlc flags: flag 0xFE set again (a save without it loaded again, frame {})", frames);
    }
}

std::string FormatGameState(const GameState& s) {
    constexpr const char* places[] = {"other", "town", "quest"};
    std::string text = fmt::format("place {}{} menu {} weapon {} drawn {} action {:04X} ranged {}{} item bar ",
                                   s.place < 0 ? "-" : places[s.place], s.front_end ? " (the front end)" : "",
                                   s.menu, s.weapon, s.weapon_drawn,
                                   static_cast<u16>(s.action), s.ranged,
                                   s.ranged == 1 ? (s.bow_type ? " (R draws)" : " (X draws)") : "");
    if (s.item_bar_shown == 1) {
        text += fmt::format("at {:.3f} {:.3f} {:.3f} {:.3f}", s.item_bar[0], s.item_bar[1], s.item_bar[2],
                            s.item_bar[3]);
    } else {
        text += s.item_bar_shown == 0 ? "not shown" : "-";
    }
    return text;
}

/// Once a frame (Frame, after the original): CurrentGameState's copy.
void UpdateGameState(RCtx* ctx) {
    GameState s;
    bool quest_rewards = false;
    s.frame = rd32(ctx, FRAMES_SUBMITTED);
    const u32 areas = rd32(ctx, SAREA_INSTANCE);
    const u32 count = HeapPointer(areas) ? rd32(ctx, areas + AREA_COUNT) : 0;
    const u32 top = count >= 1 && count <= 8 ? rd32(ctx, areas + AREA_TABLE + 4 * (count - 1)) : 0;
    const u32 scene = HeapPointer(top) ? rd32(ctx, top) : 0;
    bool hold = false;  // between areas: the menu as it was
    switch (UsaAddress(scene)) {  // (the cases are USA v1.3.0's vtables)
    case VT_AVILLAGE: {
        s.place = GameState::PLACE_TOWN;
        const u32 lobby = rd32(ctx, LOBBY);
        if (HeapPointer(lobby) && rd32(ctx, lobby) == VT_CLBMAIN) {
            s.town_panel = rd8(ctx, lobby + LOBBY_PANEL);
            // The lobby's byte stays 1 after a gesture is done and the Gestures menu closed, until the hunter moves:
            // not a menu. Only on that way out of the touch screen's three menus (Guild Cards 5, Gestures 8, Friends
            // 11, back to the map 2 or Hunters for Hire 18) is the byte taken as stale, until it drops; a talk, the
            // item box or a shop set it from the map and are menus as before (docs/research/game-state.md).
            // (the way out passes a page 1 for a frame: whether one of the three was up since the page was last at rest)
            static bool from_menu = false;
            static bool busy_stale = false;
            const bool busy = rd8(ctx, lobby + LOBBY_BUSY) != 0;
            const int panel = s.town_panel;
            const bool rest = panel == 2 || panel == 18;
            if (panel == 5 || panel == 8 || panel == 11) from_menu = true;
            if (!busy || !rest) busy_stale = false;
            if (rest) {
                if (from_menu && busy) busy_stale = true;
                from_menu = false;
            }
            s.menu = (busy && !busy_stale) || GameMenuOpen(ctx) ? 1 : 0;
        }
        break;
    }
    case VT_AQUEST: {
        s.place = GameState::PLACE_QUEST;
        const u8 hud = rd8(ctx, QUEST_HUD + HUD_STATE);
        // The quest's end: its sequence's stage (0 while the quest runs and through the wait after it, 1 the "Quest
        // Complete" stamp, 2 the Guild's crest) is 3 once the rewards are up (Quest Rewards and the Reward Box, the
        // item box beside them, the sale): the game's windows have the buttons until the area goes
        const u32 end_stage = rd32(ctx, top + AQUEST_END_STAGE);
        const bool rewards = end_stage >= AQUEST_END_REWARDS && end_stage < 0x100;
        quest_rewards = rewards;
        // (not the helpers' talks that come up by themselves in a hunt, as the Caravaneer's: the hunt's
        // layout has A and B for them, and nothing found tells them apart from the hunt yet)
        s.menu = hud == HUD_MENU_OPENING || hud == HUD_MENU || hud == HUD_BOX_OPENING || hud == HUD_BOX ||
                         hud == HUD_DELIVERY_OPENING || hud == HUD_DELIVERY || GameMenuOpen(ctx) || rewards ? 1 : 0;
        if (options.trace_state) {
            static u32 end_logged = 0;
            if (end_stage != end_logged) {
                LogInfo("state: frame {} the quest's end at stage {}{}", s.frame, end_stage, rewards ? " (the rewards)" : "");
                end_logged = end_stage;
            }
        }
        int weapon = -1;
        if (const u32 hunter = LocalHunter(ctx, &weapon)) {
            s.weapon = weapon;
            s.ranged = weapon == WEAPON_BOW ? 1 : weapon == WEAPON_BOWGUN ? 2 : 0;
            s.bow_type = BowControlsR(ctx) ? 1 : 0;  // (the touch controls' shot and aim: R draws with 1)
            s.weapon_drawn = WeaponOut(ctx, hunter);
            s.action = rd16(ctx, hunter + HUNTER_ACTION);
            if (options.trace_panels) {  // (what tells a window over the hunt: the HUD's state, the hunter's +0x54c)
                static u32 last = ~0u;
                const u32 key = hud | rd8(ctx, hunter + 0x54c) << 8 | rd8(ctx, GAME_MENU + 4) << 16 |
                                (rd16(ctx, GAME_MENU + 0x1e) & 0xf) << 20 | rd8(ctx, HUD_MENU_PANEL) << 24;
                if (key != last) {
                    LogInfo("state: frame {} hud {} hunter+54c {} menu bytes {} {} {} action {:04X}", s.frame, hud,
                            key >> 8 & 0xff, key >> 16 & 0xf, key >> 20 & 0xf, key >> 24, s.action);
                    last = key;
                }
            }
        }
        break;
    }
    case VT_ADEMO:      // the intro, the title
    case VT_ANEWGAME:   // the character's creation
    case VT_ACONTINUE:  // the choice of a save
        s.front_end = 1;
        [[fallthrough]];
    case VT_AARENA:     // the Arena's equipment screen
        s.place = GameState::PLACE_OTHER;
        s.menu = 1;
        break;
    case VT_AGAMESYS:  // (loading)
    case VT_AINIT:
        hold = true;  // loading: aGameSys alone
        break;
    default:
        break;
    }
    hud_in_quest = s.place == GameState::PLACE_QUEST && !quest_rewards;
    // (out of a quest, to a town or the title: no lock-on left on for the next hunt)
    if ((s.place == GameState::PLACE_TOWN || s.place == GameState::PLACE_OTHER) && LockOn()) {
        SetLockOn(false);
        LogInfo("lock-on: off (the quest is over)");
    }
    // every part where it is drawn, or (not drawn now) where it would be: the HUD's 400 pixels centred in a wider
    // picture, the part moved by its side's edge (hud_edges) and the player's offset
    const float width = WideRows() ? static_cast<float>(WideRows()) : static_cast<float>(TOP_ROWS);
    s.top_width = static_cast<int>(width);
    for (int k = 0; k < HUD_PART_COUNT; ++k) {
        // its box: its objects' drawn in the last frames, or its first object's
        float box[4] = {1e9f, 1e9f, -1e9f, -1e9f};
        int first = -1;
        for (int i = 0; i < HUD_OBJECT_COUNT; ++i) {
            const HudObject& o = HUD_OBJECTS[i];
            if (o.part != k || o.x1 <= o.x0) {
                continue;
            }
            if (first < 0) {
                first = i;
            }
            if (hud_object_drawn_at[i] != 0 && frames - hud_object_drawn_at[i] <= HUD_PART_FRAMES) {
                box[0] = std::min(box[0], o.x0), box[1] = std::min(box[1], o.y0);
                box[2] = std::max(box[2], o.x1), box[3] = std::max(box[3], o.y1);
            }
        }
        if (box[2] < box[0] && first >= 0) {
            const HudObject& o = HUD_OBJECTS[first];
            box[0] = o.x0, box[1] = o.y0, box[2] = o.x1, box[3] = o.y1;
        }
        GameState::HudPart& out = s.hud[k];
        out.shown = hud_drawn_at[k] != 0 && frames - hud_drawn_at[k] <= HUD_PART_FRAMES ? 1 : 0;
        out.seen = hud_drawn_at[k] != 0 ? 1 : 0;
        out.offset[0] = options.hud_dx[k];
        out.offset[1] = options.hud_dy[k];
        // (the hooks' own move of it: the boxes were measured where the game draws the parts, its own translation
        // included, as the area map's, which the game places with one: -272, -16 on the expedition)
        const u32 rows = EdgeRows();
        const float tx = -(HUD_SIDE[k] * (rows != 0 ? (static_cast<float>(rows) - TOP_ROWS) / 2.0f : 0.0f) +
                           options.hud_dx[k]);
        const float ty = -options.hud_dy[k];
        const float dx = (width - TOP_ROWS) / 2.0f - tx, dy = -ty;
        // (1.0.2) at its size, toward its anchor (which moves with it); hidden, not shown (no item bar to tap, no
        // target camera to ring) but where it would be
        const float scale = options.hud_size * options.hud_k[k];
        const float ax = HUD_ANCHOR[k][0] + dx, ay = HUD_ANCHOR[k][1] + dy;
        out.rect[0] = (ax + (box[0] + dx - ax) * scale) / width;
        out.rect[1] = (ay + (box[1] + dy - ay) * scale) / LCD_COLUMNS;
        out.rect[2] = (ax + (box[2] + 1 + dx - ax) * scale) / width;
        out.rect[3] = (ay + (box[3] + 1 + dy - ay) * scale) / LCD_COLUMNS;
        out.scale = scale;
        out.anchor[0] = ax / width;
        out.anchor[1] = ay / LCD_COLUMNS;
        out.hidden = options.hud_hidden[k] ? 1 : 0;
        if (out.hidden) {
            out.shown = 0;
        }
    }
    // the item bar's touch zone: the bar itself (the selection, its name and count), where the part is, but not the
    // coating or the ammo above it, whose place a bow's or a bowgun's touch controls use (the part's box has them)
    const GameState::HudPart& bar = s.hud[HUD_ITEMS];
    if (bar.shown) {
        const u32 rows = EdgeRows();
        const float dx = (width - TOP_ROWS) / 2.0f + HUD_SIDE[HUD_ITEMS] *
                         (rows != 0 ? (static_cast<float>(rows) - TOP_ROWS) / 2.0f : 0.0f) + options.hud_dx[HUD_ITEMS];
        const float dy = options.hud_dy[HUD_ITEMS];
        constexpr float X0 = 273, Y0 = 193, X1 = 378, Y1 = 239;  // (HUD_OBJECTS' selection and name)
        // (1.0.2: at the bar's size, toward its corner)
        const float k = bar.scale, ax = HUD_ANCHOR[HUD_ITEMS][0] + dx, ay = HUD_ANCHOR[HUD_ITEMS][1] + dy;
        s.item_bar_shown = 1;
        s.item_bar[0] = std::clamp((ax + (X0 + dx - ax) * k) / width, 0.0f, 1.0f);
        s.item_bar[1] = std::clamp((ay + (Y0 + dy - ay) * k) / LCD_COLUMNS, 0.0f, 1.0f);
        s.item_bar[2] = std::clamp((ax + (X1 + dx - ax) * k) / width, 0.0f, 1.0f);
        s.item_bar[3] = std::clamp((ay + (Y1 + dy - ay) * k) / LCD_COLUMNS, 0.0f, 1.0f);
    } else {
        s.item_bar_shown = scene != 0 ? 0 : -1;
    }
    if (options.quick_items) {
        s.items_slot = items_choice.Shown();
        s.items_wide = s.items_slot >= 0 && items_wide_shown ? 1 : 0;
    }
    s.touch_items_slot = touch_items_choice.Shown();
    s.touch_items_wide = s.touch_items_slot >= 0 && touch_items_wide ? 1 : 0;
    std::lock_guard lock(game_state_mutex);
    if (hold) {
        s.menu = game_state.menu;
        s.place = game_state.place;
        s.front_end = game_state.front_end;
    }
    game_state = s;
    if (options.trace_state && (s.place != game_state_logged.place || s.menu != game_state_logged.menu ||
                                s.weapon != game_state_logged.weapon ||
                                s.weapon_drawn != game_state_logged.weapon_drawn ||
                                s.bow_type != game_state_logged.bow_type ||
                                (options.trace_state_actions && s.action != game_state_logged.action) ||
                                s.item_bar_shown != game_state_logged.item_bar_shown ||
                                (s.item_bar_shown == 1 && (std::fabs(s.item_bar[0] - game_state_logged.item_bar[0]) > 0.01f ||
                                                           std::fabs(s.item_bar[1] - game_state_logged.item_bar[1]) > 0.01f)))) {
        LogInfo("state: frame {} {} (area {:08X})", s.frame, FormatGameState(s), scene);
        game_state_logged = s;
    }
}

// ── The lock-on (the app's touch controls: the Lock-on button; a controller's right stick click) ──
//
// While it is on, the quest camera turns toward a large monster every frame, eased, as in the newer
// games (the MHGU port's hle/mousecam.c), from the same hook as the mouse. The monster is the one the
// Target Cam has chosen (sMhCamera+0xed5: the n-th large monster, as 0x00bfea8c counts them), else the
// nearest large monster; only one in the hunter's area of the map and not dead, as the game's own L to
// the target (0x00bff694) asks. The angles are the game's (0x00c040fc, the camera's turn to its target):
// the yaw of the vector from the monster to the hunter, the pitch toward the monster from 170 units above
// the hunter's feet. A turn by hand (the drag, the C-stick, the D-pad) stops the following for a moment. With no
// monster to follow (another area, too far, a cart to camp) it stays on and waits, as the MHGU port's lock-on.
GameAddr SENEMY{0x00f32004};         // sEnemy*: 32 monster slots at +0x18 (0x0068fb9c)

constexpr u32 ENEMY_SLOTS = 0x18, ENEMY_SLOT_COUNT = 32;
constexpr u32 EM_INFO = 0xe28;             // monster: its status block
constexpr u32 INFO_KIND = 0x1c0;           // u8: its row of the monster table
constexpr u32 INFO_AREA = 0x14c;           // u8: the area of the map it is in
constexpr u32 INFO_STATE = 0x1ca;          // u8: 0xb, 0xe dead; 0xc with +0x1cb 0xff captured (0x0094d770)
GameAddr MONSTER_TABLE{0x00f3a020};  // [[[[table] + 4*kind]]]: bit 0 a large monster (0x0068882c)
constexpr u32 UNIT_POSITION = 0xd00;       // a unit's place (x, y, z floats; fps-observables.md)
constexpr u32 HUNTER_POINT = 0x10;         // [hunter+0xe30]+0x10: the hunter's place, as the camera reads it
constexpr u32 GAME_CONTROL_AREA = 0xc90;   // u32: the hunter's area of the map
constexpr u32 CAMERA_TARGET = 0xed5;       // u8: the Target Cam's monster, 1.., 0 none
constexpr float LOCK_EYE = 170.0f;         // the game's height of the eye above the hunter's feet
constexpr float LOCK_AIM = 90.0f;          // the camera aims this far above the monster's feet
// Looking up at a monster above the hunter (one flying: a Seltas Queen, a Rathalos in the air) the camera tilts at most
// about this far, eased toward it (a soft limit: tanh): the whole way up showed the sky from the ground, the hunter at
// the screen's foot (4u-native #62 of 1.0). Below the hunter, and up to a few degrees above, it follows as before.
constexpr float LOCK_UP_SOFT = 0x0c00;     // camera units (65536 a turn): 16.9 degrees
constexpr float LOCK_TAU = 0.12f;          // seconds to turn ~63% of the way (eased)
constexpr float LOCK_RANGE = 6000.0f;      // a monster farther than this is not followed
constexpr float LOCK_NEAR0 = 120.0f, LOCK_NEAR1 = 380.0f;  // under the monster the camera holds still
constexpr s64 LOCK_AFTER_TURN = 600'000'000;  // ns after a turn by hand before following again
std::atomic<bool> lock_on{false};          // SetLockOn
std::atomic<int> target_cam_now{-1};       // TargetCamMonster: the camera's CAMERA_TARGET each frame of a hunt
std::atomic<s64> lock_followed_at{0};      // steady ns when the camera last turned to a monster
s64 lock_hand_at = 0;                      // steady ns of the last turn by hand
u32 lock_monster = 0;                      // the monster followed last
double lock_time = 0;                      // emulated seconds of the last step
u32 view_yaw = 0;                          // the quest camera's yaw as drawn (its rig's), at its last step

/// A pointer the game keeps to its own data: the code's data and bss, the application heap, or the linear heap
/// (the monster table's rows live there).
bool DataPointer(u32 p) {
    return (p & 3) == 0 && ((p >= 0x00100000 && p < 0x01200000) || (p >= 0x08000000 && p < 0x10000000) ||
                            (p >= 0x14000000 && p < 0x1c000000) || (p >= 0x30000000 && p < 0x38000000));
}

/// Whether `monster` (any unit of sEnemy's) is a large monster, and its status block. The game's own test
/// (0x0091dee8 and 0x0068882c): bit 0 of [[[[0x00f3a020] + 4*row]]].
bool LargeMonster(RCtx* ctx, u32 monster, u32* info_out) {
    const u32 info = HeapPointer(monster) ? rd32(ctx, monster + EM_INFO) : 0;
    const u32 table = HeapPointer(info) ? rd32(ctx, MONSTER_TABLE) : 0;
    const u32 entry = DataPointer(table) ? rd32(ctx, table + 4 * rd8(ctx, info + INFO_KIND)) : 0;
    const u32 row = DataPointer(entry) ? rd32(ctx, entry) : 0;
    if (!DataPointer(row)) {
        return false;
    }
    *info_out = info;
    return (rd32(ctx, row) & 1) != 0;
}

/// The monster to follow (see above), or 0. `hx`, `hz`: the hunter's place.
u32 LockTarget(RCtx* ctx, u32 camera, float hx, float hz) {
    const u32 enemies = rd32(ctx, SENEMY);
    const u32 control = rd32(ctx, GAME_CONTROL);
    if (!HeapPointer(enemies) || !HeapPointer(control)) {
        return 0;
    }
    const u32 area = rd32(ctx, control + GAME_CONTROL_AREA);
    const u32 chosen = rd8(ctx, camera + CAMERA_TARGET);
    u32 large = 0, best = 0;
    float best_d = LOCK_RANGE * LOCK_RANGE, current_d = -1;
    for (u32 i = 0; i < ENEMY_SLOT_COUNT; ++i) {
        const u32 monster = rd32(ctx, enemies + ENEMY_SLOTS + 4 * i);
        u32 info = 0;
        if (!LargeMonster(ctx, monster, &info)) {
            continue;
        }
        ++large;  // (the Target Cam counts the large monsters, as 0x00bfea8c)
        const u8 state = rd8(ctx, info + INFO_STATE);
        const bool dead = state == 0xb || state == 0xe || (state == 0xc && rd8(ctx, info + INFO_STATE + 1) == 0xff);
        if (dead || rd8(ctx, info + INFO_AREA) != area) {
            continue;
        }
        if (chosen != 0) {
            if (large == chosen) {
                return monster;
            }
            continue;
        }
        const float dx = ReadF32(ctx, monster + UNIT_POSITION) - hx;
        const float dz = ReadF32(ctx, monster + UNIT_POSITION + 8) - hz;
        const float d = dx * dx + dz * dz;
        if (!std::isfinite(d)) {
            continue;
        }
        if (monster == lock_monster && d < LOCK_RANGE * LOCK_RANGE) {
            current_d = d;
        }
        if (d < best_d) {
            best_d = d;
            best = monster;
        }
    }
    if (chosen == 0 && current_d >= 0 && best != lock_monster && best_d >= current_d * 0.49f) {
        return lock_monster;  // (another one only when clearly nearer: no back and forth)
    }
    return best;
}

/// u16 angle units of the vector (x, z), as 0x00568c64.
int AngleUnits(float x, float z) {
    return static_cast<int>(std::lround(std::atan2(x, z) * 65536.0f / 6.28318531f)) & 0xffff;
}

/// The step toward the monster, for the main camera (after the turns of this frame).
void LockOnStep(RCtx* ctx, u32 camera, u32 input, bool turned_by_hand) {
    const s64 now = SteadyNs();
    if (turned_by_hand) {
        lock_hand_at = now;
    }
    const double time = EmulatedSeconds();
    const float dt = std::clamp(static_cast<float>(time - lock_time), 0.0f, 0.1f);
    lock_time = time;
    target_cam_now.store(rd8(ctx, camera + CAMERA_TARGET), std::memory_order_relaxed);
    if (!lock_on.load(std::memory_order_relaxed) || now - lock_hand_at < LOCK_AFTER_TURN) {
        return;
    }
    int weapon = -1;
    const u32 hunter = LocalHunter(ctx, &weapon);
    const u32 state = hunter ? rd32(ctx, hunter + HUNTER_STATE) : 0;
    if (!HeapPointer(state)) {
        return;
    }
    const float hx = ReadF32(ctx, state + HUNTER_POINT), hy = ReadF32(ctx, state + HUNTER_POINT + 4),
                hz = ReadF32(ctx, state + HUNTER_POINT + 8);
    const u32 monster = LockTarget(ctx, camera, hx, hz);
    if (monster != lock_monster) {
        LogInfo("lock-on: {}", monster ? fmt::format("monster {:08X}", monster)
                                       : std::string("no monster to follow (still on: it waits for one)"));
        lock_monster = monster;
    }
    if (monster == 0) {  // (none here now: in another area, too far, the hunter carted to camp. The lock-on stays on and
                         // the camera follows again once one is back, as the MHGU port's; the button, a controller's
                         // right stick click, the settings and the quest's end turn it off)
        return;
    }
    const float mx = ReadF32(ctx, monster + UNIT_POSITION), my = ReadF32(ctx, monster + UNIT_POSITION + 4),
                mz = ReadF32(ctx, monster + UNIT_POSITION + 8);
    const float dx = hx - mx, dz = hz - mz, distance = std::sqrt(dx * dx + dz * dz);
    if (!std::isfinite(distance) || !std::isfinite(my) || dt <= 0) {
        return;
    }
    // eased: a part of the way each frame, and less of it right under the monster
    const float near = std::clamp((distance - LOCK_NEAR0) / (LOCK_NEAR1 - LOCK_NEAR0), 0.0f, 1.0f);
    const float k = (1.0f - std::exp(-dt / LOCK_TAU)) * near;
    const int yaw_now = static_cast<int>(rd32(ctx, input + INPUT_YAW) & 0xffff);
    const int yaw_to = AngleUnits(dx, dz);
    const int yaw = static_cast<int>(std::lround(static_cast<s16>(static_cast<u16>(yaw_to - yaw_now)) * k));
    const int pitch_now = static_cast<s16>(static_cast<u16>(rd32(ctx, input + INPUT_PITCH)));
    int pitch_to = std::clamp(static_cast<int>(static_cast<s16>(static_cast<u16>(
                                  AngleUnits(-(hy + LOCK_EYE - (my + LOCK_AIM)), distance)))),
                              -PITCH_LIMIT, PITCH_LIMIT);
    if (pitch_to > 0) {  // (up: toward the soft limit, never past it)
        pitch_to = static_cast<int>(std::lround(LOCK_UP_SOFT * std::tanh(static_cast<float>(pitch_to) / LOCK_UP_SOFT)));
    }
    const int pitch = static_cast<int>(std::lround((pitch_to - pitch_now) * k));
    lock_followed_at.store(now, std::memory_order_relaxed);
    if (yaw == 0 && pitch == 0) {
        return;
    }
    wr32(ctx, input + INPUT_YAW, static_cast<u16>(yaw_now + yaw));
    wr32(ctx, input + INPUT_PITCH, AddPitch(rd32(ctx, input + INPUT_PITCH), pitch));
    const u32 rig = camera + CAMERA_RIG;
    for (const u32 field : {RIG_YAW, RIG_YAW_NOW}) {
        wr32(ctx, rig + field, static_cast<u16>(rd32(ctx, rig + field) + yaw));
    }
    for (const u32 field : {RIG_PITCH, RIG_PITCH_NOW}) {
        wr32(ctx, rig + field, AddPitch(rd32(ctx, rig + field), pitch));
    }
}

// ── A bowgun's shot with the lock-on on (S15 of 1.0: "the bow as the bowguns"), the MHGU port's (hle/mousecam.c
// mousecam_lock_shot): a bowgun's shot (A) with the weapon out turns the hunter to the monster the lock-on follows, from
// the press until a moment after the button is let go, so the shell leaves toward it. (A bow's shot: BowAimStep below.)
// The player's own aim (R held), crouching fire (X + A), a dodge (B), a sheathe (Y) and a turn of the camera by hand
// meanwhile are left alone. While the button is held the hunter turns at its press and then only while the circle pad
// is let be (a facing written every frame made a drawn bow walk toward the monster whatever way the stick went,
// 4u-native #58 of 1.0); once the button is let go it turns to the monster again: for SHOT_LEAVE whatever the stick,
// then until SHOT_AFTER only with the stick let be. The facing: a u16 in the camera's units at
// hunter+0xa350, which the game takes (written, the hunter turns round: MH4N_TEST_FACE_SPIN=a350 on the PC runner, the
// steppe's field script, 2026-11-13; +0xd24 and +0xe5c, docs/research/game-state.md's "For locked shots", are copies the
// game makes from it every frame: spun alone, they turned nothing and read the facing again at the next frame). Toward
// the monster it is atan2(mx - hx, mz - hz). Each update of the game's pad (sMhPad::update: before the hunter reads it)
//   MH4N_TEST_FACE_SPIN=<hex offsets, comma separated>: (tests) those u16s of the local hunter turned by 1/64 of a turn
//                       each frame in a quest, whatever the weapon, and logged every second: the one that is the facing
//                       turns the hunter round where it stands. MH4N_TEST_FACE_SPIN_FROM=<frame>: from that frame on
constexpr u32 HUNTER_FACING = 0xa350, HUNTER_FACING_COPY = 0xd24, HUNTER_FACING_COPY2 = 0xe5c;
constexpr u32 SHOT_A = 0x2000, SHOT_B = 0x4000, SHOT_X = 0x1000, SHOT_Y = 0x8000, SHOT_R = 0x200;  // (PAD_BITS')
constexpr s64 SHOT_AFTER = 400'000'000;  // ns after the fire button is let go: the arrow leaves a little later
constexpr s64 SHOT_LEAVE = 200'000'000;  // ns of those the hunter faces the monster even with the stick pushed (the shot)
void FaceSpinTest(RCtx* ctx) {
    static int parsed = -1;
    static std::vector<u32> fields;
    static u64 from = 0;
    if (parsed < 0) {
        parsed = 0;
        if (const char* f = std::getenv("MH4N_TEST_FACE_SPIN_FROM")) from = std::strtoull(f, nullptr, 10);
        if (const char* v = std::getenv("MH4N_TEST_FACE_SPIN")) {
            std::stringstream in(v);
            std::string one;
            while (std::getline(in, one, ',')) {
                if (!one.empty()) fields.push_back(static_cast<u32>(std::strtoul(one.c_str(), nullptr, 16)));
            }
            parsed = fields.empty() ? 0 : 1;
            LogInfo("lock-on: face spin test on {} field(s)", fields.size());
        }
    }
    if (parsed != 1 || frames < from) return;
    int weapon = -1;
    const u32 hunter = LocalHunter(ctx, &weapon);
    if (!hunter) return;
    static s64 said = 0;
    const s64 now = SteadyNs();
    std::string values;
    for (const u32 f : fields) {
        wr16(ctx, hunter + f, static_cast<u16>(rd16(ctx, hunter + f) + 0x400));
        values += fmt::format(" +{:x} {:04x}", f, rd16(ctx, hunter + f));
    }
    if (now - said > 1'000'000'000) {
        said = now;
        LogInfo("lock-on: face spin:{} (+d24 {:04x}, +e5c {:04x}, +a350 {:04x})", values, rd16(ctx, hunter + 0xd24),
                rd16(ctx, hunter + 0xe5c), rd16(ctx, hunter + 0xa350));
    }
}
// (tests) MH4N_TEST_BOW_TRACE=1: with a bow in hand in a quest, a line a frame from a press of X until a second after it
// is let go, and at each other change of the hunter's action: the game's frame, the buttons, the action, the weapon
// out, the facing, the camera's look (its yaw + 0x8000, in facing units) and the bearing and distance of the nearest
// large monster alive in the hunter's area
void BowTrace(RCtx* ctx, u32 held) {
    static int on = -1;
    if (on < 0) on = std::getenv("MH4N_TEST_BOW_TRACE") != nullptr;
    if (!on) return;
    static u32 was = 0, last_action = 0xffffffff;
    static s64 x_at = 0;
    int weapon = -1;
    const u32 hunter = LocalHunter(ctx, &weapon);
    if (!hunter || weapon != WEAPON_BOW) return;
    const s64 now = SteadyNs();
    {  // (the game's options, sGameControl+0x64 + n as 0x002b02fc reads them; MH4N_TEST_BOW_OPTION=n:v writes one)
        static std::string said;
        const u32 gc = rd32(ctx, GAME_CONTROL);
        if (HeapPointer(gc)) {
            static int opt = -2, val = 0;
            if (opt == -2) {
                opt = -1;
                const char* v = std::getenv("MH4N_TEST_BOW_OPTION");
                const char* colon = v ? std::strchr(v, ':') : nullptr;
                if (colon) opt = std::atoi(v), val = std::atoi(colon + 1);
            }
            if (opt >= 0 && opt < 0x20) wr8(ctx, gc + 0x64 + opt, static_cast<u8>(val));
            std::string bytes;
            for (u32 i = 0; i < 0x20; ++i) bytes += fmt::format(" {:02x}", rd8(ctx, gc + 0x64 + i));
            if (bytes != said) said = bytes, LogInfo("bow trace: options{}", bytes);
        }
    }
    if (held & SHOT_X) x_at = now;
    const u32 action = rd16(ctx, hunter + HUNTER_ACTION);
    const bool near_x = x_at != 0 && now - x_at < 1'000'000'000;
    if (!near_x && action == last_action && held == was) return;
    last_action = action, was = held;
    const u32 state = rd32(ctx, hunter + HUNTER_STATE);
    if (!HeapPointer(state)) return;
    const float hx = ReadF32(ctx, state + HUNTER_POINT), hz = ReadF32(ctx, state + HUNTER_POINT + 8);
    const u32 enemies = rd32(ctx, SENEMY), control = rd32(ctx, GAME_CONTROL);
    u32 best = 0;
    float best_d = 1e30f;
    if (HeapPointer(enemies) && HeapPointer(control)) {
        for (u32 i = 0; i < ENEMY_SLOT_COUNT; ++i) {
            const u32 m = rd32(ctx, enemies + ENEMY_SLOTS + 4 * i);
            u32 info = 0;
            if (!LargeMonster(ctx, m, &info) || rd8(ctx, info + INFO_AREA) != rd32(ctx, control + GAME_CONTROL_AREA)) continue;
            const float dx = ReadF32(ctx, m + UNIT_POSITION) - hx, dz = ReadF32(ctx, m + UNIT_POSITION + 8) - hz;
            if (dx * dx + dz * dz < best_d) best_d = dx * dx + dz * dz, best = m;
        }
    }
    const int bearing = best ? AngleUnits(ReadF32(ctx, best + UNIT_POSITION) - hx, ReadF32(ctx, best + UNIT_POSITION + 8) - hz) : -1;
    LogInfo("bow trace: f{} held {:06x}{}{}{} action {:04x} out {} facing {:04x} look {:04x} monster {:08X} bearing {:04x} "
            "distance {:.0f} lock {} at {:.0f},{:.0f}", rd32(ctx, FRAMES_SUBMITTED), held, held & SHOT_X ? " X" : "",
            held & SHOT_R ? " R" : "", held & SMHPAD_STICK ? " stick" : "", action, WeaponOut(ctx, hunter),
            rd16(ctx, hunter + HUNTER_FACING), (view_yaw + 0x8000) & 0xffff, best, bearing & 0xffff,
            best ? std::sqrt(best_d) : -1.0f, lock_on.load(std::memory_order_relaxed) ? "on" : "off", hx, hz);
}

// ── A bow's shot to the monster (bow_aim, on unless off: 1.0's S15, the owner's "the bow as the bowguns: letting go of
// the shot aims at the monster by itself"). 1.0 did it only with the lock-on on and from a press of X, which with the
// game's Bow Controls at R (BowControlsR; the test saves' setting) is the aiming mode, not the draw.
// The game's own steps tell the shot, whatever the button, the Bow Controls or the controls (touch, a controller, keys):
// a draw is the hunter's action BOW_DRAW (charging; BOW_DRAW_WALK with the stick pushed), the shot that ends it BOW_SHOT
// (once the draw's least time is over, the button let go before) or BOW_SHOT_CHARGED (charged: as the button is let go),
// BOW_SHOT_NEXT the next one of a chain, and BOW_AIMING the bow raised: the aiming mode, and a moment after each shot.
// Seen on the PC runner with trace_state = actions (Bow Controls 0: X draws and shoots, R the aiming mode; 1: the other
// way). The arrow leaves where the hunter faces (HUNTER_FACING), so the facing is written toward the monster:
//   - as the draw's button is let go: that frame whatever the stick, the frames after it until the shot only while the
//     circle pad is let be (with it pushed the drawn hunter walks where it faces: written every frame of a draw, as 1.0
//     did, it walked toward the monster whatever the stick, 4u-native #58);
//   - through the shot's first BOW_SHOT_FRAMES frames, whatever the stick (the arrow leaves within them).
// Never during the draw itself, and not in the aiming mode (BOW_AIMING entered other than after a shot or a draw: the
// player's own aim). The monster: the lock-on's, else the Target Cam's, else the nearest large one in view (within
// BOW_VIEW_CONE of the camera's look); alive, in the hunter's area and within LOCK_RANGE. With the camera turned by hand
// since just before the draw (the drag on the shot button, the C-stick: the player's aim) only one within BOW_AIM_CONE
// of the camera's look; with none there the hunter is turned to the camera's look instead (the drawn hunter doesn't turn
// with the camera by itself: the drag turned the view and not the shot), so the arrow goes where the player aimed.
constexpr u32 BOW_AIMING = 0x565, BOW_DRAW = 0x569, BOW_DRAW_WALK = 0x505, BOW_SHOT = 0x573, BOW_SHOT_CHARGED = 0x56c,
              BOW_SHOT_NEXT = 0x576;
constexpr int BOW_SHOT_FRAMES = 10;     // frames of a shot the facing is written
constexpr int BOW_VIEW_CONE = 0x2000;   // a monster in view: within 45 degrees of the camera's look, either way
constexpr int BOW_AIM_CONE = 0x1000;    // the camera turned by hand: within 22.5 degrees of its look
constexpr s64 BOW_HAND_BEFORE = 300'000'000;  // ns before the draw a turn by hand still counts as the player's aim

bool BowShotAction(u32 action) {
    return action == BOW_SHOT || action == BOW_SHOT_CHARGED || action == BOW_SHOT_NEXT;
}

/// The bow's monster (see above), or 0. `look`: the camera's look in facing units; `aimed`: the camera was turned by hand.
u32 BowTarget(RCtx* ctx, float hx, float hz, int look, bool aimed, const char** why) {
    const u32 enemies = rd32(ctx, SENEMY), control = rd32(ctx, GAME_CONTROL);
    if (!HeapPointer(enemies) || !HeapPointer(control)) return 0;
    const u32 area = rd32(ctx, control + GAME_CONTROL_AREA);
    const u32 locked = lock_on.load(std::memory_order_relaxed) ? lock_monster : 0;
    const int chosen = target_cam_now.load(std::memory_order_relaxed);  // (the n-th large monster, 0 none)
    u32 large = 0, targeted = 0, nearest = 0;
    float best = LOCK_RANGE * LOCK_RANGE;
    for (u32 i = 0; i < ENEMY_SLOT_COUNT; ++i) {
        const u32 monster = rd32(ctx, enemies + ENEMY_SLOTS + 4 * i);
        u32 info = 0;
        if (!LargeMonster(ctx, monster, &info)) continue;
        ++large;  // (the Target Cam counts the large monsters, as LockTarget)
        const u8 state = rd8(ctx, info + INFO_STATE);
        const bool dead = state == 0xb || state == 0xe || (state == 0xc && rd8(ctx, info + INFO_STATE + 1) == 0xff);
        if (dead || rd8(ctx, info + INFO_AREA) != area) continue;
        const float dx = ReadF32(ctx, monster + UNIT_POSITION) - hx, dz = ReadF32(ctx, monster + UNIT_POSITION + 8) - hz;
        const float d = dx * dx + dz * dz;
        if (!std::isfinite(d) || d >= LOCK_RANGE * LOCK_RANGE || d < 1.0f) continue;
        const int off = std::abs(static_cast<s16>(static_cast<u16>(AngleUnits(dx, dz) - look)));
        if (aimed && off > BOW_AIM_CONE) continue;  // (the player aimed elsewhere)
        if (monster == locked) {
            *why = "the lock-on's";
            return monster;
        }
        if (chosen > 0 && static_cast<int>(large) == chosen) targeted = monster;
        if (off <= BOW_VIEW_CONE && d < best) best = d, nearest = monster;
    }
    *why = targeted ? "the Target Cam's" : "the nearest in view";
    return targeted ? targeted : nearest;
}

void SetFacing(RCtx* ctx, u32 hunter, u16 facing);

/// The hunter turned to face `monster` (its copies too, as the game makes them); false when it can't be.
bool FaceMonster(RCtx* ctx, u32 hunter, u32 monster, u16* facing) {
    const u32 state = rd32(ctx, hunter + HUNTER_STATE);
    u32 info = 0;
    if (!HeapPointer(state) || !LargeMonster(ctx, monster, &info)) return false;
    const float hx = ReadF32(ctx, state + HUNTER_POINT), hz = ReadF32(ctx, state + HUNTER_POINT + 8);
    const float mx = ReadF32(ctx, monster + UNIT_POSITION), mz = ReadF32(ctx, monster + UNIT_POSITION + 8);
    if (!std::isfinite(hx + hz + mx + mz) || (mx - hx) * (mx - hx) + (mz - hz) * (mz - hz) < 1.0f) return false;
    *facing = static_cast<u16>(AngleUnits(mx - hx, mz - hz));
    SetFacing(ctx, hunter, *facing);
    return true;
}

/// The hunter's facing written (its copies too).
void SetFacing(RCtx* ctx, u32 hunter, u16 facing) {
    for (const u32 field : {HUNTER_FACING, HUNTER_FACING_COPY, HUNTER_FACING_COPY2}) {
        wr16(ctx, hunter + field, facing);
    }
}

bool BowDrawAction(u32 action) {
    return action == BOW_DRAW || action == BOW_DRAW_WALK;
}

/// One update of the game's pad: `hunter` the local hunter with a bow in hand, else 0.
//   MH4N_TEST_BOW_NO_PREAIM=1: (tests) nothing written as the draw is let go, only through the shot
void BowAimStep(RCtx* ctx, u32 hunter, u32 held) {
    static int no_preaim = -1;
    if (no_preaim < 0) no_preaim = std::getenv("MH4N_TEST_BOW_NO_PREAIM") != nullptr;
    static u32 last = 0;           // the hunter's action at the last step
    static bool aiming = false;    // the aiming mode is up (BOW_AIMING entered from the hunter's other moves)
    static s64 draw_at = 0;        // steady ns of the draw's start
    static bool let_go = false;    // the draw's button was let go: the shot comes
    static int shot_frames = 0;    // frames of the shot left to face the monster
    static u32 target = 0;         // the shot's monster (0: none)
    static int aim = -1;           // else the facing the player aimed with the camera (-1: none, as the game has it)
    static bool chosen = false;    // the monster was looked for, for this shot
    if (!hunter || !options.bow_aim) {
        last = 0, aiming = let_go = chosen = false, shot_frames = 0, target = 0, aim = -1;
        return;
    }
    const s64 now = SteadyNs();
    const u32 action = rd16(ctx, hunter + HUNTER_ACTION);
    if (action != last) {
        if (action == BOW_AIMING && !BowDrawAction(last) && !BowShotAction(last)) {
            aiming = true;
        } else if (action != BOW_AIMING && !BowDrawAction(action) && !BowShotAction(action)) {
            aiming = false;
        }
        if (BowDrawAction(action) && !BowDrawAction(last)) draw_at = now, let_go = chosen = false, target = 0, aim = -1;
        shot_frames = BowShotAction(action) && !aiming ? BOW_SHOT_FRAMES : 0;
        if (!BowShotAction(action) && !BowDrawAction(action)) let_go = chosen = false, target = 0, aim = -1;
        last = action;
    }
    if (aiming) return;
    // the draw's button: X, or R with the game's Bow Controls at R (BowControlsR); let go, the shot comes. Its frame is
    // faced whatever the stick (a charged draw shoots at the next one), the frames after it only with the stick let be
    const u32 draw_button = BowControlsR(ctx) ? SHOT_R : SHOT_X;
    const bool letting_go = BowDrawAction(action) && !let_go && !(held & draw_button);
    if (letting_go) let_go = true;
    const bool facing_now = shot_frames > 0 ||
                            (!no_preaim && BowDrawAction(action) && let_go && (letting_go || !(held & SMHPAD_STICK)));
    if (shot_frames > 0) --shot_frames;
    if (!facing_now) return;
    if (!chosen) {
        chosen = true;
        const u32 state = rd32(ctx, hunter + HUNTER_STATE);
        if (!HeapPointer(state)) return;
        const float hx = ReadF32(ctx, state + HUNTER_POINT), hz = ReadF32(ctx, state + HUNTER_POINT + 8);
        // the camera's look (its yaw is that of the vector from the hunter to the eye), else the hunter's facing
        const int look = CameraTurnActive() ? static_cast<int>((view_yaw + 0x8000) & 0xffff)
                                            : static_cast<int>(rd16(ctx, hunter + HUNTER_FACING));
        const bool aimed = lock_hand_at >= draw_at - BOW_HAND_BEFORE;
        const char* why = "";
        target = std::isfinite(hx + hz) ? BowTarget(ctx, hx, hz, look, aimed, &why) : 0;
        const u16 before = static_cast<u16>(rd16(ctx, hunter + HUNTER_FACING));
        const char* when = BowDrawAction(action) ? "the draw let go" : "the shot";
        u16 facing = 0;
        if (target && FaceMonster(ctx, hunter, target, &facing)) {
            LogInfo("bow aim: {} turned to monster {:08X}, {} (facing {:04x} -> {:04x}{})", when, target, why, before,
                    facing, aimed ? ", the camera turned by hand" : "");
        } else if (aimed) {
            // the player turned the camera (the drag on the shot, the C-stick) and no monster is where it looks: the
            // drawn hunter doesn't turn with the camera, so it is turned to its look, the arrow where the player aimed
            target = 0, aim = look;
            SetFacing(ctx, hunter, static_cast<u16>(aim));
            LogInfo("bow aim: {} turned to the camera's look, turned by hand away from the monsters (facing {:04x} -> "
                    "{:04x})", when, before, aim);
        } else {
            target = 0;
            LogInfo("bow aim: no monster in view for this shot");
        }
        return;
    }
    u16 facing = 0;
    if (target) {
        FaceMonster(ctx, hunter, target, &facing);
    } else if (aim >= 0) {
        SetFacing(ctx, hunter, static_cast<u16>(aim));
    }
}

void LockShotStep(RCtx* ctx, u32 held) {
    FaceSpinTest(ctx);
    BowTrace(ctx, held);
    static bool armed = false, said = false;
    static u32 was = 0;
    static s64 fired = 0;
    const u32 pressed = held & ~was;
    was = held;
    int weapon = -1;
    const u32 hunter = LocalHunter(ctx, &weapon);
    BowAimStep(ctx, hunter && weapon == WEAPON_BOW ? hunter : 0, held);
    if (!hunter || weapon != WEAPON_BOWGUN || !lock_on.load(std::memory_order_relaxed) || !lock_monster ||
        WeaponOut(ctx, hunter) != 1) {
        armed = false;
        return;
    }
    const u32 fire = SHOT_A, others = SHOT_X | SHOT_B | SHOT_Y | SHOT_R;
    const s64 now = SteadyNs();
    const bool by_hand = now - lock_hand_at < LOCK_AFTER_TURN;
    if (pressed & fire) {
        armed = !(held & others) && !by_hand;
        said = false;
    }
    if (held & fire) fired = now;
    if ((pressed & others) || by_hand) armed = false;  // (the player's own: an aim, a coating, a dodge, a turn by hand)
    if (armed && !(held & fire) && now - fired >= SHOT_AFTER) armed = false;  // (the shot is over)
    if (!armed) return;
    // (drawn and walking: the stick's way; the press itself and the shot after it are toward the monster)
    if ((held & SMHPAD_STICK) && ((held & fire) ? !(pressed & fire) : now - fired >= SHOT_LEAVE)) return;
    const u32 state = rd32(ctx, hunter + HUNTER_STATE);
    u32 info = 0;
    if (!HeapPointer(state) || !LargeMonster(ctx, lock_monster, &info)) return;
    const float hx = ReadF32(ctx, state + HUNTER_POINT), hz = ReadF32(ctx, state + HUNTER_POINT + 8);
    const float mx = ReadF32(ctx, lock_monster + UNIT_POSITION), mz = ReadF32(ctx, lock_monster + UNIT_POSITION + 8);
    if (!std::isfinite(hx + hz + mx + mz) || (mx - hx) * (mx - hx) + (mz - hz) * (mz - hz) < 1.0f) return;
    const u16 facing = static_cast<u16>(AngleUnits(mx - hx, mz - hz));
    const u16 before = static_cast<u16>(rd16(ctx, hunter + HUNTER_FACING));
    for (const u32 field : {HUNTER_FACING, HUNTER_FACING_COPY, HUNTER_FACING_COPY2}) {  // (the copies as the game makes them)
        wr16(ctx, hunter + field, facing);
    }
    if (!said) {
        said = true;
        LogInfo("lock-on: a bowgun's shot turned to monster {:08X} (facing {:04x} -> {:04x})", lock_monster, before,
                facing);
    }
}

void CameraTurnByInput(RCtx* ctx, RFunc original) {
    const u32 camera = ctx->r[0];
    const u32 input = ctx->r[1];
    const bool main_camera = input == camera + CAMERA_INPUT_MAIN;
    const auto angles = [&] { return (rd32(ctx, input + INPUT_YAW) & 0xffff) | rd32(ctx, input + INPUT_PITCH) << 16; };
    const u32 before = main_camera ? angles() : 0;
    original(ctx);
    camera_hook_ran_at.store(SteadyNs(), std::memory_order_relaxed);
    const u32 r0 = ctx->r[0];  // (the original's result stays)
    const bool game_turned = main_camera && angles() != before;  // (the C-stick, the D-pad)
    const float yaw_units = static_cast<float>(camera_turn_yaw.exchange(0.0)) * UNITS_PER_DEGREE * YAW_SIGN +
                            camera_rest_yaw;
    const float pitch_units = static_cast<float>(camera_turn_pitch.exchange(0.0)) * UNITS_PER_DEGREE *
                                  PITCH_SIGN +
                              camera_rest_pitch;
    const int yaw = static_cast<int>(yaw_units), pitch = static_cast<int>(pitch_units);
    camera_rest_yaw = yaw_units - static_cast<float>(yaw);
    camera_rest_pitch = pitch_units - static_cast<float>(pitch);
    if (yaw != 0 || pitch != 0) {
        wr32(ctx, input + INPUT_YAW, static_cast<u16>(rd32(ctx, input + INPUT_YAW) + yaw));
        wr32(ctx, input + INPUT_PITCH, AddPitch(rd32(ctx, input + INPUT_PITCH), pitch));
        if (main_camera) {
            const u32 rig = camera + CAMERA_RIG;
            for (const u32 field : {RIG_YAW, RIG_YAW_NOW}) {
                wr32(ctx, rig + field, static_cast<u16>(rd32(ctx, rig + field) + yaw));
            }
            for (const u32 field : {RIG_PITCH, RIG_PITCH_NOW}) {
                wr32(ctx, rig + field, AddPitch(rd32(ctx, rig + field), pitch));
            }
        }
    }
    if (main_camera) {
        if (!japanese_controls) LockOnStep(ctx, camera, input, game_turned || yaw != 0 || pitch != 0);
        view_yaw = rd32(ctx, camera + CAMERA_RIG + RIG_YAW_NOW) & 0xffff;
    }
    ctx->r[0] = r0;
}

// ── MH4G JPN v1.2's hunting and picture options (the Gear Android adaptation's scripts/gear_jpn_aids.c, done here
// for the app built from this source). That profile's library hooks only sMhMain::frame, the menus' objects, the
// camera, uMhCamera::getProjMatrix, aQuest::playing, sMhPad::update and the two motion-blur filters
// (config/mh4g-jpn-zh-onescreen-hooks.txt), and lists only the addresses those need
// (config/mh4g-jpn-zh-onescreen-port-addresses.txt; game_addr.h's kMh4gJpnAddresses for the pacing's three): the
// render flags, gather everything in one press (gather.cpp), the damage numbers, health bars and monsters on the map
// (hunt_aids.cpp), the frame pacing and the end of the quest's wait run from the frame hook (JapaneseFrame) and these.
namespace mh4g_aids {
u32 pad_held = 0;          // jpn_pad_buttons: sMhPad's held buttons (SPAD_HELD) as the last update left them
float last_refresh = -1;   // jpn_last_refresh_rate: the refresh rate the platform was last given

// hunt_aids.cpp and gather.cpp read the game through the library's table: off where it lacks the hunting addresses
// (Gear's own check: gear_hunt_enemy_address == 0x00f12214, sEnemy's address in MH4G)
bool HuntTableKnown() {
    return SENEMY.Known() && SENEMY != SENEMY.Usa();
}

// (clear_wait) The wait is not offered: no request, no hold, nothing cut.
void ClearWait() {
    if (end_requested.exchange(false, std::memory_order_relaxed)) P().VoteEndSkip(false);
    skip_offered.store(false, std::memory_order_relaxed);
    end_hold_fraction.store(0.0f, std::memory_order_relaxed);
    end_hold_since = 0;
    end_cut = false;
}

// (2026-12-16) The screen filters and the particle effects in MH4G, without hook points: MH4G's library hooks only the
// two motion-blur filters' render (FilterRender), and the frame hook of this version never runs EffectsApply, whose
// vtables are USA's. Off, slot 12 (+0x30, render(this, cDraw*)) of each class's vtable points at uFilter::render
// (`bx lr`, 0x0061120c here), as EffectsApply does: the game reads the slot at every call, so the change shows at once,
// and On writes the original back. Found in MH4G JPN v1.2 zh's code.bin: each class's getDTI (slot 5) returns the DTI
// that its static constructor names (uBloomFilter's render 0x002b7498 is the community's "bloom off" cheat's
// address). A slot that holds neither value (another build of the game) leaves that option alone, logged once.
struct VtableSlot {
    u32 vtable, render;
    u32 filter;        // the FILTER_* bit, 0: an effect class (the Effects option)
    const char* name;  // in the log
};
constexpr u32 MH4G_EMPTY_RENDER = 0x0061120c;
constexpr VtableSlot MH4G_SLOTS[] = {
    {0x00e3eba0, 0x002b7498, FILTER_BLOOM, "uBloomFilter"},
    {0x00e3c244, 0x001af8b4, FILTER_DEPTH_OF_FIELD, "uDOFFilter"},
    {0x00e3ebf0, 0x002b879c, FILTER_DEPTH_OF_FIELD, "uBokehFilter"},
    {0x00e4249c, 0x003a63a8, FILTER_RADIAL_BLUR, "uRadialBlurFilter"},
    {0x00e42fcc, 0x003a63a8, FILTER_RADIAL_BLUR, "uMhRadialBlurFilter"},
    {0x00e3db1c, 0x002534a4, FILTER_HAZE, "uHazeFilter"},
    {0x00e40170, 0x002534a4, FILTER_HAZE, "uMhHazeFilter"},
    {0x00e4b43c, 0x00ae8ad0, 0, "uEffect"},
    {0x00e4cb28, 0x00ae8ad0, 0, "uMhEffect"},
    {0x00e3de8c, 0x00ae8ad0, 0, "uMhStageEft"},
    {0x00e3f994, 0x00ae8acc, 0, "uCameraEffect"},
    {0x00e40364, 0x00333aac, 0, "uSimpleEffect"},
    {0x00e41938, 0x00333aac, 0, "uMhSimpleEffect"},
};
u32 slots_off = 0;           // bits: MH4G_SLOTS index, left out now
u32 slots_unknown = 0;       // bits: a slot that held something else (left alone)
bool slots_checked = false;

void VtableOptions(RCtx* ctx) {
    if (!slots_checked) {
        slots_checked = true;
        for (u32 i = 0; i < std::size(MH4G_SLOTS); ++i) {
            const VtableSlot& v = MH4G_SLOTS[i];
            const u32 slot = rd32(ctx, v.vtable + 0x30);
            if (slot != v.render && slot != MH4G_EMPTY_RENDER) {
                slots_unknown |= 1u << i;
                LogInfo("picture options: {}'s vtable {:08x} holds {:08x} where {:08x} was expected (another build of "
                        "the game): its option does nothing", v.name, v.vtable, slot, v.render);
            }
        }
    }
    u32 want = 0;
    for (u32 i = 0; i < std::size(MH4G_SLOTS); ++i) {
        const VtableSlot& v = MH4G_SLOTS[i];
        if (v.filter ? (options.filters_off & v.filter) != 0 : !options.effects) want |= 1u << i;
    }
    want &= ~slots_unknown;
    if (want == slots_off) return;
    std::string off, on;
    for (u32 i = 0; i < std::size(MH4G_SLOTS); ++i) {
        if (((want ^ slots_off) >> i & 1) == 0) continue;
        const VtableSlot& v = MH4G_SLOTS[i];
        const bool out = want >> i & 1;
        wr32(ctx, v.vtable + 0x30, out ? MH4G_EMPTY_RENDER : v.render);
        std::string& names = out ? off : on;
        names += (names.empty() ? "" : ", ") + std::string(v.name);
    }
    slots_off = want;
    LogInfo("picture options: left out {}; drawn again {}", off.empty() ? "none" : off, on.empty() ? "none" : on);
}

// (jpn_before_aids) Before the game's frame: the render flags (dither, 3D, anti-aliasing), the gather's snapshot.
void Before(RCtx* ctx) {
    const u32 clear = options.render_clear | (options.dither ? 0 : RENDER_DITHER) |
                      (options.stereo_3d ? 0 : RENDER_STEREO) | (options.antialiasing ? 0 : RENDER_ANTIALIASING);
    if ((options.render_set || clear) && SLTRENDER_INSTANCE.Known()) {
        if (const u32 r = rd32(ctx, SLTRENDER_INSTANCE)) {
            const u32 flags = rd32(ctx, r + SLTRENDER_RENDER_FLAGS);
            wr32(ctx, r + SLTRENDER_RENDER_FLAGS, (flags & ~clear) | options.render_set);
        }
    }
    VtableOptions(ctx);
    if (HuntTableKnown()) Gather::Before(ctx);
}

void TimingNoop(RCtx*) {}

// (jpn_run_paced_frame) MH4G 1.2 calls its limiter just inside sMhMain::frame and has no hook point on it: the port's
// pacing (UpdateFrameTiming, with an empty limiter) runs ahead of the frame, and the game still measures its delta and
// runs the rest of the frame once.
void PacedFrame(RCtx* ctx, RFunc original) {
    const u32 main = ctx->r[0];
    if (!main || !SMAIN_INSTANCE.Known() || main != rd32(ctx, SMAIN_INSTANCE) || !SVC_SLEEP_THREAD.Known() ||
        !CALL_GAME_RETURN.Known()) {
        original(ctx);
        return;
    }
    const float hz = RefreshRate();
    if (hz != last_refresh) {
        P().SetRefreshRate(hz);
        last_refresh = hz;
    }
    const u32 cap_addr = main + SMAIN_CAP;
    const float native_cap = ReadF32(ctx, cap_addr);
    const bool native_limit = options.fps_cap <= 0;
    UpdateFrameTiming(ctx, TimingNoop);
    const float timed_cap = ReadF32(ctx, cap_addr);
    original(ctx);
    // at the game's own limit the pacing's temporary cap must not become the next frame's input; a cap the game
    // changed itself stays
    if (native_limit && ReadF32(ctx, cap_addr) == timed_cap) WriteF32(ctx, cap_addr, native_cap);
}

// (jpn_after_aids) After the game's frame: the gather's rest, the hunting aids, the wait's state out of a quest.
void After(RCtx* ctx) {
    if (HuntTableKnown()) {
        Gather::After(ctx);
        HuntAids::Frame(ctx);
    }
    if (skip_offered.load(std::memory_order_relaxed)) {
        const u32 control = rd32(ctx, GAME_CONTROL);
        if (!control || rd8(ctx, control + GAME_CONTROL_MODE) != 1) ClearWait();
    }
}

// (jpn_projection) uMhCamera::getProjMatrix: where the damage numbers go; MH4G's picture is left as the game makes it.
void Projection(RCtx* ctx, RFunc original) {
    const u32 matrix = ctx->r[0], camera = ctx->r[1];
    original(ctx);
    // (2026-12-16) the field of view, as GetProjMatrix's (MH4U): a perspective matrix on the top screen, m00 and m11 alike
    if (options.fov != 1.0f && !OnBottomScreen(ctx, camera) && ReadF32(ctx, matrix + 60) == 0.0f) {
        const float m11 = ReadF32(ctx, matrix + 20);
        if (m11 > 0.0f) {
            const float fovy = 2.0f * std::atan(1.0f / m11);
            const float wanted = std::clamp(fovy * options.fov, 0.05f, 3.0f);
            const float k = std::tan(fovy * 0.5f) / std::tan(wanted * 0.5f);
            WriteF32(ctx, matrix, ReadF32(ctx, matrix) * k);
            WriteF32(ctx, matrix + 20, m11 * k);
        }
    }
    HuntAids::Projection(ctx, camera, matrix);
}

// ── (2026-12-13, PC) The mouse's aim with a bow or a bowgun in MH4G ("the aim follows the camera, up and down too, and
// the mouse aims smoothly"). From MH4G's code: the hunter's work object ([hunter+0xa29c]) holds the aim - +0xb0 its yaw
// (u16 in a u32; the aim camera's yaw is it ^ 0x8000, 0x00be7664), +0x50e its pitch (s16, kept within +-0x2000 by the
// aim's update 0x00b09cd4, which adds the stick's turn), +0x50c / +0x50d flags the aim's end clears (0x00b55d94). The
// weapon camera (sMhCamera mode bit 2, 0x00be7550: the bowguns' aim mode, a drawn bow) eases toward them, so the aim is
// the screen's middle. In the aim (a bow's aiming mode, action 0x565 and its draws; a bowgun's mode-2 camera; or those
// flags) the mouse's turn (AddAimTurn) is added to the yaw - and to the hunter's facing, +0xa350 and its copies - and to
// the pitch, each update of the pad (before the hunter's update reads them), instead of pushing the circle pad.
// With a bow drawn and standing (0x569, 0x56c) outside the aiming mode the hunter faces the camera's look (the weapon
// camera's yaw +0xfd8 ^ 0x8000), so the arrow goes to the screen's middle. Either way the crosshair shows (aim_reticle).
constexpr u32 HUNTER_WORK = 0xa29c;          // the hunter's work object*
constexpr u32 WORK_AIM_YAW = 0xb0, WORK_AIM_PITCH = 0x50e, WORK_AIM_FLAGS = 0x50c;
constexpr int AIM_PITCH_LIMIT = 0x2000;
constexpr float AIM_MOUSE_SCALE = 1.0f;  // (the view at the camera's own rate a count)
constexpr u32 CAMERA_MODE = 0xe30, CAMERA_WEAPON_YAW = 0xfd8;
std::atomic<double> aim_turn_yaw{0.0}, aim_turn_pitch{0.0};
std::atomic<bool> aim_active{false}, aim_reticle_now{false};
float aim_rest_yaw = 0, aim_rest_pitch = 0;
int AimPitchSign() {
    static int sign = 0;
    if (!sign) {
        const char* e = std::getenv("MH4G_AIM_PITCH_SIGN");
        sign = e && e[0] == '-' ? -1 : 1;
    }
    return sign;
}
std::atomic<bool> mouse_aim_on{true};  // [Mouse] MouseAim (SetMouseAim): off, the game's own aim untouched

// ---- the bow's sight line (the aiming mode's arc) in an ordinary draw (2026-12-13, the player's ask). BowEftMngr (vtable
// 0x00e3fd38, +0x44 the hunter, +0x50 the bow_sight model: +4 |= 0xc00 shown) poses it each frame (0x0031e3dc) while
// 0x00c98db8(hunter, 0) holds: [hunter+0xe30] +0x371 == 4, the draw (0x569) and "r4" - with the game's option 0x14
// ([sGameControl]+0x64+0x14, the aiming mode by a toggle) at 1, hunter +0xace0 (the aiming mode itself, not usable);
// else bit 0x1b of [hunter+0xe30]+0x3d4 (a command flag the hunter's input clears each frame). So while drawing: the
// option at 0 (put back after) and the bit set, before and after the frame. Untested: whether the bit outlives the input.
constexpr u32 BOW_EFT_VTABLE = 0x00e3fd38, HUNTER_AIM_MODE = 0xace0, OPTION_AIM_TOGGLE = 0x64 + 0x14;
int sight_option_saved = -1;  // the option's value while we hold it at 0
constexpr u32 BOW_BUTTON_ROWS = 0x01021e14;  // (the bow's button table, 0x00c99008)
u8 sight_row4[6] = {};  // row 4 as it was
u32 sight_mgr = 0, sight_looked_for = 0;  // (the hunter last looked for)
bool sight_want = false;

u32 FindBowEft(RCtx* ctx, u32 hunter) {
    for (u32 a = 0x08000000; a < 0x10000000; a += 0x1000) {
#ifdef RC_PAGED
        const u8* page = ctx->pages[a >> 12];
        if (!page) continue;
#else
        const u8* page = ctx->mem + a;
#endif
        for (u32 i = 0; i + 0x48 <= 0x1000; i += 4) {
            u32 v, h;
            std::memcpy(&v, page + i, 4);
            if (v != BOW_EFT_VTABLE) continue;
            std::memcpy(&h, page + i + 0x44, 4);
            if (h == hunter) return a + i;
        }
    }
    return 0;
}

void SightRestore(RCtx* ctx) {
    if (sight_option_saved < 0) return;
    const u32 gc = rd32(ctx, GAME_CONTROL);
    if (HeapPointer(gc)) wr8(ctx, gc + OPTION_AIM_TOGGLE, static_cast<u8>(sight_option_saved));
    for (u32 i = 0; i < 6; ++i) wr8(ctx, BOW_BUTTON_ROWS + 4 * 6 + i, sight_row4[i]);
    LogInfo("aim mouse: sight line off, option 0x14 back to {}", sight_option_saved);
    sight_option_saved = -1;
}

/// Each frame, before the hunter (pre) and after the frame (post): the sight line held on while the bow draws.
void SightStep(RCtx* ctx, u32 hunter, bool want, bool post) {
    sight_want = want;
    if (!want || !hunter) {
        SightRestore(ctx);
        if (!hunter) sight_mgr = 0;
        return;
    }
    const u32 gc = rd32(ctx, GAME_CONTROL);
    const u32 p = rd32(ctx, hunter + HUNTER_STATE);
    if (!HeapPointer(gc) || !HeapPointer(p)) return;
    if (rd8(ctx, hunter + HUNTER_AIM_MODE) == 1) {  // (the game's own aiming mode: its own sight)
        SightRestore(ctx);
        return;
    }
    // The bow's input reads both too (2026-12-13). The bit set before its input, it stops issuing command 6, the draw's
    // hold: so it is set only after the frame (the input clears it first; BowEftMngr's gate, before the input, sees it).
    // The option at 0, the draw's command 4 takes another row of the bow's button table (0x00c99008, the vtable's
    // +0xd0: row 0 with the option at 1, else row 4; 6 bytes a row at 0x01021e14) and every draw let fly at once; put
    // back before the pad hook, the gate saw 1 and no line. So the option stays at 0 through the draw and row 4 is row
    // 0 meanwhile (both put back by SightRestore)
    const u8 option = rd8(ctx, gc + OPTION_AIM_TOGGLE);
    if (option == 1) {
        if (sight_option_saved < 0) {
            sight_option_saved = 1;
            for (u32 i = 0; i < 6; ++i) {
                sight_row4[i] = rd8(ctx, BOW_BUTTON_ROWS + 4 * 6 + i);
                wr8(ctx, BOW_BUTTON_ROWS + 4 * 6 + i, rd8(ctx, BOW_BUTTON_ROWS + i));
            }
            LogInfo("aim mouse: sight line on, option 0x14 held at 0, button row 4 ({:02x}{:02x} {:02x}{:02x} {:02x}{:02x}) as row 0",
                    sight_row4[1], sight_row4[0], sight_row4[3], sight_row4[2], sight_row4[5], sight_row4[4]);
        }
        wr8(ctx, gc + OPTION_AIM_TOGGLE, 0);
    }
    if (!post) return;
    wr32(ctx, p + 0x3d4, rd32(ctx, p + 0x3d4) | (1u << 0x1b));
    if (!sight_mgr || rd32(ctx, sight_mgr) != BOW_EFT_VTABLE || rd32(ctx, sight_mgr + 0x44) != hunter) {
        static int since = 0;  // (frames since the last search: one each 10 s at most, a 128 MB sweep)
        if (sight_looked_for != hunter || ++since >= 600) {
            sight_looked_for = hunter, since = 0;
            sight_mgr = FindBowEft(ctx, hunter);
            LogInfo("aim mouse: the bow's effects (BowEftMngr) at {:08x}", sight_mgr);
        }
    }
    static int every = 0;
    if (++every >= 30) {
        every = 0;
        const u32 model = sight_mgr ? rd32(ctx, sight_mgr + 0x50) : 0;
        LogInfo("aim mouse: sight line: P+371 {} P+372 {} P+3d4 {:08x} option {} ace0 {} | model {:08x} flags {:x}",
                rd8(ctx, p + 0x371), rd16(ctx, p + 0x372), rd32(ctx, p + 0x3d4), rd8(ctx, gc + OPTION_AIM_TOGGLE),
                rd8(ctx, hunter + HUNTER_AIM_MODE), model, HeapPointer(model) ? rd32(ctx, model + 4) & 0xc00 : 0);
    }
}

void AimStep(RCtx* ctx) {
    if (!mouse_aim_on.load(std::memory_order_relaxed)) {
        SightStep(ctx, 0, false, false);
        aim_active = aim_reticle_now = false;
        aim_turn_yaw = aim_turn_pitch = 0.0;
        return;
    }
    int weapon = -1;
    const u32 hunter = LocalHunter(ctx, &weapon);
    const bool ranged = hunter && (weapon == WEAPON_BOW || weapon == WEAPON_BOWGUN) && WeaponOut(ctx, hunter) == 1;
    const u32 work = ranged ? rd32(ctx, hunter + HUNTER_WORK) : 0;
    const u32 camera = rd32(ctx, SCAMERA_INSTANCE);
    if (!ranged || !HeapPointer(work) || !HeapPointer(camera)) {
        SightStep(ctx, 0, false, false);
        aim_active = aim_reticle_now = false;
        aim_turn_yaw = aim_turn_pitch = 0.0;
        return;
    }
    const u32 action = rd16(ctx, hunter + HUNTER_ACTION), mode = rd32(ctx, camera + CAMERA_MODE);
    const u32 flags = rd16(ctx, work + WORK_AIM_FLAGS);
    const bool bow = weapon == WEAPON_BOW;
    const bool bow_aim_actions = action == BOW_AIMING || ((action == BOW_DRAW || action == BOW_SHOT_CHARGED || BowShotAction(action)) && flags != 0);
    // (the bow's aiming mode, seen 2026-12-13: 0x565 standing, 0x504 its turn, 0x569 / 0x56c a draw in it, 0x573 / 0x576
    // its shots; it ends at another action - 0x501 the drawn stand, 0x505 the draw's walk)
    static bool bow_session = false;
    if (!bow || action == 0x501 || action == 0x505 || action == 0x514) bow_session = false;
    else if (action == BOW_AIMING) bow_session = true;
    else if (action != 0x504 && action != BOW_DRAW && action != BOW_SHOT_CHARGED && !BowShotAction(action)) bow_session = false;
    // (2026-12-13, the player's choice: the bow aims by the ordinary draw, not the game's aiming mode - "walk while
    // aiming, the view as before the aiming mode". The aiming mode is left as the game has it: the mouse there is the
    // circle pad again, controls.cpp's)
    (void)bow_session, (void)bow_aim_actions;
    const bool aim = bow ? false : (mode & 2) != 0 || flags != 0;
    const bool drawing = bow && (action == BOW_DRAW || action == BOW_SHOT_CHARGED);
    SightStep(ctx, hunter, drawing, false);
    {
        static u32 said = ~0u;
        const u32 now = (aim ? 1u : 0u) | (drawing ? 2u : 0u) | flags << 2 | action << 18 | (mode & 0x103) << 8;
        if (now != said) {
            said = now;
            LogInfo("aim mouse: {} action {:04x} camera mode {:x}, work +50c {:04x}, aim {} drawing {} (yaw {:04x} pitch {:04x}, "
                    "facing {:04x}, camera yaw {:04x})", bow ? "bow" : "bowgun", action, mode, flags, aim ? 1 : 0, drawing ? 1 : 0,
                    rd32(ctx, work + WORK_AIM_YAW) & 0xffff, rd16(ctx, work + WORK_AIM_PITCH), rd16(ctx, hunter + HUNTER_FACING),
                    rd32(ctx, camera + CAMERA_WEAPON_YAW) & 0xffff);
        }
    }
    aim_active = aim;
    aim_reticle_now = false;  // (2026-12-13: "take the crosshair off the bow, it's ugly")
    // (the turn at the camera's own rate a count: AIM_MOUSE_SCALE)
    const float yu = static_cast<float>(aim_turn_yaw.exchange(0.0)) * AIM_MOUSE_SCALE * UNITS_PER_DEGREE * YAW_SIGN + aim_rest_yaw;
    const float pu = static_cast<float>(aim_turn_pitch.exchange(0.0)) * AIM_MOUSE_SCALE * UNITS_PER_DEGREE * PITCH_SIGN * AimPitchSign() + aim_rest_pitch;
    const int dy = static_cast<int>(yu), dp = static_cast<int>(pu);
    aim_rest_yaw = yu - dy, aim_rest_pitch = pu - dp;
    if (aim) {
        // (2026-12-13: "aiming, the hunter turned and the view didn't - the arrow should follow the view"): the turn goes
        // to the cameras too - the weapon camera's input (+0xfc0: +8 pitch, +0xc yaw) and eased angles (+0xfd4, +0xfd8),
        // the player camera's input (+0xe80) and rig (+0xe40) - so the view and the aim turn together (the aim camera
        // reads the aim's pitch as its own, 0x00be8fa8: the same units and sign)
        const u32 cam_yaw[] = {0xfcc, 0xfd8, CAMERA_INPUT_MAIN + INPUT_YAW, CAMERA_RIG + RIG_YAW, CAMERA_RIG + RIG_YAW_NOW};
        const u32 cam_pitch[] = {0xfc8, 0xfd4, CAMERA_INPUT_MAIN + INPUT_PITCH, CAMERA_RIG + RIG_PITCH, CAMERA_RIG + RIG_PITCH_NOW};
        // (the work object is inside the hunter - work + 0xb0 is hunter + 0xa350, the facing: adding to both turned the
        // hunter twice as far as the view. The mouse turns the view; the aim is set to where the view looks)
        if (dy) {
            for (const u32 f : cam_yaw) wr32(ctx, camera + f, static_cast<u16>(rd32(ctx, camera + f) + dy));
        }
        {
            // (the weapon camera's yaw in its mode 2; in the others - a bowgun's mode 4, the bow's 0x565 in mode 1 - it is
            // stale, and the player camera's input is the view)
            const u32 view = (mode & 2) ? camera + 0xfcc : camera + CAMERA_INPUT_MAIN + INPUT_YAW;
            const u16 look = static_cast<u16>((rd32(ctx, view) ^ 0x8000) & 0xffff);
            if (look != static_cast<u16>(rd16(ctx, hunter + HUNTER_FACING))) {
                SetFacing(ctx, hunter, look);
                wr32(ctx, work + WORK_AIM_YAW, look);
                const u32 st = rd32(ctx, hunter + HUNTER_STATE);
                if (HeapPointer(st)) wr32(ctx, st + 0x24, look);  // (the state's facing)
            }
        }
        if (dp) {
            const int p = static_cast<s16>(static_cast<u16>(rd16(ctx, work + WORK_AIM_PITCH)));
            const int q = std::clamp(p + dp, -AIM_PITCH_LIMIT, AIM_PITCH_LIMIT);
            wr16(ctx, work + WORK_AIM_PITCH, static_cast<u16>(q));
            for (const u32 f : cam_pitch) wr32(ctx, camera + f, AddPitch(rd32(ctx, camera + f), q - p));
        }
        static int every = 0;  // (what follows the turn: logged twice a second while aiming)
        if (++every >= 30) {
            every = 0;
            const u32 st = rd32(ctx, hunter + HUNTER_STATE);
            LogInfo("aim mouse: aiming, yaw {:04x} pitch {:04x} facing {:04x} state +24 {:04x} | weapon cam in {:04x}/{:04x} "
                    "eased {:04x}/{:04x} | main in {:04x}/{:04x} rig {:04x}/{:04x} | mode {:x} action {:04x}",
                    rd32(ctx, work + WORK_AIM_YAW) & 0xffff, rd16(ctx, work + WORK_AIM_PITCH), rd16(ctx, hunter + HUNTER_FACING),
                    HeapPointer(st) ? rd32(ctx, st + 0x24) & 0xffff : 0, rd32(ctx, camera + 0xfcc) & 0xffff,
                    rd32(ctx, camera + 0xfc8) & 0xffff, rd32(ctx, camera + 0xfd8) & 0xffff, rd32(ctx, camera + 0xfd4) & 0xffff,
                    rd32(ctx, camera + CAMERA_INPUT_MAIN + INPUT_YAW) & 0xffff, rd32(ctx, camera + CAMERA_INPUT_MAIN + INPUT_PITCH) & 0xffff,
                    rd32(ctx, camera + CAMERA_RIG + RIG_YAW_NOW) & 0xffff, rd32(ctx, camera + CAMERA_RIG + RIG_PITCH_NOW) & 0xffff,
                    mode, action);
        }
    } else if (drawing && !(pad_held & SMHPAD_STICK)) {
        // (standing: the hunter faces where the view looks - the weapon camera's input in its mode 2, else the player
        // camera's; walking, the stick's way)
        const u32 view = (mode & 2) ? camera + 0xfcc : camera + CAMERA_INPUT_MAIN + INPUT_YAW;
        SetFacing(ctx, hunter, static_cast<u16>((rd32(ctx, view) ^ 0x8000) & 0xffff));
        // the arrow's height: the bow's pitch (work +0xdc, +0xe0 its copy: percent of 60 degrees up) as the game's aim
        // works it out (0x00b08c88, 0x00b28c8c) - from the drawn camera ([sMhCamera+0x1c]: its eye +0x40, its target
        // +0x60), the view's slope. Whether the ordinary draw's shot takes it is to be seen (logged)
        const u32 drawn = rd32(ctx, camera + 0x1c);
        if (HeapPointer(drawn)) {
            const float dx = ReadF32(ctx, drawn + 0x60) - ReadF32(ctx, drawn + 0x40);
            const float dyv = ReadF32(ctx, drawn + 0x64) - ReadF32(ctx, drawn + 0x44);
            const float dz = ReadF32(ctx, drawn + 0x68) - ReadF32(ctx, drawn + 0x48);
            const float deg = std::atan2(dyv, std::sqrt(dx * dx + dz * dz)) * 57.29578f;
            if (std::isfinite(deg)) {
                const float pct = std::clamp(deg / 60.0f, -1.0f, 1.0f) * 100.0f;
                WriteF32(ctx, work + 0xdc, pct), WriteF32(ctx, work + 0xe0, pct);
                static int every = 0;
                if (++every >= 30) every = 0, LogInfo("aim mouse: the draw's pitch {:.1f} (view {:.1f} degrees), facing {:04x}", pct, deg,
                                                      rd16(ctx, hunter + HUNTER_FACING));
            }
        }
        aim_rest_yaw = aim_rest_pitch = 0;
    } else {
        aim_rest_yaw = aim_rest_pitch = 0;
    }
}

// (jpn_pad) sMhPad::update: its held buttons, for the wait's hold below (MhPadUpdate's other features need USA's
// HUD and panel addresses).
void Pad(RCtx* ctx, RFunc original) {
    const u32 pad = ctx->r[0];
    original(ctx);
    pad_held = rd32(ctx, pad + SPAD_HELD);
    AimStep(ctx);
    // The kick and the target camera, as MhPadUpdate's, at MH4G's addresses: the kick panel's handler (type 14 of
    // QuestHud::updatePanels 0x00b7cc24) sets bit 0 of sMhPad (0x01037c4c) + 0x3f0, as 4U's; the target driver (0x00b76e50)
    // takes the quest HUD's (0x01062ed4) + 0x27e as a tap on the target camera panel, panel or none
    const u32 held = pad_held | host_triggers.load(std::memory_order_relaxed);
    const u32 mhpad = rd32(ctx, 0x01037c4cu);
    const u32 inject = HeapPointer(mhpad) ? mhpad : pad;
    if (options.kick_button && (held & options.kick_button))
        wr32(ctx, inject + SMHPAD_INJECTED, rd32(ctx, inject + SMHPAD_INJECTED) | ACTION_KICK);
    const u32 hud = QuestHudHere();
    bool tap = target_tap_asked.exchange(false);
    if (options.target_button) {
        const u32 now = held & options.target_button;
        if (now && !target_held) tap = true;
        target_held = now;
    }
    if (const int big = open_big_asked.exchange(0); big > 0 && rd8(ctx, hud + HUD_STATE) == HUD_HUNTING &&
                                                      rd8(ctx, hud + HUD_PANEL_STATE) != PANELS_BIG) {
        wr8(ctx, hud + HUD_PANEL_STATE, PANELS_BIG);  // (as updatePanels does for a tapped panel: +0x2a9, +0x2aa, +0x2ab)
        wr8(ctx, hud + 0x2aa, 0);
        wr8(ctx, hud + 0x2ab, static_cast<u8>(big));
        LogInfo("hunt panels: the big panel {} opened by its key", big);
    }
    if (close_big_asked.exchange(false) && rd8(ctx, hud + HUD_STATE) == HUD_HUNTING && rd8(ctx, hud + HUD_PANEL_STATE) == PANELS_BIG) {
        wr8(ctx, hud + HUD_PANEL_STATE, 3);  // (the way back, as the game takes it: 2, 3, then the small panels' 1)
        LogInfo("hunt panels: the big panel {} closed by its key", rd8(ctx, hud + 0x2ab));
    }
    if (tap && rd8(ctx, hud + HUD_STATE) == HUD_HUNTING) {
        wr8(ctx, hud + HUD_TARGET_REQUEST, 1);
        LogInfo("hunt panels: target camera asked (locked +0x274 {:02X} +0x275 {:02X}, met +0x270 {:02X} +0x271 {:02X})",
                rd8(ctx, hud + 0x274), rd8(ctx, hud + 0x275), rd8(ctx, hud + 0x270), rd8(ctx, hud + 0x271));
    }
}

// (jpn_wait) aQuest::playing: 4U's hold of skip_end_buttons for skip_end_hold seconds and its vote (MH4U offers it
// through UpdateSkip, whose panels MH4G doesn't map), then QuestPlaying, which cuts the wait once everyone asked.
void QuestWait(RCtx* ctx, RFunc original) {
    const u32 quest = ctx->r[0], state = ctx->r[1];
    const u32 buttons = options.skip_end_buttons;
    const bool offered = buttons && rd8(ctx, state + QUEST_STATE_PHASE) == QUEST_PHASE_WAITING &&
                         rd32(ctx, quest + AQUEST_END_STAGE) == 0 &&
                         static_cast<std::int32_t>(rd32(ctx, quest + AQUEST_WAIT_LEFT)) > 0;
    if (!offered) {
        ClearWait();
        QuestPlaying(ctx, original);
        return;
    }
    skip_offered.store(true, std::memory_order_relaxed);
    const bool requested = end_requested.load(std::memory_order_relaxed);
    float fraction = requested ? 1.0f : 0.0f;
    if (!requested && ((pad_held | host_triggers.load(std::memory_order_relaxed)) & buttons) == buttons) {
        const double now = EmulatedSeconds();
        if (end_hold_since == 0) end_hold_since = now;
        fraction = static_cast<float>((now - end_hold_since) / options.skip_end_hold);
        if (fraction >= 1.0f) {
            fraction = 1.0f;
            end_requested.store(true, std::memory_order_relaxed);
            P().VoteEndSkip(true);
            LogInfo("skip: {} held {:.1f} s: asking to end the wait", PadNames(buttons), options.skip_end_hold);
        }
    } else {
        end_hold_since = 0;
    }
    end_hold_fraction.store(fraction, std::memory_order_relaxed);
    QuestPlaying(ctx, original);
}

// (jpn_select_aid) The callback for one of the MH4G hook points above, or nullptr: `addr` is the library's (MH4G's).
RHookFn Select(u32 addr, RHookFn fn) {
    switch (addr) {
    case 0x00C2B2D0: return fn == GetProjMatrix ? Projection : nullptr;   // uMhCamera::getProjMatrix
    case 0x00645664: return fn == QuestPlaying ? QuestWait : nullptr;     // aQuest::playing
    case 0x0067E264: return fn == MhPadUpdate ? Pad : nullptr;            // sMhPad::update
    case 0x003A4270:                                                       // uMotionBlurFilter::render
    case 0x002CE3C8: return fn == FilterRender ? FilterRender : nullptr;  // uMultiBlurFilter::render
    default: return nullptr;
    }
}
}  // namespace mh4g_aids

struct Hook {
    u32 addr;          // USA v1.3.0's (config/hooks.txt)
    const char* name;  // as in config/hooks.txt
    RHookFn fn;
};
constexpr Hook HOOKS[] = {
    {0x006442f8, "sMain::updateFrameTiming", UpdateFrameTiming},
    {0x00af5250, "sMhMain::frame", Frame},
    {0x00c46380, "uMhCamera::getProjMatrix", GetProjMatrix},
    {0x002535f8, "uFreeCamera::getProjMatrix", GetProjMatrix},
    {0x0032e338, "uMotionCamera::getProjMatrix", GetProjMatrix},
    {0x00633188, "nDraw::Scene::Scene", SceneCtor},
    {0x0062e184, "nDraw::DisplayBuffer::init", DisplayBufferInit},
    {0x00aefd44, "sCamera::Viewport::updateRegion", UpdateRegion},
    {0x002951fc, "PanelManager::processTouch", PanelProcessTouch},
    {0x0028f2f0, "PanelManager::touchAllowed", PanelTouchAllowed},
    {0x00288f4c, "PanelManager::isTapped", PanelIsTapped},
    {0x00694c98, "sMhPad::update", MhPadUpdate},
    {0x00bfcfd8, "sMhCamera::turnByInput", CameraTurnByInput},
    {0x00b7c010, "QuestFlow::startQuest", StartQuest},
    {0x0065c18c, "aQuest::playing", QuestPlaying},
    {0x00ae65a4, "nLayout::objectConstants", LayoutObjectConstants},
    {0x00b92e24, "QuestHud::updatePanels", QuestPanels},
    {0x002bc238, "uBloomFilter::render", FilterRender},
    {0x003b0804, "uMotionBlurFilter::render", FilterRender},
    {0x001b0890, "uDOFFilter::render", FilterRender},
    {0x002bd53c, "uBokehFilter::render", FilterRender},
    {0x003b2938, "uRadialBlurFilter::render", FilterRender},
    {0x002d3168, "uMultiBlurFilter::render", FilterRender},
    {0x0025655c, "uHazeFilter::render", FilterRender},
    {0x003dd740, "uColorCorrectFilter::render", FilterRender},
    {0x002bffc0, "uColorFilter::render", FilterRender},
    {0x003a1a6c, "uCrossFadeFilter::render", FilterRender},
    {0x003aeccc, "uImagePlaneFilter::render", FilterRender},
    {0x0040a218, "uImagePlaneFilterRange::render", FilterRender},
    {0x003808ac, "uOutlineFilter::render", FilterRender},
    {0x00385c34, "uTVNoiseFilter::render", FilterRender},
};

/// Where a hook point is in this library: the libraries name their hook points, so another
/// version of the game (EUR, whose code sits a little further along) finds them by name;
/// a library without names is USA v1.3.0's.
u32 HookAddress(const RCodeInfo& info, const Hook& hook) {
    if (info.hook_names) {
        for (u32 i = 0; i < info.hook_count; ++i) {
            if (info.hook_names[i] && std::string_view(info.hook_names[i]) == hook.name) {
                return info.hook_addrs[i];
            }
        }
    }
    return hook.addr;
}

// ── MH4G (Japanese 1.2, Chinese patch): the menus, the touch and the single screen ──
//
// The Japanese profile maps the menu engine but not the other frame and HUD features: Install runs only these two
// callbacks and the camera's for it. They do what the Android release's host adapters do (scripts/gear_jpn_menu.S's
// jpn_frame and jpn_object, scripts/gear_jpn_touch.c), with that game's own addresses: the release verified them on the
// game (scripts/verify_gear_jpn_menu.py), and most are not in the profile's address list (config/mh4g-jpn-zh-onescreen-
// port-addresses.txt), so they are written here as the guest's, not as USA v1.3.0's translated. Field offsets are 4U's.
namespace mh4g {
constexpr u32 SAREA = 0x01037c18;            // sMhArea*: the areas alive (USA 0x01057298)
constexpr u32 FRAME_COUNT = 0x01037bfc;      // u32: GameState::frame
constexpr u32 LOBBY = 0x00ebc240;            // cLbMain*
constexpr u32 VT_CLBMAIN = 0x00e4aff0;
constexpr u32 GAME_MENU = 0x0106c224;        // the game's "is a menu open" (+4 its byte, +0x1e its windows' bits)
constexpr u32 HUD_MENU_PANEL = 0x01064120;   // u8
constexpr u32 QUEST_HUD_STATE = 0x0106317c;  // u8: the quest HUD's state (HUD_STATE of 4U's QUEST_HUD)
// (the PC's hunt HUD) the quest HUD (getQuestHud 0x0013f380: 4U's QUEST_HUD 0x0108260c) and its panels (0x001288f4:
// 4U's QUEST_PANELS 0x01082cec), 0x6e0 apart as in 4U; QuestHud::updatePanels (0x00b7cc24) reads the slots' types at
// +0x7a and the covered slots at +0xb1 as 4U's, and switches on types 0-17 (14 sets sMhPad+0x3f0 bit 0: the kick)
constexpr u32 QUEST_HUD = 0x01062ed4, QUEST_PANELS = 0x010635b4;
constexpr u32 QUEST_HUD_PANEL_STATE = QUEST_HUD + 0x2a9;  // u8: 2 a big panel up
constexpr u32 SCAMERA = 0x01037c1c;          // sMhCamera* (its +0xed5 CAMERA_TARGET, as the target driver 0x00b76e50 reads)
constexpr u32 QUEST_HOLDER = 0x00f9fb1c;     // the quest's holder*
// the areas' classes (their vtables), as UpdateGameState's VT_*
constexpr u32 VT_ADEMO = 0x00e44808, VT_ANEWGAME = 0x00e4bbe4, VT_ACONTINUE = 0x00e4c1d0, VT_AARENA = 0x00e44b68,
              VT_AVILLAGE = 0x00e4bc1c, VT_AQUEST = 0x00e45074, VT_LOADING_0 = 0x00e44840, VT_LOADING_1 = 0x00e4bbac;
// ItemBarStep's functions
constexpr u32 FN_IS_LOCAL = 0x00ce7890, FN_HOLDER_ASK = 0x0069d624, FN_HOLDER_ENDING = 0x0069d2c8,
              FN_ITEM_NEXT = 0x00b1ad4c;
// The layout groups (their name hashes) of the touch screen's menus that the d-pad goes through: one of them shown
// puts the menu pad up wherever it is drawn (the equipment and item boxes, the quest counter and board, the shops,
// the Smithy, the canteen)
constexpr u32 NAVIGATION_GROUPS[] = {
    0xddcef529,  // ui400_boxwaku00: the item and equipment box's grid
    0x8696a9f5,  // ui401_koumoku_carsor: the equipment and box's actions
    0x1d91c604,  // ui417_p_cursor: the equipment sets
    0xa98b3f04,  // ui409_list: the quest counter
    0x351037a0,  // ui409_q_menu: the quest counter's choices
    0x3138bb2e,  // ui413_questboad: the quest board
    0x046ce912,  // ui407_cursor00: a shop's list
    0x8ff0bc5d,  // ui405_l_topmenu: the Smithy's actions
    0xa4eef02d,  // ui419_l_list: the canteen's choices
};
constexpr u32 ITEM_BAR_GROUP = 0x1833e2c8;  // ui205_shita_ita: the item bar (on the top screen)
// The groups a tap on the top screen selects in (Mh4gTopTap), with their bounds on the touch screen (320 x 240): the
// two quest lists, then ui006's three buttons, which go first when any of them is drawn
constexpr u32 TAP_GROUPS[5] = {0xa98b3f04 /* ui409_list */, 0x3138bb2e /* ui413_questboad */,
                               0x5547dcd4 /* ui006_button00 */, 0x2240ec42 /* ui006_button01 */,
                               0xbb49bdf8 /* ui006_button02 */};
constexpr float TAP_BOUNDS[5][4] = {{1, 28, 239, 240}, {0, 22, 277, 240}, {262, 170, 318, 203},
                                    {262, 205, 318, 238}, {262, 135, 318, 168}};

struct Move {
    float scale = 0, tx = 0, ty = 0;  // (scale 0: not drawn)
};
Move drawn[5];               // the tap groups' moves this frame (MoveDrawn)
Move visible[5];             // the last frame's, for the app (under game_state_mutex)
// (the PC's menu mouse, Mh4gMenuAt) The touch screen's menu groups the pointer selects and taps in, wherever the game
// draws them: on the touch screen as the game has them, or on the top screen moved there by single-screen mode (their
// move, as TAP_GROUPS'). In this order: ui006's three buttons first (they lie over the lists), then the lists whose
// bounds are known, then the other navigable menus (NAVIGATION_GROUPS) with the whole touch screen for bounds: a tap
// there is the game's to place (the stylus on that point of the touch screen). A group with a grid (first cell's
// top-left x0, y0, the pitch dx, dy, cols x rows) has entries: a point outside its cells is no entry, and the pointer over
// a new cell selects it (MenuHit::cell). TODO(in-game data): the grids are not known yet (0: none): measure each list's
// first row and its pitch in the touch screen's 320 x 240 (the layouts' row panes, e.g. tools/onescreen_table.py's
// measures of ui409_list's and ui413_questboad's row panes, ui400_boxwaku00's cells, ui407's shop rows), and fill them in.
// TODO(in-game data): the quantity picker (the box's and the shops' number windows) is not in the table: a click there
// should press A.
enum : u8 { MENU_LIST = 0, MENU_BUTTON = 1 };  // a tap on a list's entry selects it (again: chooses it); on a button presses it
struct MenuGroup {
    u32 hash;
    u8 kind;
    float bounds[4];             // in the touch screen's 320 x 240
    float x0, y0, dx, dy;        // the grid (dx, dy 0: none known)
    u8 cols, rows;
};
constexpr MenuGroup MENU_GROUPS[] = {
    {0x5547dcd4, MENU_BUTTON, {262, 170, 318, 203}, 262, 170, 56, 33, 1, 1},  // ui006_button00
    {0x2240ec42, MENU_BUTTON, {262, 205, 318, 238}, 262, 205, 56, 33, 1, 1},  // ui006_button01
    {0xbb49bdf8, MENU_BUTTON, {262, 135, 318, 168}, 262, 135, 56, 33, 1, 1},  // ui006_button02
    {0xa98b3f04, MENU_LIST, {1, 28, 239, 240}, 0, 0, 0, 0, 1, 0},   // ui409_list: the quest counter (TODO: its rows)
    {0x3138bb2e, MENU_LIST, {0, 22, 277, 240}, 0, 0, 0, 0, 1, 0},   // ui413_questboad: the quest board (TODO: its rows)
    {0x351037a0, MENU_LIST, {0, 0, 320, 240}, 0, 0, 0, 0, 1, 0},    // ui409_q_menu: the quest counter's choices (TODO)
    {0xddcef529, MENU_LIST, {0, 0, 320, 240}, 0, 0, 0, 0, 0, 0},    // ui400_boxwaku00: the item / equipment box (TODO: cells)
    {0x8696a9f5, MENU_LIST, {0, 0, 320, 240}, 0, 0, 0, 0, 1, 0},    // ui401_koumoku_carsor: the box's actions (TODO)
    {0x1d91c604, MENU_LIST, {0, 0, 320, 240}, 0, 0, 0, 0, 1, 0},    // ui417_p_cursor: the equipment sets (TODO)
    {0x046ce912, MENU_LIST, {0, 0, 320, 240}, 0, 0, 0, 0, 1, 0},    // ui407_cursor00: a shop's list (TODO: its rows)
    {0x8ff0bc5d, MENU_LIST, {0, 0, 320, 240}, 0, 0, 0, 0, 1, 0},    // ui405_l_topmenu: the Smithy's actions (TODO)
    {0xa4eef02d, MENU_LIST, {0, 0, 320, 240}, 0, 0, 0, 0, 1, 0},    // ui419_l_list: the canteen's choices (TODO)
};
constexpr int MENU_GROUP_COUNT = static_cast<int>(std::size(MENU_GROUPS));
constexpr int MENU_BUTTONS = 3;  // (MENU_GROUPS' first: ui006's)
Move menu_drawn[MENU_GROUP_COUNT];    // the menu groups' moves on the top screen this frame (MoveDrawn)
Move menu_visible[MENU_GROUP_COUNT];  // the last frame's (under game_state_mutex)
u32 menu_touch_drawn = 0, menu_touch_visible = 0;  // the menu groups drawn on the touch screen (bit: index), as those
bool navigation_drawn = false, item_bar_drawn = false;  // this frame's (NoteLayout)
bool town_from_subpanel = false, town_busy_stale = false;
u32 item_info_open = 0;      // the item info whose "open" bit these set (ItemInput)
std::atomic<bool> roster_visible{false};

#ifndef __ANDROID__
// ── (the PC's menu mouse: Mh4gProjectedTouchAt, Mh4gMenuClick) The panes of the groups drawn on the top screen while a
// menu is open, noted each frame (NotePanes), for a click on the top screen: a touch-screen group single-screen mode
// sent there (OneScreen::FromTouchScreen) gets the stylus through its own projection, a list the game draws there gets
// the D-pad presses that take its cursor to the entry clicked.
// The runtime panes (MH4G 1.2, read from F8 menu dumps; scripts/menu_dump_check.py applies the same rules offline):
// a group (layout object): + 0x08 its first pane, + 0x44 its flags (0x400 shown); its own place: its constants' first
// two floats (x, y, layout units as a pane's: a cursor group moves by them, e.g. y -36 two rows of 18 down).
// A pane (0x24 bytes): + 0x00 name hash (0: a text's glyphs' null), + 0x08 its kind's data, + 0x10 its kind (0 sprite, 1
// null, 2 text; + 0x11 its depth + 1), + 0x14 the next, + 0x18 the one before, + 0x1C its parent, + 0x20 its first child.
// A sprite's data (0x68 bytes): + 0x10 place (x, y), + 0x20 size, + 0x28 scale, + 0x40 colours (4 RGBA, alpha the high
// byte), + 0x54 alpha, + 0x58 flags (bit 7 shown, bit 4 flipped, bits 0-3 the origin: 0 top-left ... 8 bottom-right,
// column by column: x = (o / 3) / 2, y = (o % 3) / 2 of the size). A null's (0x30): + 0x00 place, + 0x10 scale, + 0x20
// alpha (0.65: a row shown dim; it has no shown bit). A text's: + 0x00 its glyphs' null's data, + 0x18 place, + 0x30 box;
// its glyphs are sprites under the null of no name after it (what is drawn: a text has no box of its own here).
// Places are layout units from the parent's: x to the left, y up (pixel = parent's pixel - scale * place), the root's
// parent the screen's middle (200 or 160, 120) less the group's own place. The top screen's 400 x 240 are the window's
// also with wide_render (the menus are stretched over the wider picture; checked against screenshots).
// Every offset NotePanes / WalkPanes read is here (PANE), in one place; F8 (Mh4gRequestMenuDump) dumps each pane's raw
// bytes and its data's to calibrate them again.
struct PaneLayout {
    // the group (a layout object) and its constants
    u32 group_first = 0x08;          // the group's first pane
    u32 group_flags = 0x44;          // its flags: shown
    u32 group_shown_bit = 0x400;
    u32 constants_x = 0x00, constants_y = 0x04;  // its own place in the object's constants (layout units)
    // a pane
    u32 hash = 0x00, data = 0x08, kind = 0x10, next = 0x14, parent = 0x1c, child = 0x20;
    u32 name = 0x04;                 // its name (a pointer to at most 16 characters; the dumps' + 4, not checked)
    u8 kind_sprite = 0, kind_null = 1, kind_text = 2;
    // a sprite's data
    u32 sprite_pos = 0x10, sprite_size = 0x20, sprite_scale = 0x28, sprite_colours = 0x40, sprite_alpha = 0x54;
    u32 sprite_flags = 0x58, sprite_shown_bit = 0x80, sprite_origin_mask = 0x0f, sprite_flipped_bit = 0x10;
    // a sprite's texture: its index in the layout's (a glyph: 0x80000000 | the font's page) and its UV (u, v; width, height)
    u32 sprite_texture = 0x04, sprite_glyph_bit = 0x80000000, sprite_uv = 0x30, sprite_uv_size = 0x38;
    // a null's data
    u32 null_pos = 0x00, null_scale = 0x10, null_alpha = 0x20;
    // a text's data
    u32 text_pos = 0x18, text_size = 0x30;
    // the screens' middles (x) and the y one, in pixels: a group's place is measured from them
    float top_centre = 200.0f, touch_centre = 160.0f, middle_y = 120.0f;
};
constexpr PaneLayout PANE{};
struct PaneNote {
    u32 hash = 0, address = 0;
    s32 parent = -1;             // its parent's index (panes_*), -1: the group's own
    u8 kind = 0xff, depth = 0;
    bool shown = false;          // its own shown bit (alpha, colours) and its parents'
    bool solid = false;          // shown, a sprite with a size, or a null over such
    bool glyph = false;          // a text's glyphs (the null of no name, its sprites): no entry of a list
    bool lr_name = false;        // its name says an L or R button's icon (NameShowsLR)
    bool flipped = false;        // a sprite drawn mirrored (its flags' bit 4)
    s32 code = -1;               // a glyph sprite's character (GlyphCode), -1: none
    float x0 = 0, y0 = 0, x1 = 0, y1 = 0;  // in its own screen's pixels (a null: its shown descendants' box)
};
struct GroupNote {
    u32 hash = 0, address = 0;
    bool from_touch = false;     // a touch-screen group drawn on the top screen (its pixels the touch screen's)
    Move move{1, 0, 0};          // its move on the top screen (OneScreen's, MoveDrawn)
    u32 first = 0, count = 0;    // its panes, in panes_*
    float x0 = 0, y0 = 0, x1 = 0, y1 = 0;  // its solid panes' box, in its own screen's pixels (x0 == x1: none)
};
std::vector<GroupNote> groups_seen, groups_shown;  // this frame's (NotePanes), the last frame's (under game_state_mutex)
std::vector<PaneNote> panes_seen, panes_shown;
bool panes_wanted = false;   // a menu was open the last frame: the panes are noted
u32 moved_object = 0;        // the object MoveDrawn was called for last, with its move (JapaneseMenuObject)
Move moved_move;
constexpr std::size_t PANES_MAX = 8000, GROUPS_MAX = 256;

/// A float of the game's data that can be a place or a size (NaN otherwise).
float PlaceF(RCtx* ctx, u32 a) {
    const float f = ReadF32(ctx, a);
    return std::isfinite(f) && std::fabs(f) < 8192.0f ? f : NAN;
}

// ── (the PC's menu wheel: Mh4gMenuShowsLR) Whether the menus on the top screen show an L or R button's icon (a list that
// pages with L / R): the wheel is L / R there, the D-pad's Left / Right elsewhere. TODO(in-game data): not calibrated
// yet (the F8 dumps print each pane's name and each text's glyphs: find the L / R icons' there and add them to
// LR_PANES / LR_GLYPHS). Until then it goes by
//   - a pane's name (PANE.name: read, not checked against the hash) that says a button's icon and L or R (NameShowsLR),
//   - a text of one character, the small (ASCII) font's 'L' or 'R' (a letter on a button's picture),
//   - LR_PANES (pane name hashes) and LR_GLYPHS (the big font's cells, GlyphCode), from dumps,
//   - a page counter: "<< 1 / 15 >>", a small arrow and its mirror image (sprites of one size, the right one flipped) on
//     one line with the small font's '/' between them (the box's, the pouch's, the shops' pages: seen in every F8 dump
//     of 2026-12 with pages, e.g. the item box's 4940CB10 "1 / 15" at the top right, the pouch's 8A6B69C3 "1 / 2"; MH4G
//     pages those with L / R).
// The fonts are fixed pictures (a glyph's sprite has 0x80000000 | the page as its texture, its UV the cell): the small
// font one row of 9 x 16 cells from ' ' (u = (c - 0x20) * 9 / 1024), the big one pages of 64 x 64 cells of 16.
constexpr u32 LR_PANES[] = {0};      // TODO(in-game data): the L / R icons' pane hashes (0: none known)
constexpr s32 LR_GLYPHS[] = {-1};    // TODO(in-game data): the big font's L / R icon cells (GLYPH_BIG + ...; -1: none)
constexpr bool kPagerIsLR = false;  // (the page counter as an L / R sign: off, see UpdateMenuLR)
constexpr s32 GLYPH_BIG = 0x10000;   // GlyphCode's big-font cells: GLYPH_BIG + page * 4096 + row * 64 + column

/// A glyph sprite's character: the small font's ASCII code, or GLYPH_BIG + the big font's cell; -1: not a glyph's.
s32 GlyphCode(u32 texture, float u, float v, float width) {
    if (!(texture & PANE.sprite_glyph_bit) || !std::isfinite(u) || !std::isfinite(v) || !std::isfinite(width)) return -1;
    if (std::fabs(width - 9.0f / 1024.0f) < 0.0005f) {  // (the small font: one row)
        const long c = std::lround(u * 1024.0f / 9.0f) + 0x20;
        return c >= 0x20 && c < 0x7f ? static_cast<s32>(c) : -1;
    }
    if (std::fabs(width - 1.0f / 64.0f) < 0.0005f) {
        const long col = std::lround(u * 64.0f), row = std::lround(v * 64.0f);
        if (col < 0 || col > 63 || row < 0 || row > 63) return -1;
        return GLYPH_BIG + static_cast<s32>((texture & 0xff) * 4096 + row * 64 + col);
    }
    return -1;
}

/// A pane's (or group's) name, `pointer` its PANE.name: at most 16 printable characters, "" otherwise.
std::string PaneName(RCtx* ctx, u32 pointer) {
    std::string n;
    if (!DataPointer(pointer) || !DataPointer(pointer + 12)) return n;
    for (u32 i = 0; i < 16; ++i) {
        const u8 c = static_cast<u8>(rd8(ctx, pointer + i));
        if (c == 0) break;
        if (c < 0x20 || c >= 0x7f) return {};
        n += static_cast<char>(c);
    }
    return n;
}

/// A name that says an L or R button's icon: an "l" or "r" word (letters between other characters) with a button's or
/// an icon's ("btn", "button", "botan", "icon", "key", ...), or one word of both ("lbtn", "btnr", "ricon", ...).
bool NameShowsLR(const std::string& name) {
    static constexpr const char* KINDS[] = {"btn", "button", "botan", "bt", "icon", "ico", "key", "pad"};
    std::vector<std::string> words;
    std::string w;
    for (const char ch : name + "_") {
        if (std::isalpha(static_cast<unsigned char>(ch))) {
            w += static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        } else if (!w.empty()) {
            words.push_back(w), w.clear();
        }
    }
    bool letter = false, kind = false;
    for (const std::string& x : words) {
        letter |= x == "l" || x == "r";
        for (const char* k : KINDS) {
            kind |= x == k;
            if (x == std::string("l") + k || x == std::string("r") + k || x == std::string(k) + "l" ||
                x == std::string(k) + "r")
                return true;
        }
    }
    return letter && kind;
}

/// NameShowsLR of the name at `pointer` (pane `hash`'s), kept per pointer (the layouts' names stay put while loaded).
bool PaneNameShowsLR(RCtx* ctx, u32 pointer, u32 hash) {
    struct Known {
        u32 hash;
        bool lr;
    };
    static std::unordered_map<u32, Known> known;  // (game thread)
    if (pointer == 0) return false;
    if (const auto it = known.find(pointer); it != known.end() && it->second.hash == hash) return it->second.lr;
    if (known.size() > 65536) known.clear();
    const bool lr = NameShowsLR(PaneName(ctx, pointer));
    known[pointer] = Known{hash, lr};
    return lr;
}

/// The panes from `pane` on (its siblings after it) and their children, depth first: noted in panes_seen with their
/// boxes in their screen's pixels (`centre` its middle's x), from the parent's place (x, y: layout units, the pixel
/// centre - x, middle - y) and scale (sx, sy). `glyph`: under a text's glyphs' null.
void WalkPanes(RCtx* ctx, u32 pane, s32 parent, float x, float y, float sx, float sy, bool shown, bool glyph, int depth,
               float centre) {
    const PaneLayout& L = PANE;
    for (int n = 0; DataPointer(pane) && n < 512 && panes_seen.size() < PANES_MAX; ++n, pane = rd32(ctx, pane + L.next)) {
        PaneNote p;
        p.hash = rd32(ctx, pane + L.hash), p.address = pane, p.parent = parent, p.depth = static_cast<u8>(depth);
        const u32 data = rd32(ctx, pane + L.data);
        const u8 kind = static_cast<u8>(rd8(ctx, pane + L.kind));
        const bool sprite = kind == L.kind_sprite, null = kind == L.kind_null, text = kind == L.kind_text;
        p.kind = sprite ? 0 : null ? 1 : text ? 2 : kind;
        p.glyph = glyph || (null && p.hash == 0);
        if (!p.glyph && p.hash != 0) p.lr_name = PaneNameShowsLR(ctx, rd32(ctx, pane + L.name), p.hash);
        float px = 0, py = 0, scx = 1, scy = 1, w = 0, h = 0;
        u32 origin = 0;
        bool own = true;
        if (DataPointer(data) && (sprite || null || text)) {
            const u32 at = text ? L.text_pos : sprite ? L.sprite_pos : L.null_pos;
            px = PlaceF(ctx, data + at), py = PlaceF(ctx, data + at + 4);
            if (sprite) {
                w = PlaceF(ctx, data + L.sprite_size), h = PlaceF(ctx, data + L.sprite_size + 4);
                scx = PlaceF(ctx, data + L.sprite_scale), scy = PlaceF(ctx, data + L.sprite_scale + 4);
                const u32 flags = rd32(ctx, data + L.sprite_flags);
                origin = flags & L.sprite_origin_mask;
                p.flipped = (flags & L.sprite_flipped_bit) != 0;
                bool clear = true;  // (all four colours' alpha 0)
                for (u32 i = 0; i < 4 && clear; ++i) clear = rd8(ctx, data + L.sprite_colours + 4 * i + 3) == 0;
                own = (flags & L.sprite_shown_bit) && !clear && !(ReadF32(ctx, data + L.sprite_alpha) <= 0.0f);
                if (glyph)
                    p.code = GlyphCode(rd32(ctx, data + L.sprite_texture), ReadF32(ctx, data + L.sprite_uv),
                                       ReadF32(ctx, data + L.sprite_uv + 4), ReadF32(ctx, data + L.sprite_uv_size));
            } else if (null) {
                scx = PlaceF(ctx, data + L.null_scale), scy = PlaceF(ctx, data + L.null_scale + 4);
                own = !(ReadF32(ctx, data + L.null_alpha) <= 0.0f);
            }
        }
        if (!std::isfinite(px) || !std::isfinite(py)) px = py = 0, own = false;
        if (!std::isfinite(scx) || !std::isfinite(scy)) scx = scy = 1;
        if (!std::isfinite(w) || !std::isfinite(h)) w = h = 0;
        p.shown = shown && own;
        const float cx = x + sx * px, cy = y + sy * py;
        if (sprite && w > 0 && h > 0) {
            // (pixel = centre - place; the origin a fraction of the size, column by column)
            const float ww = w * scx * sx, hh = h * scy * sy;
            const float fx = origin > 8 ? 0.0f : static_cast<float>(origin / 3) / 2.0f;
            const float fy = origin > 8 ? 0.0f : static_cast<float>(origin % 3) / 2.0f;
            const float ax = centre - cx - fx * ww, ay = L.middle_y - cy - fy * hh;
            p.x0 = std::min(ax, ax + ww), p.x1 = std::max(ax, ax + ww), p.y0 = std::min(ay, ay + hh),
            p.y1 = std::max(ay, ay + hh);
            p.solid = p.shown && p.x1 - p.x0 >= 1 && p.y1 - p.y0 >= 1;
        }
        const s32 index = static_cast<s32>(panes_seen.size());
        panes_seen.push_back(p);
        const u32 child = rd32(ctx, pane + L.child);
        if (DataPointer(child) && depth < 12) {
            const std::size_t from = panes_seen.size();
            WalkPanes(ctx, child, index, cx, cy, null ? sx * scx : sx, null ? sy * scy : sy, p.shown, p.glyph,
                      depth + 1, centre);
            if (null) {  // (a null: its shown descendants' box)
                PaneNote& q = panes_seen[index];
                bool any = false;
                for (std::size_t i = from; i < panes_seen.size(); ++i) {
                    const PaneNote& c = panes_seen[i];
                    if (!c.solid) continue;
                    if (!any) q.x0 = c.x0, q.y0 = c.y0, q.x1 = c.x1, q.y1 = c.y1, any = true;
                    else q.x0 = std::min(q.x0, c.x0), q.y0 = std::min(q.y0, c.y0), q.x1 = std::max(q.x1, c.x1),
                         q.y1 = std::max(q.y1, c.y1);
                }
                q.solid = any && q.shown;
            }
        }
    }
}

// ── (the PC's menu dump, F8: Mh4gRequestMenuDump) For one frame while a menu is open, every layout group drawn on either
// screen (shown or not): its constants, its move, and its panes' raw bytes (the pane object's and its kind's data's, as
// WalkPanes reads them through PANE), to calibrate PaneLayout. DumpText (below, with the menu mouse) writes it out at the
// frame's end (FrameState).
struct DumpPane {
    u32 address = 0, data = 0;
    s32 parent = -1;             // its parent's index in dump_panes, -1: the group's own
    u8 depth = 0, kind = 0;
    u8 raw[0x100] = {}, raw_data[0x100] = {};
    bool data_read = false;
    std::string name;            // its name (PANE.name), "" unreadable
};
struct DumpGroup {
    u32 hash = 0, address = 0, flags = 0, screen = 0, constants = 0;
    float c[24] = {};            // the object's constants as the hook sees them (after OneScreen's move)
    bool from_touch = false, moved = false;
    Move move{1, 0, 0};
    s32 noted = -1;              // its GroupNote in groups_seen (then groups_shown), -1: not noted
    u32 first = 0, count = 0;    // in dump_panes
    u8 raw[0x100] = {};
    std::string name;            // its name (+ 4, as a pane's), "" unreadable
};
std::atomic<bool> dump_asked{false};
std::atomic<bool> dump_any{false};  // (the watch mode's: a dump with no menu open too)
bool dumping = false;            // this frame's groups go to the dump (game thread)
float dump_x = NAN, dump_y = NAN;  // the pointer on the top screen (400 x 240), as asked (under game_state_mutex)
std::vector<DumpGroup> dump_groups;
std::vector<DumpPane> dump_panes;
std::string dump_text;           // the dump written (under game_state_mutex)
bool dump_ready = false;
constexpr std::size_t DUMP_PANES_MAX = 1500, DUMP_GROUP_PANES = 240, DUMP_GROUPS_MAX = 128, DUMP_BYTES_MAX = 8u << 20;
std::string DumpText();          // (with the menu mouse, below)
/// (the PC's fast menu cursor, below with the menu mouse) Each frame's end, under game_state_mutex: the list under the
/// pointer read, its cursor variable learned, a jump written and checked.
void FastCursorFrame(RCtx* ctx, bool loading);
/// (with the menu mouse, below) Each frame's end, after the groups swap: which list group has the input focus.
void UpdateActiveList();

/// `n` bytes of the game's memory at `a` (little-endian words), if it is data; zeros otherwise.
bool ReadRaw(RCtx* ctx, u32 a, u8* out, u32 n) {
    std::memset(out, 0, n);
    if (!DataPointer(a) || !DataPointer(a + n - 4)) return false;
    for (u32 i = 0; i < n; i += 4) {
        const u32 w = rd32(ctx, a + i);
        out[i] = static_cast<u8>(w), out[i + 1] = static_cast<u8>(w >> 8), out[i + 2] = static_cast<u8>(w >> 16),
        out[i + 3] = static_cast<u8>(w >> 24);
    }
    return true;
}

void DumpWalk(RCtx* ctx, u32 pane, s32 parent, int depth, std::size_t limit) {
    for (int n = 0; DataPointer(pane) && n < 512 && dump_panes.size() < limit; ++n,
             pane = rd32(ctx, pane + PANE.next)) {
        DumpPane d;
        d.address = pane, d.parent = parent, d.depth = static_cast<u8>(depth);
        d.data = rd32(ctx, pane + PANE.data), d.kind = static_cast<u8>(rd8(ctx, pane + PANE.kind));
        ReadRaw(ctx, pane, d.raw, sizeof d.raw);
        d.data_read = ReadRaw(ctx, d.data, d.raw_data, sizeof d.raw_data);
        d.name = PaneName(ctx, rd32(ctx, pane + PANE.name));
        const s32 index = static_cast<s32>(dump_panes.size());
        dump_panes.push_back(d);
        const u32 child = rd32(ctx, pane + PANE.child);
        if (DataPointer(child) && depth < 12) DumpWalk(ctx, child, index, depth + 1, limit);
    }
}

void DumpGroupDrawn(RCtx* ctx, u32 object, u32 constants, u32 screen, s32 noted) {
    if (dump_groups.size() >= DUMP_GROUPS_MAX) return;
    DumpGroup g;
    g.hash = rd32(ctx, object), g.address = object, g.flags = rd32(ctx, object + PANE.group_flags), g.screen = screen;
    g.constants = constants;
    for (int i = 0; i < 24; ++i) g.c[i] = ReadF32(ctx, constants + 4 * static_cast<u32>(i));
    g.from_touch = OneScreen::FromTouchScreen(object);
    if (moved_object == object) g.moved = true, g.move = moved_move;
    g.noted = noted;
    ReadRaw(ctx, object, g.raw, sizeof g.raw);
    g.name = PaneName(ctx, rd32(ctx, object + PANE.name));
    g.first = static_cast<u32>(dump_panes.size());
    // (a hidden group: no panes; at most DUMP_GROUP_PANES of one group, so the menus' are there after the HUD's)
    if (g.flags & PANE.group_shown_bit)
        DumpWalk(ctx, rd32(ctx, object + PANE.group_first), -1, 0,
                 std::min(DUMP_PANES_MAX, dump_panes.size() + DUMP_GROUP_PANES));
    g.count = static_cast<u32>(dump_panes.size()) - g.first;
    dump_groups.push_back(g);
}

/// (JapaneseMenuObject) A group drawn on the top screen while a menu is open: its panes noted.
// (the PC's watch mode: Mh4gSceneGroups) The shown groups of either screen this frame (hash, screen), the last frame's
std::vector<u32> scene_seen, scene_shown;  // (scene_shown under game_state_mutex)
constexpr std::size_t SCENE_MAX = 256;
// (the PC's hunt HUD: Mh4gSpecialAttackShown) The touch screen's top bar (ui002_up_bar00) right button: its special
// attack icon (ui002_icon02_01) shown, or its kick icon (ui002_icon02) - the same button, by the weapon drawn or not
constexpr u32 TOP_BAR_GROUP = 0x0FC2D1CBu, TOP_BAR_SPECIAL_ICON = 0xE7EA090Cu, TOP_BAR_KICK_ICON = 0x8019DD7Eu;
int top_bar_special_seen = 0;  // this frame's: 0 the bar not drawn, 1 drawn without either, 2 special attack, 3 kick
std::atomic<int> top_bar_special_shown{0};    // the last frame's
/// The sprite named `hash` from `pane` on (its siblings and their children): 1 shown, 0 hidden, -1 none.
int SpriteShownNamed(RCtx* ctx, u32 pane, u32 hash, int depth) {
    const PaneLayout& L = PANE;
    for (int n = 0; DataPointer(pane) && n < 128; ++n, pane = rd32(ctx, pane + L.next)) {
        if (rd32(ctx, pane + L.hash) == hash) {
            const u32 data = rd32(ctx, pane + L.data);
            if (rd8(ctx, pane + L.kind) != L.kind_sprite || !DataPointer(data)) return 0;
            return (rd32(ctx, data + L.sprite_flags) & L.sprite_shown_bit) && !(ReadF32(ctx, data + L.sprite_alpha) <= 0.0f) ? 1 : 0;
        }
        const u32 child = rd32(ctx, pane + L.child);
        if (DataPointer(child) && depth < 8) {
            if (const int r = SpriteShownNamed(ctx, child, hash, depth + 1); r >= 0) return r;
        }
    }
    return -1;
}
// (2026-12-14, the owner's: the wheel shows the item bar's neighbours with a bow or a bowgun too, without their coating
// / ammo list) The bar's open bit is the game's "L held", which opens ui205_archer_base (a bow's coatings) and
// ui205_bowgun_base (a bowgun's ammo) as well: while the wheel holds the bar open (ItemOpenTimed, not the player's L or a
// finger's hold), those two are drawn off the screen
constexpr u32 BOW_COATING_LIST = 0x18AFCC8Cu, BOWGUN_AMMO_LIST = 0x68DBFF2Au;
void NotePanes(RCtx* ctx, u32 object, u32 constants, u32 screen) {
    s32 noted = -1;
    if (screen == 0 && ItemOpenTimed() && !item_open_asked.load(std::memory_order_relaxed)) {
        const u32 hash = rd32(ctx, object);
        if (hash == BOW_COATING_LIST || hash == BOWGUN_AMMO_LIST)
            WriteF32(ctx, constants + PANE.constants_y, ReadF32(ctx, constants + PANE.constants_y) + 2000.0f);
    }
    if (rd32(ctx, object) == TOP_BAR_GROUP && (rd32(ctx, object + PANE.group_flags) & PANE.group_shown_bit))
    {
        const u32 first = rd32(ctx, object + PANE.group_first);
        top_bar_special_seen = SpriteShownNamed(ctx, first, TOP_BAR_SPECIAL_ICON, 0) == 1 ? 2
                               : SpriteShownNamed(ctx, first, TOP_BAR_KICK_ICON, 0) == 1 ? 3 : 1;
    }
    if (scene_seen.size() < SCENE_MAX && (rd32(ctx, object + PANE.group_flags) & PANE.group_shown_bit))
        scene_seen.push_back(rd32(ctx, object) ^ (screen ? 0x80000000u : 0u)) ;
    [&] {
        if (!panes_wanted || screen != 0 || groups_seen.size() >= GROUPS_MAX || panes_seen.size() >= PANES_MAX) return;
        if (!(rd32(ctx, object + PANE.group_flags) & PANE.group_shown_bit)) return;  // (the group's flags: shown)
        const float gx = PlaceF(ctx, constants + PANE.constants_x), gy = PlaceF(ctx, constants + PANE.constants_y);
        if (!std::isfinite(gx) || !std::isfinite(gy)) return;
        GroupNote g;
        g.hash = rd32(ctx, object), g.address = object;
        g.from_touch = OneScreen::FromTouchScreen(object);
        if (moved_object == object) g.move = moved_move;
        g.first = static_cast<u32>(panes_seen.size());
        WalkPanes(ctx, rd32(ctx, object + PANE.group_first), -1, gx, gy, 1.0f, 1.0f, true, false, 0,
                  g.from_touch ? PANE.touch_centre : PANE.top_centre);
        g.count = static_cast<u32>(panes_seen.size()) - g.first;
        bool any = false;
        for (u32 i = g.first; i < g.first + g.count; ++i) {
            const PaneNote& c = panes_seen[i];
            if (!c.solid || c.kind == 1) continue;
            if (!any) g.x0 = c.x0, g.y0 = c.y0, g.x1 = c.x1, g.y1 = c.y1, any = true;
            else g.x0 = std::min(g.x0, c.x0), g.y0 = std::min(g.y0, c.y0), g.x1 = std::max(g.x1, c.x1),
                 g.y1 = std::max(g.y1, c.y1);
        }
        noted = static_cast<s32>(groups_seen.size());
        groups_seen.push_back(g);
    }();
    if (dumping) DumpGroupDrawn(ctx, object, constants, screen, noted);
}

// (Mh4gMenuShowsLR) The last frame's reading, under game_state_mutex: -1 no menu's groups noted, 0 no L / R icon, 1 one.
int menu_lr = -1;
u32 menu_lr_group = 0, menu_lr_pane = 0;
std::string menu_lr_why;     // how it was found (the log, the dump)

/// Each frame's end, after the groups swap (under game_state_mutex): whether a shown group of the top screen's
/// (groups_shown) shows an L or R button's icon (the menu wheel's L / R), and why. A change goes to the log once.
void UpdateMenuLR() {
    int lr = groups_shown.empty() ? -1 : 0;
    u32 group = 0, pane = 0;
    std::string why;
    const auto& P = panes_shown;
    for (const GroupNote& g : groups_shown) {
        for (u32 i = g.first; i < g.first + g.count && lr != 1; ++i) {
            const PaneNote& p = P[i];
            if (!p.shown) continue;
            if (!p.glyph && p.hash != 0) {
                bool known = false;
                for (const u32 h : LR_PANES) known |= h != 0 && h == p.hash;
                if (known || p.lr_name) {
                    lr = 1, group = g.hash, pane = p.hash;
                    why = known ? "a known L/R pane" : "its name";
                }
                continue;
            }
            if (p.kind != PANE.kind_null || p.hash != 0) continue;
            // a text's glyphs (the null of no name): its sprites' characters
            s32 one = -1;
            int count = 0;
            bool big = false;
            for (u32 k = i + 1; k < g.first + g.count && P[k].depth > p.depth; ++k) {
                const PaneNote& c = P[k];
                if (!c.shown || c.code < 0) continue;
                for (const s32 cell : LR_GLYPHS) big |= cell >= 0 && cell == c.code;
                if (c.code != one) one = c.code, ++count;  // (a glyph and its shadow: one character twice)
            }
            if (big || (count == 1 && (one == 'L' || one == 'R'))) {
                lr = 1, group = g.hash, pane = p.address;
                why = big ? "a known L/R glyph" : fmt::format("a text '{}'", static_cast<char>(one));
            }
        }
        // a page counter: a small arrow, its mirror image to the right on the same line, a '/' between them
        // (off: the pouch and the combine list have one too and the user wants Left/Right there)
        for (u32 i = g.first; kPagerIsLR && i < g.first + g.count && lr != 1; ++i) {
            const PaneNote& a = P[i];
            const float w = a.x1 - a.x0, h = a.y1 - a.y0;
            if (a.kind != PANE.kind_sprite || a.glyph || !a.solid || a.flipped || w < 4 || w > 14 || h < 8 || h > 20)
                continue;
            for (u32 j = g.first; j < g.first + g.count && lr != 1; ++j) {
                const PaneNote& b = P[j];
                if (b.kind != PANE.kind_sprite || b.glyph || !b.solid || !b.flipped) continue;
                if (std::fabs(b.x1 - b.x0 - w) > 0.5f || std::fabs(b.y1 - b.y0 - h) > 0.5f ||
                    std::fabs(b.y0 - a.y0) > 1.5f || b.x0 - a.x1 < 10 || b.x0 - a.x1 > 120)
                    continue;
                const float cy = (a.y0 + a.y1) / 2;
                for (u32 k = g.first; k < g.first + g.count; ++k) {
                    const PaneNote& c = P[k];
                    const float cx = (c.x0 + c.x1) / 2;
                    if (c.code == '/' && c.shown && cx > a.x1 && cx < b.x0 && std::fabs((c.y0 + c.y1) / 2 - cy) < 8) {
                        lr = 1, group = g.hash, pane = a.hash;
                        why = fmt::format("a page counter's arrows at {:.0f},{:.0f}", a.x0, a.y0);
                        break;
                    }
                }
            }
        }
        if (lr == 1) break;
    }
    if (lr != menu_lr || group != menu_lr_group) {
        if (lr == 1) LogInfo("MH4G menus: L/R icon shown (group {:08X}, pane {:08X}: {})", group, pane, why);
        else if (lr == 0 && menu_lr == 1) LogInfo("MH4G menus: no L/R icon shown");
    }
    menu_lr = lr, menu_lr_group = group, menu_lr_pane = pane, menu_lr_why = why;
}
#endif

/// OneScreen's move observer: the move a tap group was drawn with on the top screen.
void MoveDrawn(RCtx* ctx, u32 object, float scale, float tx, float ty) {
#ifndef __ANDROID__
    moved_object = object, moved_move = Move{scale, tx, ty};
#endif
    const u32 hash = rd32(ctx, object);
    for (int i = 0; i < 5; ++i) {
        if (hash == TAP_GROUPS[i]) drawn[i] = Move{scale, tx, ty};
    }
    for (int i = 0; i < MENU_GROUP_COUNT; ++i) {
        if (hash == MENU_GROUPS[i].hash) menu_drawn[i] = Move{scale, tx, ty};
    }
}

/// (jpn_note_layout) An object drawn on `screen`: the item bar on the top screen, a navigable menu's group on either.
void NoteLayout(RCtx* ctx, u32 object, u32 screen) {
    const u32 hash = rd32(ctx, object);
    if (screen == 0 && hash == ITEM_BAR_GROUP) item_bar_drawn = true;
    if (!(rd32(ctx, object + 0x44) & 0x400)) return;  // (the group's flags: shown)
    for (const u32 h : NAVIGATION_GROUPS) {
        if (hash == h) navigation_drawn = true;
    }
    if (screen != 0) {  // (on the touch screen, where the game has it: no move)
        for (int i = 0; i < MENU_GROUP_COUNT; ++i) {
            if (hash == MENU_GROUPS[i].hash) menu_touch_drawn |= 1u << i;
        }
    }
}

/// (item_input) The app's finger on the item bar: holds it open, and steps it (ItemBarHold and ItemBarStep's, with
/// this game's functions; no sound).
void ItemInput(RCtx* ctx, u32 hunter, bool enabled) {
    const u32 items = hunter ? rd32(ctx, hunter + HUNTER_ITEMS) : 0;
    const u32 previous = item_info_open;
    const u32 open =
        enabled && HeapPointer(items) && (item_open_asked.load(std::memory_order_relaxed) || ItemOpenTimed()) ? items : 0;
    if (HeapPointer(previous) && previous == items && previous != open) {
        wr32(ctx, previous + ITEMS_FLAGS, rd32(ctx, previous + ITEMS_FLAGS) & ~ITEMS_FLAG_OPEN);
    }
    if (open) wr32(ctx, open + ITEMS_FLAGS, rd32(ctx, open + ITEMS_FLAGS) | ITEMS_FLAG_OPEN);
    item_info_open = open;

    const int pick = item_pick_asked.load(std::memory_order_relaxed);
    const int steps = item_steps_asked.load(std::memory_order_relaxed);
    if (steps == 0 && pick < 0) return;
    const u32 holder = enabled ? rd32(ctx, QUEST_HOLDER) : 0;
    const u32 state = hunter ? rd32(ctx, hunter + HUNTER_STATE) : 0;
    if (HeapPointer(items) && HeapPointer(holder) && HeapPointer(state)) {
        const u8 mode = rd8(ctx, state + STATE_MODE);
        const u16 action = rd16(ctx, state + STATE_MODE_ACTION);
        if (mode != 8 && mode != 9 && !(mode == 6 && action == 0x1a) && !(mode == 0 && (action == 0x78 || action == 0x79)) &&
            CallGame(ctx, FN_IS_LOCAL, {hunter}) != 0 && CallGame(ctx, FN_HOLDER_ASK, {holder, 5}) == 0 &&
            CallGame(ctx, FN_HOLDER_ENDING, {holder}) == 0) {
            if (pick >= 0) {  // (the item wheel's: that slot selected at once, if it holds an item)
                item_pick_asked = -1;
                if (pick < static_cast<int>(BAR_ITEM_SLOTS) && rd16(ctx, state + STATE_POUCH + 4 * static_cast<u32>(pick)) != 0) {
                    wr16(ctx, items + ITEMS_SLOT, static_cast<u16>(pick));
                    item_pick_done.fetch_add(1, std::memory_order_relaxed);
                }
                return;
            }
            const u32 slot = rd16(ctx, items + ITEMS_SLOT);
            const u32 next = CallGame(ctx, FN_ITEM_NEXT, {hunter, slot, steps < 0 ? 1u : 0u});
            wr16(ctx, items + ITEMS_SLOT, static_cast<u16>(next));
            wr8(ctx, items + ITEMS_TURN, static_cast<u8>(rd8(ctx, items + ITEMS_TURN) | (steps > 0 ? 2 : 4)));
            item_steps_asked.fetch_sub(steps > 0 ? 1 : -1, std::memory_order_relaxed);
            return;
        }
    }
    if (SteadyNs() - item_steps_at.load(std::memory_order_relaxed) > ITEM_STEP_KEEP) item_steps_asked = 0;
    if (pick >= 0 && SteadyNs() - item_pick_at.load(std::memory_order_relaxed) > ITEM_STEP_KEEP) item_pick_asked = -1;
}

/// (town_navigation) The lobby's busy byte, as UpdateGameState reads it (its stale case after the touch screen's three
/// menus included).
bool TownBusy(RCtx* ctx, u32 lobby, int* panel) {
    if (!HeapPointer(lobby) || rd32(ctx, lobby) != VT_CLBMAIN) return false;
    *panel = rd8(ctx, lobby + LOBBY_PANEL);
    const bool busy = rd8(ctx, lobby + LOBBY_BUSY) != 0;
    const bool rest = *panel == 2 || *panel == 18;
    if (*panel == 5 || *panel == 8 || *panel == 11) town_from_subpanel = true;
    if (!busy || !rest) town_busy_stale = false;
    if (rest) {
        if (busy && town_from_subpanel) town_busy_stale = true;
        town_from_subpanel = false;
    }
    return busy && !town_busy_stale;
}

/// (jpn_frame_state) UpdateGameState for this game, once a frame after the game's: where it is, whether a menu has the
/// buttons (a navigable menu's group drawn, or a tap group projected, counts), the hunter's weapon, the item bar.
// ── (2026-12-13, the mouse aim for the bow and the bowguns) A probe for the aim's fields in MH4G: with a bow or a
// bowgun out in a quest, the u16s of the hunter ([0, 0xb400)) and of sMhCamera ([0xd00, 0x1800)) that change while the
// circle pad is pushed (the mouse in the aim mode pushes it) and not in the calm before it, logged at the end of each
// push of 10 frames or more ("aim probe:" lines), with the hunter's action and the stick's bits; the action's changes
// and the camera's mode bits (+0xe30) logged as they change. Off with aim_probe = off in mh4u.ini.
struct ProbeRegion {
    char tag;
    u32 base = 0, size = 0;
    std::vector<u16> last, lo, hi;
    std::vector<u32> moved[5];  // frames each changed: 0 calm, 1-4 the stick's bit 0x10000 << (k - 1) alone
};
// (probe 2) While a bow or bowgun is out and the hunter stands still: per stick bit (one at a time) and calm, how often
// each u16 of the hunter [0, 0x10000), its state object [0, 0x1000) and sMhCamera [0, 0x2000) changes; every 300 such
// frames the fields that change in most frames of one direction and in few calm ones, with their range ("aim probe2:")
void ProbeStep(RCtx* ctx, ProbeRegion& r, u32 base, u32 size, int k) {
    const u32 n = size / 2;
    if (r.base != base || r.last.size() != n) {
        r.base = base, r.size = size, r.last.assign(n, 0), r.lo.assign(n, 0xffff), r.hi.assign(n, 0);
        for (auto& m : r.moved) m.assign(n, 0);
        for (u32 i = 0; i < n; ++i) r.last[i] = static_cast<u16>(rd16(ctx, base + 2 * i));
        return;
    }
    for (u32 i = 0; i < n; ++i) {
        const u16 v = static_cast<u16>(rd16(ctx, base + 2 * i));
        if (v != r.last[i]) {
            ++r.moved[k][i];
            if (k) r.lo[i] = std::min(r.lo[i], v), r.hi[i] = std::max(r.hi[i], v);
        }
        r.last[i] = v;
    }
}
void ProbeLog(ProbeRegion& r, const u32 frames[5]) {
    for (int k = 1; k <= 4; ++k) {
        if (frames[k] < 8) continue;
        std::vector<std::pair<float, u32>> best;
        for (u32 i = 0; i < r.last.size(); ++i) {
            const float on = r.moved[k][i] / float(frames[k]), off = frames[0] ? r.moved[0][i] / float(frames[0]) : 0.0f;
            if (on >= .3f && off <= .15f) best.push_back({on - off, i});
        }
        std::sort(best.begin(), best.end(), [](auto& x, auto& y) { return x.first > y.first; });
        std::string out;
        for (size_t j = 0; j < best.size() && j < 24; ++j) {
            const u32 i = best[j].second;
            out += fmt::format(" {}{:x}:{}/{}c{}[{:04x}..{:04x}]={:04x}", r.tag, 2 * i, r.moved[k][i], frames[k], r.moved[0][i], r.lo[i],
                               r.hi[i], r.last[i]);
        }
        LogInfo("aim probe2: stick {:06x} ({} frames, calm {}), {} fields{}", 0x10000u << (k - 1), frames[k], frames[0], best.size(), out);
    }
    for (auto& m : r.moved) std::fill(m.begin(), m.end(), 0);
    std::fill(r.lo.begin(), r.lo.end(), 0xffff), std::fill(r.hi.begin(), r.hi.end(), 0);
}
void AimProbe(RCtx* ctx, u32 hunter, int weapon, int action) {
    static int on = -1;
    if (on < 0) {
        const char* e = std::getenv("MH4G_AIM_PROBE");  // (off unless MH4G_AIM_PROBE=1)
        on = e && e[0] == '1' ? 1 : 0;
    }
    static ProbeRegion body{'H'}, state{'S'}, cam{'C'}, work{'W'};
    static u32 frames[5] = {};
    static int last_action = -1;
    static u32 last_mode = ~0u;
    static float px = 0, pz = 0;
    if (!on || !hunter || (weapon != WEAPON_BOW && weapon != WEAPON_BOWGUN) || WeaponOut(ctx, hunter) != 1) {
        last_action = -1;
        return;
    }
    const u32 camera = rd32(ctx, SCAMERA_INSTANCE), st = rd32(ctx, hunter + HUNTER_STATE);
    if (!HeapPointer(camera) || !HeapPointer(st)) return;
    const u32 mode = rd32(ctx, camera + 0xe30);
    if (action != last_action || mode != last_mode) {
        LogInfo("aim probe: {} action {:04x} camera mode {:08x} facing a350 {:04x} a34c {:04x} d20 {:04x}",
                weapon == WEAPON_BOW ? "bow" : "bowgun", action, mode, rd16(ctx, hunter + 0xa350), rd16(ctx, hunter + 0xa34c),
                rd16(ctx, hunter + 0xd20));
        last_action = action, last_mode = mode;
    }
    const float x = ReadF32(ctx, st + HUNTER_POINT), z = ReadF32(ctx, st + HUNTER_POINT + 8);
    const bool still = std::fabs(x - px) < .5f && std::fabs(z - pz) < .5f;
    px = x, pz = z;
    const u32 stick = (mh4g_aids::pad_held & SMHPAD_STICK) >> 16;
    int k = -1;
    if (stick == 0) k = 0;
    else if (stick == 1 || stick == 2 || stick == 4 || stick == 8) k = stick == 1 ? 1 : stick == 2 ? 2 : stick == 4 ? 3 : 4;
    if (!still || k < 0) k = -1;
    // (probe 3: only while aiming - the bow's aiming mode standing, 0x565 and its turn 0x504; a bowgun's mode-2 camera)
    const bool aiming = weapon == WEAPON_BOW ? action == 0x565 || action == 0x504 : (mode & 2) != 0;
    const u32 wk = rd32(ctx, hunter + 0xa29c);
    if (!aiming || !HeapPointer(wk)) k = -1;
    if (k >= 0) {
        ProbeStep(ctx, body, hunter, 0x10000, k);
        ProbeStep(ctx, state, st, 0x1000, k);
        ProbeStep(ctx, cam, camera, 0x2000, k);
        ProbeStep(ctx, work, wk, 0x800, k);
        ++frames[k];
    }
    static int window_action = -1;
    static u32 window_mode = 0;
    const u32 pushed = frames[1] + frames[2] + frames[3] + frames[4];
    const bool changed = window_action >= 0 && weapon != window_action;  // (probe 3: the window kept across the aim's actions)
    if (pushed >= 240 || (changed && pushed >= 30) || (frames[0] >= 2400 && pushed >= 30)) {
        LogInfo("aim probe2: report ({} action {:04x}, camera mode {:08x})", weapon == WEAPON_BOW ? "bow" : "bowgun",
                window_action, window_mode);
        ProbeLog(body, frames), ProbeLog(state, frames), ProbeLog(cam, frames), ProbeLog(work, frames);
        for (u32& f : frames) f = 0;
    } else if (frames[0] >= 2400 || changed) {
        for (u32& f : frames) f = 0;
        for (ProbeRegion* r : {&body, &state, &cam, &work}) for (auto& m : r->moved) std::fill(m.begin(), m.end(), 0);
    }
    window_action = weapon, window_mode = mode;
}

void FrameState(RCtx* ctx) {
    const u32 control = rd32(ctx, GAME_CONTROL);
    const u8 mode = HeapPointer(control) ? rd8(ctx, control + GAME_CONTROL_MODE) : 0;
    const u32 areas = rd32(ctx, SAREA);
    const u32 count = HeapPointer(areas) ? rd32(ctx, areas + AREA_COUNT) : 0;
    const u32 area = count && count <= 8 ? rd32(ctx, areas + AREA_TABLE + (count - 1) * 4) : 0;
    const u32 scene = HeapPointer(area) ? rd32(ctx, area) : 0;
    int place = -1, front = 0, menu = -1, panel = -1;
    const bool loading = scene == VT_LOADING_0 || scene == VT_LOADING_1;
    switch (scene) {
    case VT_ADEMO:
    case VT_ANEWGAME:
    case VT_ACONTINUE:
        front = 1;
        [[fallthrough]];  // (all three use the front end's controls)
    case VT_AARENA:
        place = GameState::PLACE_OTHER;
        menu = 1;
        break;
    case VT_AVILLAGE:
        place = GameState::PLACE_TOWN;
        break;
    case VT_AQUEST:
        place = GameState::PLACE_QUEST;
        break;
    case 0:
        if (mode == 2) place = GameState::PLACE_TOWN;
        else if (mode == 1 || mode == 5) place = GameState::PLACE_QUEST;
        else if (mode == 3) place = GameState::PLACE_OTHER, menu = 1;
        break;
    default:
        break;
    }
    int weapon = -1, weapon_drawn = 1, action = -1, ranged = 0, bow = 0;
    u32 hunter = 0;
    bool hunt_panels = false, hunt_big = false;
    int panel_types[PANEL_SLOTS] = {}, large = 0, hud_locked = 0;
    if (place == GameState::PLACE_TOWN || place == GameState::PLACE_QUEST) {
        menu = rd8(ctx, GAME_MENU + GAME_MENU_OPEN) != 0 || (rd16(ctx, GAME_MENU + GAME_MENU_WINDOWS) & 15) != 0 ||
               ((mode == 1 || mode == 2) && rd8(ctx, HUD_MENU_PANEL) != 0);
    }
    if (place == GameState::PLACE_TOWN) {
        menu |= TownBusy(ctx, rd32(ctx, LOBBY), &panel) ? 1 : 0;
        weapon_drawn = 0;
    } else if (!loading) {
        town_from_subpanel = town_busy_stale = false;
    }
    if (place == GameState::PLACE_QUEST) {
        const u8 hud = rd8(ctx, QUEST_HUD_STATE);
        const u32 end = scene == VT_AQUEST ? rd32(ctx, area + AQUEST_END_STAGE) : 0;
        menu |= mode == 5 || (end >= AQUEST_END_REWARDS && end < 0x100) || hud == HUD_MENU_OPENING || hud == HUD_MENU ||
                (hud >= HUD_BOX_OPENING && hud <= HUD_DELIVERY);
        hunter = LocalHunter(ctx, &weapon);
        const u8 panel_state = rd8(ctx, QUEST_HUD_PANEL_STATE);
        hunt_panels = !menu && hud == HUD_HUNTING && panel_state != PANELS_BIG;
        hunt_big = hud == HUD_HUNTING && panel_state == PANELS_BIG;
        {  // (the hunt HUD's states, when they change: hud, panel state, a menu)
            static u32 said = ~0u;
            const u32 now = hud | panel_state << 8 | (menu ? 1u : 0u) << 16;
            if (now != said) {
                said = now;
                LogInfo("hunt panels: HUD state {}, panel state {}, menu {}, big panel {} (quest HUD +0x274 {:02X} +0x275 {:02X})",
                        hud, panel_state, menu ? 1 : 0, rd8(ctx, QUEST_HUD + 0x2ab), rd8(ctx, QUEST_HUD + 0x274),
                        rd8(ctx, QUEST_HUD + 0x275));
            }
        }
        // (the target camera, MH4G's driver 0x00b76e50: +0x274 / +0x275 the first / second monster locked onto; it
        // takes the request only for monsters it has met - +0x270 / +0x271 -, a tap before that is refused)
        hud_locked = rd8(ctx, QUEST_HUD + 0x274) & 1 ? 1 : rd8(ctx, QUEST_HUD + 0x275) & 1 ? 2 : 0;
        if (hunt_panels) {
            const u32 covered = rd8(ctx, QUEST_PANELS + PANEL_HIDDEN);
            for (u32 slot = 0; slot < PANEL_SLOTS; ++slot) {
                const u32 t = rd16(ctx, QUEST_PANELS + PANEL_TYPES + 2 * slot);
                panel_types[slot] = covered >> slot & 1 || t > 17 ? 0 : static_cast<int>(t);
            }
        }
        if (mh4g_aids::HuntTableKnown()) {
            const u32 enemies = rd32(ctx, SENEMY);
            if (HeapPointer(enemies)) {
                for (u32 i = 0; i < ENEMY_SLOT_COUNT; ++i) {
                    u32 info = 0;
                    if (LargeMonster(ctx, rd32(ctx, enemies + ENEMY_SLOTS + 4 * i), &info)) ++large;
                }
            }
        }
        if (hunter) {
            const u32 state = rd32(ctx, hunter + HUNTER_STATE);
            weapon_drawn = !HeapPointer(state) || rd8(ctx, state + STATE_WEAPON_OUT) != 0;
            action = rd16(ctx, hunter + HUNTER_ACTION);
            ranged = weapon == WEAPON_BOW ? 1 : weapon == WEAPON_BOWGUN ? 2 : 0;
            bow = BowControlsR(ctx) ? 1 : 0;
        }
    }
    if (navigation_drawn) menu = 1;
    for (const Move& m : drawn) {
        if (m.scale > 0) menu = 1;
    }
    const bool bar = place == GameState::PLACE_QUEST && menu == 0 && hunter != 0 && item_bar_drawn;
    ItemInput(ctx, hunter, bar);
    roster_visible.store(OneScreen::LobbyRosterKept(), std::memory_order_release);

    std::lock_guard lock(game_state_mutex);
    GameState& s = game_state;
    if (!loading) {
        s.place = place;
        s.menu = menu;
        s.front_end = front;
    }
    s.town_panel = panel;
    s.frame = rd32(ctx, FRAME_COUNT);
    s.weapon_drawn = weapon_drawn;
    s.weapon = weapon;
    s.action = action;
    s.ranged = ranged;
    s.aim_reticle = mh4g_aids::aim_reticle_now.load(std::memory_order_relaxed) ? 1 : 0;
    s.bow_type = bow;
    s.item_bar_shown = bar ? 1 : 0;
    {  // (the PC's hunt HUD, and the item shortcut keys' taps: GameState::hunt_panels, touch_items_slot)
        static u64 logged = ~0ull;
        s.hunt_panels = hunt_panels ? 1 : 0;
        s.hunt_big_panel = hunt_big ? 1 : 0;
        if (hunt_panels) {  // (kept through a big panel or a talk: the layout is the same when they come back)
            s.touch_items_slot = -1, s.touch_items_wide = 0;
            u64 key = 0;
            for (u32 slot = 0; slot < PANEL_SLOTS; ++slot) {
                s.panel_types[slot] = panel_types[slot];
                key = key << 8 | static_cast<u64>(panel_types[slot]);
                const int t = panel_types[slot];
                if (s.touch_items_slot < 0 && (t == PANEL_TYPE_ITEMS || (t == PANEL_TYPE_ITEMS_WIDE && slot < 3)))
                    s.touch_items_slot = static_cast<int>(slot), s.touch_items_wide = t == PANEL_TYPE_ITEMS_WIDE ? 1 : 0;
            }
            if (key != logged) {
                logged = key;
                LogInfo("hunt panels: slots (left column, then the right one, top down) {} {} {} | {} {} {}",
                        panel_types[0], panel_types[1], panel_types[2], panel_types[3], panel_types[4], panel_types[5]);
            }
        } else if (place != GameState::PLACE_QUEST) {
            for (int& t : s.panel_types) t = 0;
            s.touch_items_slot = -1, s.touch_items_wide = 0, logged = ~0ull;
        }
        s.large_monsters = place == GameState::PLACE_QUEST ? large : 0;
        const u32 camera = rd32(ctx, SCAMERA);
        s.target_monster = place == GameState::PLACE_QUEST && HeapPointer(camera) ? rd8(ctx, camera + CAMERA_TARGET) : 0;
        if (place == GameState::PLACE_QUEST && s.target_monster == 0) s.target_monster = hud_locked;
    }
    s.item_slot = -1;
    for (u32 i = 0; i < POUCH_ITEM_SLOTS; ++i) s.pouch_item[i] = s.pouch_count[i] = 0;
    if (place == GameState::PLACE_QUEST && hunter) {  // (the item wheel: the pouch and the bar's item)
        const u32 st = rd32(ctx, hunter + HUNTER_STATE), items = rd32(ctx, hunter + HUNTER_ITEMS);
        if (HeapPointer(st) && HeapPointer(items)) {
            s.item_slot = rd16(ctx, items + ITEMS_SLOT);
            for (u32 i = 0; i < POUCH_ITEM_SLOTS; ++i) {
                s.pouch_item[i] = static_cast<std::uint16_t>(rd16(ctx, st + STATE_POUCH + 4 * i));
                s.pouch_count[i] = static_cast<std::uint16_t>(rd16(ctx, st + STATE_POUCH + 4 * i + 2));
            }
        }
        // (the item shortcuts, as the panel's cells read them - 0x00b8a120: the save's + 0x58 + 0xec00, + 0x36 the narrow
        // panel's two, + 0x3a the wide one's four; 0 or 0x790 none)
        const u32 save = rd32(ctx, 0x00fb02a8u);
        for (int i = 0; i < 4; ++i)
            s.shortcut_items[i] = save >= 0x00100000u && (save & 3) == 0 ? rd16(ctx, save + 0x58 + 0xec00 + 0x3a + 2 * i) : 0;
        // (their icons, as the cell's picture gets them - 0x00bf3d74: the item table at 0x00ee2c04, 20 bytes an item, +4 the
        // icon sheet's large cell (ten a row from y 208, 24 pixels each), +5 its colour, an index of the colours at
        // 0x0106aa1c that the game fills as it starts)
        for (int i = 0; i < 4; ++i) {
            s.shortcut_icon[i] = 0, s.shortcut_color[i] = 0, s.shortcut_slot[i] = -1, s.shortcut_count[i] = 0;
            const u32 item = s.shortcut_items[i];
            if (item == 0 || item >= 0x790) continue;
            const u32 row = 0x00ee2c04u + item * 20;
            // (its slot as the game's cell counts it - 0x005ce948: all 46 slots of the bar, the pouch's 24 then the ammo's
            // and the special items' (the endless LV2 stones' and others'); an endless item counts 0xff there, and the
            // bar takes it with no count, 0x00b1ad4c)
            const u32 st = hunter ? rd32(ctx, hunter + HUNTER_STATE) : 0;
            if (HeapPointer(st))
                for (u32 k = 0; k < BAR_ITEM_SLOTS; ++k) {
                    if (rd16(ctx, st + STATE_POUCH + 4 * k) != item) continue;
                    const s16 n = static_cast<s16>(rd16(ctx, st + STATE_POUCH + 4 * k + 2));
                    const bool endless = (rd8(ctx, row + 2) & 0x40) != 0;
                    if (!endless && n <= 0 && s.shortcut_slot[i] >= 0) continue;
                    s.shortcut_slot[i] = static_cast<s8>(k);
                    s.shortcut_count[i] = endless ? -1 : std::max<s16>(n, 0);
                    if (endless || n > 0) break;
                }
            s.shortcut_icon[i] = rd8(ctx, row + 4);
            s.shortcut_color[i] = rd32(ctx, 0x0106aa1cu + 4 * rd8(ctx, row + 5));
        }
    }
    AimProbe(ctx, place == GameState::PLACE_QUEST ? hunter : 0, weapon, action);
    if (mh4g_aids::sight_want) mh4g_aids::SightStep(ctx, place == GameState::PLACE_QUEST ? hunter : 0, true, true);
    // (this profile's top screen is the console's 400 pixels: the bar's selection and name, as UpdateGameState's)
    s.top_width = TOP_ROWS;
    s.item_bar[0] = 273.0f / 400.0f;
    s.item_bar[1] = 193.0f / 240.0f;
    s.item_bar[2] = 378.0f / 400.0f;
    s.item_bar[3] = 239.0f / 240.0f;
    for (int i = 0; i < 5; ++i) {
        visible[i] = drawn[i];
        drawn[i].scale = 0;
    }
    for (int i = 0; i < MENU_GROUP_COUNT; ++i) {
        menu_visible[i] = menu_drawn[i];
        menu_drawn[i].scale = 0;
    }
    menu_touch_visible = menu_touch_drawn;
    menu_touch_drawn = 0;
    item_bar_drawn = navigation_drawn = false;
#ifndef __ANDROID__
    groups_shown.swap(groups_seen), panes_shown.swap(panes_seen);
    groups_seen.clear(), panes_seen.clear();
    scene_shown.swap(scene_seen), scene_seen.clear();
    top_bar_special_shown.store(top_bar_special_seen, std::memory_order_relaxed), top_bar_special_seen = 0;
    panes_wanted = menu == 1 || front == 1;  // (the next frame's groups: their panes while a menu is open)
    UpdateActiveList();
    UpdateMenuLR();
    FastCursorFrame(ctx, loading);
    if (dumping) {  // (the frame dumped: its groups are groups_shown now)
        dumping = false;
        dump_text = DumpText(), dump_ready = true;
        dump_groups.clear(), dump_panes.clear();
    }
    if (dump_asked.load(std::memory_order_relaxed) && (menu == 1 || dump_any.load(std::memory_order_relaxed))) {
        dump_asked = false, dump_any = false;
        dumping = true, dump_groups.clear(), dump_panes.clear();
    }
#endif
}
}  // namespace mh4g

// (jpn_frame) Single-screen mode's placements before the game's frame (in the console's 400 pixels), the state after.
void JapaneseFrame(RCtx* ctx, RFunc original) {
    mh4g_aids::Before(ctx);  // (jpn_before_aids)
    if (const std::string line = OneScreen::Frame(ctx, options.single_screen, false); !line.empty())
        LogInfo("{}", line);
    mh4g_aids::PacedFrame(ctx, original);  // (jpn_run_paced_frame: original(ctx) with the port's pacing)
    mh4g_aids::After(ctx);                 // (jpn_after_aids)
    mh4g::FrameState(ctx);
}

// (jpn_object) The object's scissor and move as the common callback, and what it says of the menus (NoteLayout).
void JapaneseMenuObject(RCtx* ctx, RFunc original) {
    const u32 object = ctx->r[0], draw = ctx->r[1];
    original(ctx);
    const u32 constants = rd32(ctx, draw + CDRAW_OBJECT_CONSTANTS);
    const u32 screen = (rd32(ctx, draw + CDRAW_SCREEN) >> 1) & 0x1f;
    if (constants) mh4g::NoteLayout(ctx, object, screen);
    OneScreen::ObjectScissor(ctx, object, draw, screen);
#ifndef __ANDROID__
    mh4g::moved_object = 0;  // (MoveDrawn's, for this object's NotePanes)
#endif
    if (constants) OneScreen::ObjectConstants(ctx, object, draw, constants, screen);
#ifndef __ANDROID__
    if (constants) mh4g::NotePanes(ctx, object, constants, screen);
#endif
}

} // namespace

void SetPlatform(Platform* p) {
    platform = p ? p : &null_platform;
}

void SetWindowSize(std::uint32_t width, std::uint32_t height) {
    window_width = width;
    window_height = height;
}

void SetShownWidth(float fraction) {
    shown_width.store(fraction > 0.0f && fraction < 1.0f ? fraction : 0.0f, std::memory_order_relaxed);
}

std::vector<std::string> Install(const RCodeInfo& info) {
    std::vector<std::string> log;
    japanese_controls = info.title_id == 0x000400000011D700ull && info.text_crc32 == 0xABC3B6DB;
    // (MH4G: the menus' moves on the top screen, for the taps there: Mh4gTopTap)
    OneScreen::SetMoveObserver(japanese_controls ? mh4g::MoveDrawn : nullptr);
    for (int i = 0; i < 5; ++i) mh4g::drawn[i] = mh4g::visible[i] = {};
    for (int i = 0; i < mh4g::MENU_GROUP_COUNT; ++i) mh4g::menu_drawn[i] = mh4g::menu_visible[i] = {};
    mh4g::menu_touch_drawn = mh4g::menu_touch_visible = 0;
    mh4g::navigation_drawn = mh4g::item_bar_drawn = mh4g::town_from_subpanel = mh4g::town_busy_stale = false;
    mh4g::item_info_open = 0;
    mh4g::roster_visible = false;
#ifndef __ANDROID__
    mh4g::groups_seen.clear(), mh4g::panes_seen.clear(), mh4g::panes_wanted = false, mh4g::moved_object = 0;
    mh4g::scene_seen.clear();
    mh4g::top_bar_special_seen = 0, mh4g::top_bar_special_shown = 0;
    mh4g::dumping = false, mh4g::dump_asked = false, mh4g::dump_groups.clear(), mh4g::dump_panes.clear();
    {
        std::lock_guard lock(game_state_mutex);
        mh4g::groups_shown.clear(), mh4g::panes_shown.clear(), mh4g::scene_shown.clear();
        mh4g::menu_lr = -1, mh4g::menu_lr_group = mh4g::menu_lr_pane = 0, mh4g::menu_lr_why.clear();
    }
#endif
    HuntAids::Reset();  // (its options are read with the others, below)
    HuntAids::SetLog([](const std::string& line) { LogInfo("{}", line); });
#ifndef __ANDROID__
    Presence::Reset();
    Presence::SetLog([](const std::string& line) { LogInfo("{}", line); });
#endif
    WeaponTree::Reset();
    WeaponTree::SetLog([](const std::string& line) { LogInfo("{}", line); });
    options = LoadOptions(log);
    // (gather.cpp calls the game's functions only when this library has them at this version's addresses)
    if (const std::string why = Gather::Check(info); !why.empty()) log.push_back(why);
    if (HuntAids::MonstersOnMap()) log.push_back("monsters always on the map: large monsters kept painted (quests alone)");
    if (HuntAids::DamageNumbersOn()) log.push_back("damage numbers: each hit's damage over the monster (the app draws them)");
    if (options.widescreen_match) {
        // "match": the top screen takes the window's shape. It has to be resolved here, before
        // the game's first area (the layout and the code's size tunables are fixed in this
        // call) and the renderer does not exist yet, so the frontend passed its size.
        options.widescreen = window_height > 0 && window_width > window_height
                                 ? static_cast<float>(window_width) / window_height
                                 : 0.0f;
        log.push_back(options.widescreen > 0
                          ? fmt::format("widescreen: match, the window's shape {:.4f} ({}x{})",
                                        options.widescreen, window_width, window_height)
                          : "widescreen: match, but no landscape window size was passed; off");
    }
    // a new boot (Azahar can start the game again in the same process): nothing carries over
    // from the last one, whose emulated clock and game objects are gone
    frames = 0;
    dlc_installed = -1, dlc_flags_phase = 0, dlc_flags_backup.clear(), dlc_flags_failed = false, dlc_flags_set = 0;
    supply_flight_seen = 0, supply_taken = 0, supply_taken_ns = 0;
    owner_regions.clear();
    quest_start_held = 0;
    target_held = 0;
    skip_offered = false;
    skip_held = skip_tap_direct = skip_tap_seen = skip_complete = false;
    skip_tap = 0;
    skip_polls = 0;
    end_hold_since = 0;
    end_hold_fraction = 0.0f;
    end_requested = false;
    end_cut = false;
    last_panel_touch = 0xFFFFFFFF;
    quest_panels_ran = false;
    quest_map_slot = -1;
    quest_map_drawn = false;
    quest_choice = {};
    quest_items_slot = -1, quest_items_wide = quest_items_drawn = items_wide_shown = false;
    items_choice = {};
    touch_items_choice = {}, touch_items_wide = false;
    items_missing_logged = 0;
    last_panel_states = 0xFFFFFFFF;
    filters_drawn = filters_skipped = 0;
    filters_logged = skipped_logged = 0xFFFFFFFF;
    filters_since = 0;
    camera_turn_yaw = camera_turn_pitch = 0.0;
    camera_hook_ran_at = 0;
    camera_rest_yaw = camera_rest_pitch = 0.0f;
    lock_on = false;
    lock_followed_at = 0;
    lock_hand_at = 0;
    lock_monster = 0;
    lock_time = 0;
    for (int k = 0; k < HUD_PART_COUNT; ++k) {
        hud_drawn_at[k] = 0;
    }
    for (int i = 0; i < HUD_OBJECT_COUNT; ++i) {
        hud_object_drawn_at[i] = 0;
    }
    {
        std::lock_guard lock(game_state_mutex);
        game_state = game_state_logged = GameState{};
    }
    // local wireless play over network rooms, for any program on recompiled code
    P().InstallNetSync(options.net_sync, options.net_sync_slack, log);
    if (!info.set_hook || info.hook_count == 0) {
        return log; // a test program, or a library from before hook points
    }
    if (options.fps_cap > 0) {
        log.push_back(fmt::format("frame-rate cap {}", options.fps_cap));
    }
    if (RefreshRate() > 0) {
        log.push_back(fmt::format("emulated screen refresh rate {} Hz{} (experimental)", RefreshRate(),
                                  options.refresh_rate > 0 ? "" : ", as fps"));
    }
#if __has_include("mh4n/pacing_trace.h")  // (the runtime's headers, as guest_sleep.h above)
    if (options.job_poll_us > 0 && JOB_POLL_SLEEP_RET.Known()) {
        mh4n::g_sleep_filter = &JobPollSleep;
        log.push_back(fmt::format("the game's job workers look for work every {} us {} (not every 1 ms)",
                                  options.job_poll_us, options.job_poll_all ? "at any FPS limit" : "above 60 FPS"));
    }
#endif
    if (options.widescreen > 0) {
        log.push_back(WideRows() ? fmt::format("widescreen: top screen rendered {}x{} (experimental)",
                                               WideRows(), LCD_COLUMNS)
                                 : fmt::format("widescreen: 3D view {} to aspect ratio {:.4f}",
                                               options.widescreen > NATIVE_ASPECT ? "widened" : "narrowed",
                                               options.widescreen));
        SetScreenAspect(options.widescreen, log);
        if (WideRows()) {
            // the code's own 400s for the top screen (config/tunables.txt)
            const u32 set = SetTunables(info, "top_rows", WideRows());
            log.push_back(fmt::format("widescreen: {} of the code's top-screen sizes set to {}", set,
                                      WideRows()));
            if (options.hud_edges) {
                log.push_back(fmt::format("widescreen: the hunting HUD's sides moved {} pixels out to the edges",
                                          (WideRows() - TOP_ROWS) / 2));
            }
        }
    }
    if (options.trace_every) {
        log.push_back(fmt::format("tracing frame timing every {} frames", options.trace_every));
    }
    if (options.trace_panels) {
        log.push_back("tracing touch panels");
    }
    if (options.kick_button) {
        log.push_back(fmt::format("kick on pad button {:04X}", options.kick_button));
    }
    if (options.target_button) {
        log.push_back(fmt::format("target camera on pad button {:04X}", options.target_button));
    }
    if (options.skip_button) {
        log.push_back(fmt::format("skip after a quest on {} (a tap on the touch screen's button {})",
                                  PadName(options.skip_button), options.skip_panel));
    }
    if (options.skip_end_buttons) {
        log.push_back(fmt::format("the end of the wait after a quest on {} held {:.1f} s, with every port "
                                  "player's say-so",
                                  PadNames(options.skip_end_buttons), options.skip_end_hold));
    }
    P().SetScreenOverlay(options.touch_overlay);
    if (options.touch_overlay.height > 0 || options.widescreen > 0) {
        // Frame: the layout this boot computed before these options were read (Android works
        // it out as the surface appears, before the game starts) has to be worked out again
        // on the first frame. The portrait flag is read here because Install runs on the Java
        // thread that loads the code library, while Frame runs on the guest fiber.
        relayout_for_overlay = true;
        relayout_portrait = P().IsPortrait();
    }
    applied_map_slot = applied_target_slot = -1;
    if (const auto& overlay = options.touch_overlay; overlay.height > 0) {
        constexpr const char* corners[] = {"top left", "top right", "bottom left", "bottom right"};
        log.push_back(fmt::format("custom screen layout: the touch screen over the top screen, {}, "
                                  "{:.0f}% of the window's height, {:.0f}% opaque",
                                  corners[static_cast<int>(overlay.corner)], overlay.height * 100,
                                  overlay.opacity * 100));
        if (options.quest_overlay.on) {
            const Placement map = MapPlacement(overlay, options.quest_overlay);
            log.push_back(fmt::format("in quests the touch overlay shows the map alone, {:.1f}% of the "
                                      "window's height at {:.1f}% {:.1f}%",
                                      map.height * 100, map.x * 100, map.y * 100));
            if (options.target_overlay.on) {
                const Placement target = TargetPlacement(overlay, options.quest_overlay, options.target_overlay);
                log.push_back(fmt::format("and the target camera panel, {:.1f}% of the window's height at "
                                          "{:.1f}% {:.1f}%",
                                          target.height * 100, target.x * 100, target.y * 100));
            }
        }
    }
    if (options.trace_layout) {
        log.push_back(fmt::format("tracing HUD layout objects every {} frames", options.trace_layout));
    }
    if (!options.dither) {
        log.push_back("dithering off");
    }
    if (!options.stereo_3d) {
        log.push_back("stereoscopic 3D off: the top screen drawn once");
    }
    if (!options.antialiasing) {
        log.push_back("the game's anti-aliasing off");
    }
    if (options.fov != 1.0f) {
        log.push_back(fmt::format("field of view x{:.2f}", options.fov));
    }
    if (options.filters_off) {
        std::string off;
        for (const auto& [name, bit] : FILTER_OPTIONS) {
            if (options.filters_off & bit) {
                off += (off.empty() ? "" : ", ") + std::string(name);
            }
        }
        log.push_back("screen filters off: " + off);
    }
    if (options.trace_filters) {
        log.push_back("tracing screen filters");
    }
    if (!options.effects) {
        log.push_back("the game's particle effects off");
    }
    if (options.trace_state) {
        log.push_back("tracing the game's state (menus, the weapon, the item bar)");
    }
    if (options.render_set || options.render_clear) {
        log.push_back(fmt::format("render flags: set {:08X}, clear {:08X} (experimental)",
                                  options.render_set, options.render_clear));
    }
    missing_hook_points = 0;
    panel_touch_allowed_return = PANEL_TOUCH_ALLOWED_RETURN;
    for (const Hook& hook : HOOKS) {
        const u32 addr = HookAddress(info, hook);
        RHookFn callback = hook.fn;
        if (info.title_id == 0x000400000011D700ull) {
            if (!japanese_controls) continue;
            if (hook.fn == Frame && addr == 0x00ADE220) callback = JapaneseFrame;
            else if (hook.fn == LayoutObjectConstants && addr == 0x00ACF458) callback = JapaneseMenuObject;
            else if (hook.fn == CameraTurnByInput && addr == 0x00BE2F70) callback = CameraTurnByInput;
            else if (RHookFn aid = mh4g_aids::Select(addr, hook.fn)) callback = aid;  // (jpn_select_aid)
            else continue;
        }
        if (!info.set_hook(addr, callback)) {
            log.push_back(fmt::format("no hook point for {} at {:08X} (rebuild the code library)",
                                      hook.name, addr));
            ++missing_hook_points;
        } else if (hook.addr == PANEL_PROCESS_TOUCH.Usa()) {
            panel_touch_allowed_return = addr + (PANEL_TOUCH_ALLOWED_RETURN - PANEL_PROCESS_TOUCH);
        }
    }
    if (info.title_id != 0 && info.hook_names && info.hook_count > 0 &&
        HookAddress(info, HOOKS[0]) != HOOKS[0].addr) {
        log.push_back(fmt::format("hook points found by name: game {:016X}", info.title_id));
    }
    return log;
}

void AddCameraTurn(float yaw_degrees, float pitch_degrees) {
    const auto add = [](std::atomic<double>& total, double v) {
        double now = total.load(std::memory_order_relaxed);
        while (!total.compare_exchange_weak(now, now + v, std::memory_order_relaxed)) {
        }
    };
    add(camera_turn_yaw, yaw_degrees);
    add(camera_turn_pitch, pitch_degrees);
}

void AddAimTurn(float yaw_degrees, float pitch_degrees) {
    auto add = [](std::atomic<double>& a, double d) {
        double v = a.load(std::memory_order_relaxed);
        while (!a.compare_exchange_weak(v, v + d, std::memory_order_relaxed)) {}
    };
    add(mh4g_aids::aim_turn_yaw, yaw_degrees);
    add(mh4g_aids::aim_turn_pitch, pitch_degrees);
}
bool AimActive() { return mh4g_aids::aim_active.load(std::memory_order_relaxed); }
void SetMouseAim(bool on) { mh4g_aids::mouse_aim_on.store(on, std::memory_order_relaxed); }

bool CameraTurnActive() {
    const s64 at = camera_hook_ran_at.load(std::memory_order_relaxed);
    return at != 0 && SteadyNs() - at < 300'000'000;  // within 0.3 s
}

void ClearCameraTurn() {
    camera_turn_yaw = camera_turn_pitch = 0.0;
}

void SetHostTriggers(bool zl, bool zr) {
    host_triggers.store((zl ? PadBit("ZL") : 0u) | (zr ? PadBit("ZR") : 0u), std::memory_order_relaxed);
}

void SetLockOn(bool on) {
    if (lock_on.exchange(on) != on) {
        LogInfo("lock-on {}", on ? "on" : "off");
    }
}

bool LockOn() {
    return lock_on.load(std::memory_order_relaxed);
}

bool Mh4gMenus() {
    return japanese_controls;
}

bool Mh4gTopTap(float x, float y, int* touch_x, int* touch_y) {
    if (!japanese_controls || !(x >= 0 && x < 400 && y >= 0 && y < 240)) return false;
    std::lock_guard lock(game_state_mutex);
    if ((game_state.menu != 1 && game_state.front_end != 1)) return false;
    const mh4g::Move* v = mh4g::visible;
    // (ui006's buttons, when one is drawn, go before the lists under them)
    const int first = v[2].scale > 0 || v[3].scale > 0 || v[4].scale > 0 ? 2 : 0;
    for (int i = 4; i >= first; --i) {
        const mh4g::Move& m = v[i];
        if (m.scale <= 0) continue;
        // the top screen's p = scale * (b - centre) + centre + (tx, ty), back to the touch screen's b (its centre 160, 120)
        const float bx = 160 + (x - 200 - m.tx) / m.scale;
        const float by = 120 + (y - 120 - m.ty) / m.scale;
        const float* r = mh4g::TAP_BOUNDS[i];
        if (bx >= r[0] && bx < r[2] && by >= r[1] && by < r[3]) {
            *touch_x = static_cast<int>(bx);
            *touch_y = static_cast<int>(by);
            return true;
        }
    }
    return false;
}

bool Mh4gMenuAt(int screen, float x, float y, MenuHit* hit) {
    if (!japanese_controls || hit == nullptr) return false;
    const float width = screen == 0 ? 400.0f : 320.0f;
    if (!(x >= 0 && x < width && y >= 0 && y < 240)) return false;
    std::lock_guard lock(game_state_mutex);
    if ((game_state.menu != 1 && game_state.front_end != 1)) return false;
    // (a group's point on the touch screen, b: on the top screen p = scale * (b - centre) + centre + (tx, ty), as
    // Mh4gTopTap's; on the touch screen b = p)
    auto touch_point = [&](int i, float* bx, float* by) {
        if (screen == 0) {
            const mh4g::Move& m = mh4g::menu_visible[i];
            if (m.scale <= 0) return false;
            *bx = 160 + (x - 200 - m.tx) / m.scale;
            *by = 120 + (y - 120 - m.ty) / m.scale;
            return true;
        }
        if (!(mh4g::menu_touch_visible >> i & 1)) return false;
        *bx = x, *by = y;
        return true;
    };
    bool buttons = false;  // (ui006's, when one is drawn on this screen, go before the lists under them)
    for (int i = 0; i < mh4g::MENU_BUTTONS; ++i) {
        float bx = 0, by = 0;
        buttons |= touch_point(i, &bx, &by);
    }
    for (int i = 0; i < mh4g::MENU_GROUP_COUNT; ++i) {
        if (buttons && i >= mh4g::MENU_BUTTONS) break;
        const mh4g::MenuGroup& g = mh4g::MENU_GROUPS[i];
        float bx = 0, by = 0;
        if (!touch_point(i, &bx, &by)) continue;
        if (!(bx >= g.bounds[0] && bx < g.bounds[2] && by >= g.bounds[1] && by < g.bounds[3])) continue;
        MenuHit h;
        h.group = i;
        h.button = g.kind == mh4g::MENU_BUTTON;
        h.touch_x = static_cast<int>(bx), h.touch_y = static_cast<int>(by);
        if (g.dx > 0 || g.dy > 0) {  // (a grid: its cell, and the tap at the cell's middle)
            const int col = g.dx > 0 ? static_cast<int>(std::floor((bx - g.x0) / g.dx)) : 0;
            const int row = g.dy > 0 ? static_cast<int>(std::floor((by - g.y0) / g.dy)) : 0;
            if (col < 0 || row < 0 || col >= std::max<int>(g.cols, 1) || (g.rows > 0 && row >= g.rows)) return false;
            h.cell = row * std::max<int>(g.cols, 1) + col;
            h.touch_x = static_cast<int>(g.x0 + (g.dx > 0 ? (col + .5f) * g.dx : bx - g.x0));
            h.touch_y = static_cast<int>(g.y0 + (g.dy > 0 ? (row + .5f) * g.dy : by - g.y0));
        }
        h.touch_x = std::clamp(h.touch_x, 0, 319), h.touch_y = std::clamp(h.touch_y, 0, 239);
        *hit = h;
        return true;
    }
    return false;
}

#ifndef __ANDROID__
namespace {
// ── (the PC's menu mouse) A click on the top screen: the touch-screen content single-screen mode put there (the stylus,
// Mh4gProjectedTouchAt) or a list the game draws there (the D-pad, Mh4gMenuClick), from the panes drawn the last frame
// (mh4g::NotePanes). Everything here runs under game_state_mutex.
namespace menu_mouse {
using mh4g::GroupNote;
using mh4g::PaneNote;

struct Box {
    float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    bool ok() const { return x1 > x0 && y1 > y0; }
    bool in(float x, float y, float m = 0) const { return x >= x0 - m && x < x1 + m && y >= y0 - m && y < y1 + m; }
    float area() const { return ok() ? (x1 - x0) * (y1 - y0) : 0.0f; }
    float w() const { return x1 - x0; }
    float h() const { return y1 - y0; }
};
float IoU(const Box& a, const Box& b) {
    const Box i{std::max(a.x0, b.x0), std::max(a.y0, b.y0), std::min(a.x1, b.x1), std::min(a.y1, b.y1)};
    const float n = i.area(), u = a.area() + b.area() - n;
    return u > 0 ? n / u : 0.0f;
}
/// How much of the smaller box the other covers.
float Cover(const Box& a, const Box& b) {
    const Box i{std::max(a.x0, b.x0), std::max(a.y0, b.y0), std::min(a.x1, b.x1), std::min(a.y1, b.y1)};
    const float m = std::min(a.area(), b.area());
    return m > 0 ? i.area() / m : 0.0f;
}
/// A box of a group's own screen on the top screen, through its move (p = scale * (b - centre) + 200 + tx, ...).
Box OnTop(const GroupNote& g, float x0, float y0, float x1, float y1) {
    const float c = g.from_touch ? 160.0f : 200.0f, s = g.move.scale > 0 ? g.move.scale : 1.0f;
    return {s * (x0 - c) + 200 + g.move.tx, s * (y0 - 120) + 120 + g.move.ty, s * (x1 - c) + 200 + g.move.tx,
            s * (y1 - 120) + 120 + g.move.ty};
}
Box PaneTop(const GroupNote& g, const PaneNote& p) {
    return OnTop(g, p.x0, p.y0, p.x1, p.y1);
}
/// Past the subtree of pane i (depth first, within its group's `end`).
u32 SubtreeEnd(u32 i, u32 end) {
    const auto& P = mh4g::panes_shown;
    u32 j = i + 1;
    while (j < end && P[j].depth > P[i].depth) ++j;
    return j;
}

/// The area two boxes share.
float Inter(const Box& a, const Box& b) {
    return Box{std::max(a.x0, b.x0), std::max(a.y0, b.y0), std::min(a.x1, b.x1), std::min(a.y1, b.y1)}.area();
}

/// A list: the entries (repeated panes, siblings of one kind and size, side by side), their rows and columns.
struct List {
    std::vector<u32> entries;    // panes_shown's
    std::vector<Box> boxes;      // on the top screen (an entry drawn in pieces: all of them, Widen)
    std::vector<u32> parts;      // the other pieces of the entries (Widen)
    std::vector<int> row, col;
    int rows = 0, cols = 0;
    int clicked = -1;            // the entry under the pointer
    u32 twin = 0;                // a pane of the entries' kind and size over one of them (the cursor), or 0
    int twin_entry = -1;
};
constexpr float MIN_ENTRY = 8.0f;  // an entry's least width and height (smaller: icons, glyphs)

/// Distinct places along one axis (a gap over `tolerance` between neighbours starts the next): each value's index.
int Bands(const std::vector<float>& v, float tolerance, std::vector<int>* index) {
    std::vector<std::size_t> order(v.size());
    for (std::size_t i = 0; i < order.size(); ++i) order[i] = i;
    std::sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) { return v[a] < v[b]; });
    index->assign(v.size(), 0);
    int band = -1;
    float last = 0;
    for (const std::size_t i : order) {
        if (band < 0 || v[i] - last > tolerance) ++band;
        (*index)[i] = band, last = v[i];
    }
    return band + 1;
}

/// The entries side by side, not far apart: along each axis they spread on, the step between neighbours at most twice
/// the entries' size (the two ends of one frame are no list).
bool CloseSet(const std::vector<Box>& boxes) {
    for (int axis = 0; axis < 2; ++axis) {
        std::vector<float> mids;
        float size = 1e9f;
        for (const Box& b : boxes) {
            mids.push_back(axis == 0 ? (b.x0 + b.x1) / 2 : (b.y0 + b.y1) / 2);
            size = std::min(size, axis == 0 ? b.w() : b.h());
        }
        std::sort(mids.begin(), mids.end());
        float step = 1e9f;
        for (std::size_t i = 1; i < mids.size(); ++i) {
            if (mids[i] - mids[i - 1] > size / 2) step = std::min(step, mids[i] - mids[i - 1]);
        }
        if (step < 1e9f && step > 2 * size + 2) return false;
    }
    return true;
}

/// One list drawn under two parents (a menu's first rows under one null, the rest under another): sets alike (kind,
/// size within 2.5 pixels, depth) of other parents, in one column (or row) with them, apart and not far, become one.
void MergeSets(std::vector<List>* sets) {
    const auto& P = mh4g::panes_shown;
    for (std::size_t k = 0; k < sets->size(); ++k) {
        for (std::size_t j = k + 1; j < sets->size();) {
            List& a = (*sets)[k];
            const List& b = (*sets)[j];
            const PaneNote &na = P[a.entries[0]], &nb = P[b.entries[0]];
            const Box &ba = a.boxes[0], &bb = b.boxes[0];
            std::vector<Box> boxes = a.boxes;
            boxes.insert(boxes.end(), b.boxes.begin(), b.boxes.end());
            const bool alike = na.kind == nb.kind && na.depth == nb.depth && na.parent != nb.parent &&
                               std::fabs(ba.w() - bb.w()) <= 2.5f && std::fabs(ba.h() - bb.h()) <= 2.5f;
            bool column = true, row = true, apart = true;
            for (std::size_t p = 0; p < boxes.size(); ++p) {
                column &= std::fabs(boxes[p].x0 - ba.x0) <= 2 && std::fabs(boxes[p].x1 - ba.x1) <= 2;
                row &= std::fabs(boxes[p].y0 - ba.y0) <= 2 && std::fabs(boxes[p].y1 - ba.y1) <= 2;
                for (std::size_t q = p + 1; q < boxes.size() && apart; ++q) apart = IoU(boxes[p], boxes[q]) <= 0.15f;
            }
            if (!(alike && (column || row) && apart && CloseSet(boxes))) {
                ++j;
                continue;
            }
            if (a.twin == 0 && b.twin != 0)
                a.twin = b.twin, a.twin_entry = b.twin_entry + static_cast<int>(a.entries.size());
            a.entries.insert(a.entries.end(), b.entries.begin(), b.entries.end());
            a.boxes = std::move(boxes);
            sets->erase(sets->begin() + static_cast<std::ptrdiff_t>(j));
        }
    }
}

/// An entry drawn in pieces (a row's left part and its right end: siblings of other sizes): each entry of a list of one
/// column (or one row) grows by the solid siblings beside it of its height (width), touching it, not over another entry.
void Widen(const GroupNote& g, List* l) {
    const auto& P = mh4g::panes_shown;
    if (l->cols != 1 && l->rows != 1) return;
    const bool across = l->cols == 1;  // (one column: rows, grown to the left and right)
    const u32 end = g.first + g.count;
    for (std::size_t e = 0; e < l->entries.size(); ++e) {
        for (int pass = 0; pass < 4; ++pass) {
            bool grown = false;
            for (u32 j = g.first; j < end; ++j) {
                const PaneNote& q = P[j];
                if (!q.solid || q.glyph || q.parent != P[l->entries[e]].parent) continue;
                if (std::find(l->entries.begin(), l->entries.end(), j) != l->entries.end()) continue;
                const Box b = l->boxes[e], qb = PaneTop(g, q);
                const bool fits = across ? std::fabs(qb.y0 - b.y0) <= 2 && std::fabs(qb.y1 - b.y1) <= 2 &&
                                               qb.x0 <= b.x1 + 2 && qb.x1 >= b.x0 - 2
                                         : std::fabs(qb.x0 - b.x0) <= 2 && std::fabs(qb.x1 - b.x1) <= 2 &&
                                               qb.y0 <= b.y1 + 2 && qb.y1 >= b.y0 - 2;
                const Box u{std::min(b.x0, qb.x0), std::min(b.y0, qb.y0), std::max(b.x1, qb.x1), std::max(b.y1, qb.y1)};
                if (!fits || (u.x0 == b.x0 && u.y0 == b.y0 && u.x1 == b.x1 && u.y1 == b.y1)) continue;
                bool over = false;
                for (std::size_t k = 0; k < l->boxes.size() && !over; ++k) over = k != e && IoU(u, l->boxes[k]) > 0.15f;
                if (over) continue;
                l->boxes[e] = u, l->parts.push_back(j), grown = true;
            }
            if (!grown) break;
        }
    }
}

/// The list of group `g` under the top screen's (x, y): of the sets of sibling panes alike (kind, size within 2.5
/// pixels, apart from each other and not far, no text's glyphs; one list under two parents merged, MergeSets) with one
/// under the pointer, the one of the most entries (then of the larger ones). `need_click` false: the largest.
bool FindList(const GroupNote& g, float x, float y, List* out, bool need_click = true) {
    // (no list: the quest counter's details (ui408_sitaji) - its "Hunt" tags read as one, and the hover's presses after
    // a cursor it never has moved the quest list's own cursor)
    if (g.hash == 0xc066f291) return false;
    const auto& P = mh4g::panes_shown;
    const u32 end = g.first + g.count;
    std::vector<u32> solid;
    for (u32 i = g.first; i < end; ++i) {
        if (!P[i].solid || P[i].glyph) continue;
        const Box b = PaneTop(g, P[i]);
        if (b.w() >= MIN_ENTRY && b.h() >= MIN_ENTRY && b.w() < 400 && b.h() < 240) solid.push_back(i);
    }
    std::stable_sort(solid.begin(), solid.end(), [&](u32 a, u32 b) { return P[a].parent < P[b].parent; });
    std::vector<List> sets;
    std::vector<bool> taken(solid.size(), false);
    for (std::size_t s = 0; s < solid.size(); ++s) {
        if (taken[s]) continue;
        const PaneNote& first = P[solid[s]];
        const Box fb = PaneTop(g, first);
        List l;
        for (std::size_t t = s; t < solid.size() && P[solid[t]].parent == first.parent; ++t) {
            if (taken[t]) continue;
            const Box b = PaneTop(g, P[solid[t]]);
            if (P[solid[t]].kind != first.kind || std::fabs(b.w() - fb.w()) > 2.5f || std::fabs(b.h() - fb.h()) > 2.5f)
                continue;
            taken[t] = true;
            l.entries.push_back(solid[t]), l.boxes.push_back(b);
        }
        if (l.entries.size() < 2) continue;
        // apart from each other: one twin over an entry (the cursor drawn as one of them) is set aside; more, or panes
        // that overlap in part, are no list
        bool apart = true;
        for (std::size_t a = 0; a < l.entries.size() && apart; ++a) {
            for (std::size_t b = a + 1; b < l.entries.size() && apart; ++b) {
                const float o = IoU(l.boxes[a], l.boxes[b]);
                if (o > 0.6f && l.twin == 0) {
                    l.twin = l.entries[b], l.twin_entry = static_cast<int>(a);
                    l.entries.erase(l.entries.begin() + static_cast<std::ptrdiff_t>(b));
                    l.boxes.erase(l.boxes.begin() + static_cast<std::ptrdiff_t>(b));
                    --b;
                } else if (o > 0.15f) {
                    apart = false;
                }
            }
        }
        if (!apart || l.entries.size() < 2 || !CloseSet(l.boxes)) continue;
        sets.push_back(std::move(l));
    }
    MergeSets(&sets);
    bool found = false;
    for (List& l : sets) {
        std::vector<float> cx, cy;
        float mw = 1e9f, mh = 1e9f;
        for (const Box& b : l.boxes) {
            cx.push_back((b.x0 + b.x1) / 2), cy.push_back((b.y0 + b.y1) / 2);
            mw = std::min(mw, b.w()), mh = std::min(mh, b.h());
        }
        l.rows = Bands(cy, mh / 2, &l.row);
        l.cols = Bands(cx, mw / 2, &l.col);
        Widen(g, &l);
        for (std::size_t e = 0; e < l.boxes.size(); ++e) {
            if (l.boxes[e].in(x, y, 1.0f)) l.clicked = static_cast<int>(e);
        }
        if (l.clicked < 0 && need_click) continue;
        const bool better = !found || l.entries.size() > out->entries.size() ||
                            (l.entries.size() == out->entries.size() && l.boxes[0].area() > out->boxes[0].area());
        if (better) *out = l, found = true;
    }
    return found;
}

/// The entry of `l` (group `gi`'s) the cursor is on, and how it was told: the entries' twin; a pane of a group drawn on the
/// top screen over that one entry alone (not the entries' own panes, nor one of a set over each; of two groups each
/// over one entry, a cursor group of its own as ui401_koumoku_carsor, the one that fits its entry best); or a pane every
/// entry has but that entry alone shows.
int FindCursor(int gi, const List& l, const char** how) {
    const auto& P = mh4g::panes_shown;
    const auto& G = mh4g::groups_shown;
    const GroupNote& lg = G[gi];
    if (l.twin != 0 && l.twin_entry >= 0) {
        *how = "a twin of the entries over one";
        return l.twin_entry;
    }
    // (a) a pane over one entry
    struct Over {
        int entry;
        int group;
        s32 parent;
        u8 kind;
        int w, h;
        float miss;              // how far its edges are from the entry's (in the entry's sizes)
    };
    std::vector<Over> over;
    // (the list group's panes that are no cursor: the entries, theirs, and the panes that hold them)
    std::vector<bool> mine(lg.count, false);
    std::vector<u32> own = l.entries;
    own.insert(own.end(), l.parts.begin(), l.parts.end());
    for (const u32 e : own) {
        const u32 e_end = SubtreeEnd(e, lg.first + lg.count);
        for (u32 i = e; i < e_end; ++i) mine[i - lg.first] = true;
        for (s32 a = P[e].parent; a >= static_cast<s32>(lg.first) && !mine[a - lg.first]; a = P[a].parent)
            mine[a - lg.first] = true;
    }
    for (int g2 = 0; g2 < static_cast<int>(G.size()); ++g2) {
        const GroupNote& g = G[g2];
        if (g.from_touch) continue;
        const u32 end = g.first + g.count;
        for (u32 i = g.first; i < end; ++i) {
            const PaneNote& p = P[i];
            if (!p.solid || p.glyph || (p.kind != 0 && p.kind != 1)) continue;
            if (g2 == gi && mine[i - lg.first]) continue;
            const Box b = PaneTop(g, p);
            float best = 0, second = 0;
            int at = -1;
            for (std::size_t e = 0; e < l.boxes.size(); ++e) {
                const float o = Cover(b, l.boxes[e]);
                if (o > best) second = best, best = o, at = static_cast<int>(e);
                else if (o > second) second = o;
            }
            if (at < 0) continue;
            // (over that entry alone, about its size: the pane mostly on the entry, the entry mostly under it, its
            // middle on the entry)
            const Box& eb = l.boxes[at];
            const float n = Inter(b, eb), mx = (b.x0 + b.x1) / 2, my = (b.y0 + b.y1) / 2;
            if (second < 0.3f && b.area() > 0 && eb.area() > 0 && n / b.area() >= 0.6f && n / eb.area() >= 0.6f &&
                eb.in(mx, my, 2.0f)) {
                const float miss = (std::fabs(b.x0 - eb.x0) + std::fabs(b.x1 - eb.x1)) / eb.w() +
                                   (std::fabs(b.y0 - eb.y0) + std::fabs(b.y1 - eb.y1)) / eb.h();
                over.push_back({at, g2, p.parent, p.kind, static_cast<int>(b.w() + .5f), static_cast<int>(b.h() + .5f),
                                miss});
            }
        }
    }
    auto one_entry = [](const std::vector<Over>& v) {
        int e = -1;
        for (const Over& o : v) {
            if (e >= 0 && o.entry != e) return -2;
            e = o.entry;
        }
        return e;
    };
    int e = one_entry(over);
    if (e == -2) {  // (another group whose panes are all over one entry, the best fit)
        const Over* fit = nullptr;
        for (const Over& o : over) {
            if (o.group == gi) continue;
            std::vector<Over> its;
            for (const Over& q : over) {
                if (q.group == o.group) its.push_back(q);
            }
            if (one_entry(its) >= 0 && (!fit || o.miss < fit->miss)) fit = &o;
        }
        e = fit ? fit->entry : -2;
    }
    if (e < 0 && !over.empty()) {  // (sets of panes over each entry are the rows' own: not the cursor)
        std::vector<Over> alone;
        for (const Over& o : over) {
            int same = 0;
            for (const Over& q : over) {
                same += q.group == o.group && q.parent == o.parent && q.kind == o.kind && std::abs(q.w - o.w) <= 2 &&
                        std::abs(q.h - o.h) <= 2;
            }
            if (same == 1) alone.push_back(o);
        }
        e = one_entry(alone);
    }
    if (e >= 0) {
        *how = "a pane over one entry";
        return e;
    }
    // (b) a pane every entry has (by its place in the entry's panes) that one entry alone shows
    const u32 end = lg.first + lg.count;
    std::vector<u32> starts, sizes;
    for (const u32 en : l.entries) starts.push_back(en), sizes.push_back(SubtreeEnd(en, end) - en);
    if (l.entries.size() >= 3 && std::all_of(sizes.begin(), sizes.end(), [&](u32 s) { return s == sizes[0]; })) {
        int found = -1;
        for (u32 k = 1; k < sizes[0]; ++k) {
            int shown = 0, which = -1;
            for (std::size_t n = 0; n < starts.size(); ++n) {
                if (P[starts[n] + k].shown) ++shown, which = static_cast<int>(n);
            }
            if (shown != 1) continue;
            if (found >= 0 && found != which) return -1;  // (two such panes on two entries: none known)
            found = which;
        }
        if (found >= 0) {
            *how = "a pane only that entry shows";
            return found;
        }
    }
    return -1;
}

/// Once for each group (and at most once in 2 s): what was drawn, for a menu that could not be read.
void MenuLog(const GroupNote& g, const char* why, float x, float y) {
    static std::vector<u32> logged;
    static s64 last = 0;
    if (std::find(logged.begin(), logged.end(), g.hash) != logged.end() || logged.size() >= 200) return;
    const s64 now = SteadyNs();
    if (last != 0 && now - last < 2'000'000'000) return;
    last = now;
    logged.push_back(g.hash);
    const auto& P = mh4g::panes_shown;
    const Box gb = OnTop(g, g.x0, g.y0, g.x1, g.y1);
    std::string line = fmt::format(
        "menu mouse: a click at {:.0f},{:.0f} on group {:08X} ({}) pressed A: {} (box {:.0f},{:.0f}-{:.0f},{:.0f}, move "
        "{:.3f} {:.1f} {:.1f}, {} panes; names are the layouts' name hashes, tools/onescreen_table.py name_hash). Shown:",
        x, y, g.hash, g.from_touch ? "the touch screen's" : "the top screen's", why, gb.x0, gb.y0, gb.x1, gb.y1,
        g.move.scale, g.move.tx, g.move.ty, g.count);
    int n = 0;
    for (u32 i = g.first; i < g.first + g.count && n < 80; ++i) {
        const PaneNote& p = P[i];
        if (!p.shown) continue;
        const Box b = PaneTop(g, p);
        line += fmt::format(" {:08X} k{} d{} p{}{} {:.0f},{:.0f}-{:.0f},{:.0f};", p.hash, p.kind, p.depth,
                            p.parent < 0 ? -1 : static_cast<int>(p.parent - static_cast<s32>(g.first)),
                            p.solid ? "" : " (none)", b.x0, b.y0, b.x1, b.y1);
        ++n;
    }
    line += " Other groups on the top screen:";
    for (const GroupNote& o : mh4g::groups_shown) {
        if (o.address == g.address) continue;
        const Box b = OnTop(o, o.x0, o.y0, o.x1, o.y1);
        line += fmt::format(" {:08X}{} {:.0f},{:.0f}-{:.0f},{:.0f};", o.hash, o.from_touch ? " (touch)" : "", b.x0, b.y0,
                            b.x1, b.y1);
    }
    LogInfo("{}", line);
}

/// Once for each group: a list read (rows, columns, how its cursor was found), or a touch-screen group tapped.
void ReadLog(u32 hash, const std::string& what) {
    static std::vector<u32> logged;
    if (std::find(logged.begin(), logged.end(), hash) != logged.end() || logged.size() >= 200) return;
    logged.push_back(hash);
    LogInfo("menu mouse: group {:08X} {}", hash, what);
}

/// The touch screen's place of the top screen's (x, y) through group g's move.
void TouchOf(const GroupNote& g, float x, float y, float* bx, float* by) {
    *bx = 160 + (x - 200 - g.move.tx) / g.move.scale, *by = 120 + (y - 120 - g.move.ty) / g.move.scale;
}
/// A touch-screen group single-screen mode drew on the top screen, as a real touch menu: moved there, with a box of
/// solid shown panes (cut to the touch screen) of some size. A group whose panes give no box (none shown, or panes not
/// read) is never one: its click goes to Mh4gMenuClick, then A.
bool RealTouchGroup(const GroupNote& g, Box* box) {
    if (!g.from_touch || !(g.move.scale > 0)) return false;
    const Box b{std::max(g.x0, 0.0f), std::max(g.y0, 0.0f), std::min(g.x1, 320.0f), std::min(g.y1, 240.0f)};
    if (box) *box = b;
    return b.ok() && b.w() >= 4 && b.h() >= 4;
}

/// Mh4gProjectedTouchAt's, under game_state_mutex (`quiet`: no log line).
bool ProjectedTouchLocked(float x, float y, ProjectedTouch* hit, bool quiet) {
    const auto& G = mh4g::groups_shown;
    // (the top screen's own content at (x, y): a group of its own there (its box where it is drawn: OnTop), not one across
    // the whole screen nor the ones always there. Over the touch screen's content (the quest counter's details and the
    // guildmarm's words over its list) the click is the top screen's, A, as the player wants away from the touch
    // screen's content; the draw order says nothing here (the words drawn before the list cover it))
    auto top_own_at = [&](const GroupNote& g) {
        if (g.from_touch || g.x1 <= g.x0 || g.y1 <= g.y0) return false;
        if (g.hash == 0x44c3f6eb /* ui014: a small mark mid-screen */ || g.hash == 0x5fdcf4a2 /* ui013_assign: the top
            band, always there, mostly nothing drawn */)
            return false;
        const Box t = OnTop(g, g.x0, g.y0, g.x1, g.y1);
        if (t.x1 - t.x0 >= 360 && t.y1 - t.y0 >= 200) return false;
        if (!(x >= t.x0 && x < t.x1 && y >= t.y0 && y < t.y1)) return false;
        // (on one of its drawn sprites, not only in its box: the details' box starts left of where they are drawn)
        const auto& P = mh4g::panes_shown;
        for (u32 i = g.first; i < g.first + g.count && i < P.size(); ++i) {
            if (!P[i].solid || P[i].kind == 1) continue;
            const Box p = PaneTop(g, P[i]);
            if (p.x1 - p.x0 >= 360 && p.y1 - p.y0 >= 200) continue;
            if (x >= p.x0 && x < p.x1 && y >= p.y0 && y < p.y1) return true;
        }
        return false;
    };
    const bool top_own = std::any_of(G.begin(), G.end(), top_own_at);
    // the touch screen's place of (x, y) through group g's move, if it is on g, a real touch menu: on its shown panes'
    // box, or in the bounds MENU_GROUPS knows for it (bounds of the whole touch screen never: they say nothing of where
    // it is)
    auto try_group = [&](const GroupNote& g) {
        Box b;
        if (!RealTouchGroup(g, &b)) return false;
        float bx = 0, by = 0;
        TouchOf(g, x, y, &bx, &by);
        if (!(bx >= 0 && bx < 320 && by >= 0 && by < 240)) return false;
        bool on = b.in(bx, by);
        for (const mh4g::MenuGroup& m : mh4g::MENU_GROUPS) {
            const bool whole = m.bounds[0] <= 0 && m.bounds[1] <= 0 && m.bounds[2] >= 320 && m.bounds[3] >= 240;
            if (m.hash == g.hash && !whole) on |= Box{m.bounds[0], m.bounds[1], m.bounds[2], m.bounds[3]}.in(bx, by);
        }
        if (!on) return false;
        {  // (a touch-screen backdrop across the whole top screen (the quest board's, the canteen's): no stylus on it, its
           // bare places are the top screen's, A; and its scale is not its menu's, a tap through it lands elsewhere)
            const Box t = OnTop(g, b.x0, b.y0, b.x1, b.y1);
            if (t.x1 - t.x0 >= 360 && t.y1 - t.y0 >= 200) return false;
        }
        hit->group = g.hash, hit->scale = g.move.scale, hit->tx = g.move.tx, hit->ty = g.move.ty;
        hit->touch_x = std::clamp(static_cast<int>(bx), 0, 319), hit->touch_y = std::clamp(static_cast<int>(by), 0, 239);
        if (!quiet) {
            const Box t = OnTop(g, b.x0, b.y0, b.x1, b.y1);
            ReadLog(g.hash, fmt::format("a touch-screen group on the top screen: the stylus there (its box {:.0f},{:.0f}-"
                                        "{:.0f},{:.0f} on the touch screen, {:.0f},{:.0f}-{:.0f},{:.0f} on the top one, "
                                        "move {:.3f} {:.1f} {:.1f})", b.x0, b.y0, b.x1, b.y1, t.x0, t.y0, t.x1, t.y1,
                                        g.move.scale, g.move.tx, g.move.ty));
        }
        return true;
    };
    // (ui006's buttons, over the lists, first; then the last drawn, on top, first. No panes noted: nothing, the click
    // is Mh4gMenuClick's, then A)
    for (int i = static_cast<int>(G.size()) - 1; i >= 0; --i) {
        for (int b = 0; b < mh4g::MENU_BUTTONS; ++b) {
            if (G[i].hash == mh4g::MENU_GROUPS[b].hash && try_group(G[i])) return true;
        }
        // (the combining screen's Reset order button, moved into the message box: over the box, the button)
        if (G[i].hash == 0xb386a59e && try_group(G[i])) return true;
    }
    // (the quest counter and the quest board: their lists the stylus's too, as every touch-screen menu's - the player's
    // ask)
    if (top_own) return false;  // (the top screen's own content there: A)
    for (int i = static_cast<int>(G.size()) - 1; i >= 0; --i) {
        if (try_group(G[i])) return true;
    }
    return false;
}

/// The list the pointer was last on (Mh4gMenuClick's, not a dump's): the fast menu cursor's (FastCursorFrame).
u32 watch_hash = 0;
float watch_x = 0, watch_y = 0;

// The list with the input focus: the newest list group shown (a submenu opened over its parent: the parent keeps being
// shown, but it was there before). Each shown group has the order it appeared in (group_seq, by hash; one that is not
// shown the next frame is forgotten); the active list is the list group (a list with a cursor) of the highest order.
struct GroupSeq {
    u32 hash;
    u64 seq;
};
std::vector<GroupSeq> group_seq;
u64 group_seq_counter = 0;
u32 active_list = 0;  // the hash of the list group with the focus (0: none known)

/// Mh4gMenuClick's, under game_state_mutex (`quiet`: no log line).
MenuClick MenuClickLocked(float x, float y, bool quiet) {
    MenuClick r;
    const auto& G = mh4g::groups_shown;
    int unread = -1;
    const char* why = "";
    for (int gi = static_cast<int>(G.size()) - 1; gi >= 0; --gi) {
        const GroupNote& g = G[gi];
        if (g.from_touch || !(g.x1 > g.x0) || !OnTop(g, g.x0, g.y0, g.x1, g.y1).in(x, y, 1.0f)) continue;
        if (active_list != 0 && g.hash != active_list) continue;  // (a parent under a submenu: no focus, no hover or click)
        List l;
        if (!FindList(g, x, y, &l)) {
            if (unread < 0) unread = gi, why = "no entries (repeated panes) under the pointer";
            continue;
        }
        const char* how = "";
        const int cursor = FindCursor(gi, l, &how);
        if (cursor < 0) {
            if (unread < 0 || std::strcmp(why, "no entries (repeated panes) under the pointer") == 0)
                unread = gi, why = "its entries, but not the cursor's";
            continue;
        }
        r.group = g.hash, r.rows = l.rows, r.cols = l.cols;
        r.x0 = l.boxes[l.clicked].x0, r.y0 = l.boxes[l.clicked].y0, r.x1 = l.boxes[l.clicked].x1, r.y1 = l.boxes[l.clicked].y1;
        r.entry = l.row[l.clicked] * l.cols + l.col[l.clicked];
        r.cursor = l.row[cursor] * l.cols + l.col[cursor];
        r.down = l.row[l.clicked] - l.row[cursor], r.right = l.col[l.clicked] - l.col[cursor];
        r.kind = r.down == 0 && r.right == 0 ? CLICK_CHOOSE : CLICK_MOVE;
        if (!quiet) watch_hash = g.hash, watch_x = x, watch_y = y;  // (the fast menu cursor's list: FastCursorFrame)
        if (!quiet) {
            const Box b0 = l.boxes[0];
            ReadLog(g.hash, fmt::format("a list on the top screen: {} entries ({} rows x {} columns, panes {:08X} of kind "
                                        "{}, {:.0f}x{:.0f}), its cursor by {}", l.entries.size(), l.rows, l.cols,
                                        mh4g::panes_shown[l.entries[0]].hash, mh4g::panes_shown[l.entries[0]].kind,
                                        b0.w(), b0.h(), how));
        }
        return r;
    }
    if (unread >= 0 && !quiet) MenuLog(G[unread], why, x, y);
    return r;
}

/// A group's name, for the groups this file knows.
const char* GroupName(u32 hash) {
    static constexpr struct {
        u32 hash;
        const char* name;
    } NAMES[] = {
        {0x5547dcd4, "ui006_button00"}, {0x2240ec42, "ui006_button01"}, {0xbb49bdf8, "ui006_button02"},
        {0xa98b3f04, "ui409_list"}, {0x3138bb2e, "ui413_questboad"}, {0x351037a0, "ui409_q_menu"},
        {0xddcef529, "ui400_boxwaku00"}, {0x8696a9f5, "ui401_koumoku_carsor"}, {0x1d91c604, "ui417_p_cursor"},
        {0x046ce912, "ui407_cursor00"}, {0x8ff0bc5d, "ui405_l_topmenu"}, {0xa4eef02d, "ui419_l_list"},
        {mh4g::ITEM_BAR_GROUP, "ui205_shita_ita"},
    };
    for (const auto& n : NAMES) {
        if (n.hash == hash) return n.name;
    }
    for (const u32 h : mh4g::NAVIGATION_GROUPS) {
        if (h == hash) return "(a navigable menu: NAVIGATION_GROUPS)";
    }
    return "";
}

/// 16 bytes a line: offset, hex, ASCII; `floats`: the four words as floats where they look like ones.
void HexDump(std::string* out, const u8* raw, u32 n, bool floats) {
    bool zeros = false;  // (in a run of zero lines: one line for it)
    for (u32 o = 0; o < n; o += 16) {
        bool zero = true;
        for (u32 i = 0; i < 16; ++i) zero &= raw[o + i] == 0;
        if (zero) {
            if (!zeros) *out += fmt::format("      +{:03X}  (zeros)\n", o);
            zeros = true;
            continue;
        }
        zeros = false;
        std::string hex, ascii;
        for (u32 i = 0; i < 16; ++i) {
            const u8 c = raw[o + i];
            hex += fmt::format("{:02X}{}", c, i == 7 ? "  " : " ");
            ascii += c >= 0x20 && c < 0x7f ? static_cast<char>(c) : '.';
        }
        *out += fmt::format("      +{:03X}  {} |{}|", o, hex, ascii);
        if (floats) {
            *out += " f:";
            for (u32 i = 0; i < 16; i += 4) {
                float f;
                std::memcpy(&f, raw + o + i, 4);
                const float a = std::fabs(f);
                if (std::isfinite(f) && (f == 0 || (a >= 1e-4f && a < 1e6f))) *out += fmt::format(" {:.4g}", f);
                else *out += " -";
            }
        }
        *out += '\n';
    }
}
}  // namespace menu_mouse

// ── (the PC's fast menu cursor: Mh4gMenuJump) The hover steps the cursor one D-pad press at a time, and the game reads the
// pad at 30 Hz: about 66 ms an entry. Each list's cursor is some variable of the game's; once it is known, the cursor is
// put beside the entry hovered and one real press (the game's own change: its sound, its description) takes it there.
// Learning: on the list under the pointer (group G, rows x cols as the menu mouse reads it), each time its cursor's entry
// has settled (the same entry and the same entry boxes for SETTLE frames), the memory where the guest's data and heap are
// (MH4G's .data and .bss, and the heap's pages that are mapped) is taken once (a snapshot, at entry a); after a single
// step to b it is taken again and a worker thread keeps the aligned u8 / u16 / u32 whose value was f(a) and is f(b)
// (f: the index row * cols + col, or the row alone; 0- or 1-based). Afterwards only those are read again, at each entry
// the cursor settles on; after 3 steps or more with one address left (or one of a few with a pointer to G's object up to
// 0x400 bytes before it) it is learned, by an anchor that survives the menu's next opening: the static address, a
// pointer of .data / .bss to the object around it, or a pointer to G's object before it in the heap. Learned lists go to
// menus_learned.txt (one a line; "bad" ones never again). A jump writes only that address, only when the value there
// still says the cursor's entry (so not on a list scrolled since, whose visible rows are not its own), while the list
// is shown and settled, and checks the cursor gets there: else the old value back, and the list marked bad.
namespace mh4g {
namespace fast_cursor {
using menu_mouse::List;

constexpr u32 STATIC_LO = 0x00EA0000, STATIC_HI = 0x0106244C + 0x9A06C;  // MH4G's .data and .bss (the version's json)
constexpr u32 HEAP_LO = 0x08000000, HEAP_HI = 0x10000000;
constexpr std::size_t SNAPSHOT_MAX = 128u << 20, CANDIDATES_MAX = 2u << 20;
constexpr u32 SETTLE = 4;            // game frames an entry (and the boxes) unchanged: settled
constexpr int SNAPSHOTS_MAX = 4;     // full snapshots of one list in a session
constexpr int STEPS_NEEDED = 3;
constexpr u32 VERIFY_FRAMES = 12;    // after the press is handed over: the cursor on the target by then

std::atomic<bool> fast_on{false};
std::string file_path;               // menus_learned.txt (under game_state_mutex)
bool file_read = false;

struct Region {
    u32 lo = 0, hi = 0;              // [lo, hi)
};
struct Cand {
    u32 addr = 0;
    u8 width = 0, variant = 0;
};
struct ScanJob {
    std::vector<Region> regions;
    std::vector<u8> a, b;
    u32 va[4] = {}, vb[4] = {};
    bool use[4] = {};
    std::atomic<bool> done{false};
    std::vector<Cand> out;
    bool overflow = false;
};
enum { L_NONE, L_BASE, L_SCAN, L_CANDS, L_GIVEN_UP };
struct Learn {
    u32 hash = 0;
    int rows = 0, cols = 0;
    int phase = L_NONE;
    std::vector<Region> regions;
    std::vector<u8> base;
    int base_row = 0, base_col = 0;
    std::shared_ptr<ScanJob> job;
    int job_row = 0, job_col = 0;
    std::vector<Cand> cands;
    int last_row = 0, last_col = 0, steps = 0, snapshots = 0;
    std::size_t logged = 0;
};
enum { A_STATIC = 0, A_POINTER = 1, A_GROUP = 2, A_HEAP = 3 };
struct Entry {
    u32 hash = 0;
    int rows = 0, cols = 0;
    int anchor = A_STATIC;
    u32 base = 0, off = 0;
    u8 width = 1, variant = 0;
    bool bad = false;
    int misses = 0, jumps = 0;
    u32 resolved_group = 0, resolved = 0;  // A_GROUP: the address found for that group object (0: none there)
    u32 missed_group = 0;
};
std::vector<Learn> learns;
std::vector<Entry> entries;

/// The list read at the frame's end: the one under the pointer last (Mh4gMenuClick's), its cursor, settled or not.
struct Seen {
    bool ok = false;
    u32 hash = 0, gaddr = 0;
    int rows = 0, cols = 0, row = 0, col = 0;
    u32 sig = 0, since = 0;
    std::vector<bool> present;       // rows * cols: an entry there
    bool settled(u32 frame) const { return ok && frame - since >= SETTLE; }
    bool has(int r, int c) const {
        return r >= 0 && c >= 0 && r < rows && c < cols && present[static_cast<std::size_t>(r * cols + c)];
    }
} seen;

enum { J_IDLE, J_ASKED, J_WRITTEN, J_VERIFY, J_FAILED };
struct Jump {
    int state = J_IDLE;
    u32 hash = 0;
    int rows = 0, cols = 0;
    int from_row = 0, from_col = 0, pre_row = 0, pre_col = 0, to_row = 0, to_col = 0, down = 0, right = 0;
    u32 addr = 0, old_value = 0, written = 0, asked = 0, deadline = 0;
    u8 width = 1;
} jump;

u32 Value(int variant, int row, int col, int cols) {
    switch (variant) {
    case 0: return static_cast<u32>(row * cols + col);
    case 1: return static_cast<u32>(row * cols + col + 1);
    case 2: return static_cast<u32>(row);
    default: return static_cast<u32>(row + 1);
    }
}
const char* VariantName(int v) {
    static const char* const N[] = {"the index", "the index + 1", "the row", "the row + 1"};
    return N[v & 3];
}

bool Mapped(RCtx* ctx, u32 a, u32 n) {
#ifdef RC_PAGED
    for (u64 p = a & ~0xFFFu; p < static_cast<u64>(a) + n; p += 0x1000) {
        if (!ctx->pages[p >> 12]) return false;
    }
    return true;
#else
    (void)ctx;
    return P().GuestMapped(a, n);
#endif
}

/// The mapped parts of [lo, hi) (pages), 1 MiB at a time where it can.
void AddMapped(RCtx* ctx, u32 lo, u32 hi, std::vector<Region>* out) {
    lo &= ~0xFFFu, hi = (hi + 0xFFF) & ~0xFFFu;
    auto add = [out](u32 a, u32 b) {
        if (!out->empty() && out->back().hi == a) out->back().hi = b;
        else out->push_back({a, b});
    };
    for (u32 c = lo; c < hi;) {
        const u32 chunk_end = std::min<u32>(hi, (c & ~0xFFFFFu) + 0x100000);
        if (Mapped(ctx, c, chunk_end - c)) {
            add(c, chunk_end);
        } else {
            for (u32 p = c; p < chunk_end; p += 0x1000) {
                if (Mapped(ctx, p, 0x1000)) add(p, p + 0x1000);
            }
        }
        c = chunk_end;
    }
}
std::vector<Region> MappedRegions(RCtx* ctx) {
    std::vector<Region> r;
    AddMapped(ctx, STATIC_LO, STATIC_HI, &r);
    AddMapped(ctx, HEAP_LO, HEAP_HI, &r);
    return r;
}
std::size_t RegionBytes(const std::vector<Region>& r) {
    std::size_t n = 0;
    for (const Region& g : r) n += g.hi - g.lo;
    return n;
}
bool InRegions(const std::vector<Region>& r, u32 a, u32 n) {
    for (const Region& g : r) {
        if (a >= g.lo && static_cast<u64>(a) + n <= g.hi) return true;
    }
    return false;
}
/// [a, a + n) of mapped memory into dst.
void Copy(RCtx* ctx, u32 a, u8* dst, u32 n) {
#ifdef RC_PAGED
    while (n > 0) {
        const u32 k = std::min<u32>(n, 0x1000 - (a & 0xFFF));
        const u8* page = ctx->pages[a >> 12];
        if (page) std::memcpy(dst, page + (a & 0xFFF), k);
        else std::memset(dst, 0, k);
        a += k, dst += k, n -= k;
    }
#else
    std::memcpy(dst, ctx->mem + a, n);
#endif
}
bool Snapshot(RCtx* ctx, const std::vector<Region>& regions, std::vector<u8>* out) {
    const std::size_t n = RegionBytes(regions);
    if (n == 0 || n > SNAPSHOT_MAX) return false;
    out->resize(n);
    std::size_t at = 0;
    for (const Region& g : regions) Copy(ctx, g.lo, out->data() + at, g.hi - g.lo), at += g.hi - g.lo;
    return true;
}
u32 ReadW(RCtx* ctx, u32 a, int width) {
    return width == 1 ? rd8(ctx, a) : width == 2 ? rd16(ctx, a) : rd32(ctx, a);
}
void WriteW(RCtx* ctx, u32 a, int width, u32 v) {
    if (width == 1) wr8(ctx, a, v);
    else if (width == 2) wr16(ctx, a, v);
    else wr32(ctx, a, v);
}

/// (the worker) The aligned u8 / u16 / u32 of the two snapshots that were va[v] and are vb[v].
void Scan(const std::shared_ptr<ScanJob>& job) {
    ScanJob& j = *job;
    std::size_t at = 0;
    for (const Region& g : j.regions) {
        const u32 n = g.hi - g.lo;
        const u8* A = j.a.data() + at;
        const u8* B = j.b.data() + at;
        for (u32 i = 0; i < n && !j.overflow; ++i) {
            for (int v = 0; v < 4; ++v) {
                if (!j.use[v] || A[i] != static_cast<u8>(j.va[v]) || B[i] != static_cast<u8>(j.vb[v])) continue;
                // (little-endian: the wider values share the low byte)
                if (j.va[v] < 256 && j.vb[v] < 256) j.out.push_back({g.lo + i, 1, static_cast<u8>(v)});
                if ((i & 1) == 0 && i + 2 <= n && j.va[v] < 0x10000 && j.vb[v] < 0x10000) {
                    u16 x, y;
                    std::memcpy(&x, A + i, 2), std::memcpy(&y, B + i, 2);
                    if (x == j.va[v] && y == j.vb[v]) j.out.push_back({g.lo + i, 2, static_cast<u8>(v)});
                }
                if ((i & 3) == 0 && i + 4 <= n) {
                    u32 x, y;
                    std::memcpy(&x, A + i, 4), std::memcpy(&y, B + i, 4);
                    if (x == j.va[v] && y == j.vb[v]) j.out.push_back({g.lo + i, 4, static_cast<u8>(v)});
                }
                if (j.out.size() > CANDIDATES_MAX) j.overflow = true;
            }
        }
        at += n;
    }
    j.a.clear(), j.a.shrink_to_fit(), j.b.clear(), j.b.shrink_to_fit();
    j.done.store(true, std::memory_order_release);
}

// ---- menus_learned.txt: "<group hash> <rows> <cols> <anchor> <base> <offset> <width> <variant> ok|bad" (hex hash,
// base and offset; anchor static, pointer, group or heap)
const char* const ANCHORS[] = {"static", "pointer", "group", "heap"};
void SaveFile() {
    if (file_path.empty()) return;
    std::ofstream f(file_path, std::ios::trunc);
    if (!f) {
        LogInfo("fast menu cursor: could not write {}", file_path);
        return;
    }
    f << "# MH4G Gear (PC): the menu lists' cursor variables the menu mouse learned (the fast menu cursor). One a line:\n"
         "# group hash, rows, columns, anchor (static: the address; pointer: [base] + offset; group: offset after a\n"
         "# pointer to the group's object; heap: the address), base, offset, width (bytes), value (0 index, 1 index + 1,\n"
         "# 2 row, 3 row + 1), ok or bad (bad: never used, never learned again). Delete a line to learn it again.\n";
    for (const Entry& e : entries) {
        f << fmt::format("{:08X} {} {} {} {:08X} {:X} {} {} {}\n", e.hash, e.rows, e.cols, ANCHORS[e.anchor & 3], e.base,
                         e.off, e.width, e.variant, e.bad ? "bad" : "ok");
    }
}
void ReadFile() {
    if (file_read || file_path.empty()) return;
    file_read = true;
    entries.clear();
    std::ifstream f(file_path);
    std::string line;
    while (std::getline(f, line)) {
        if (line.empty() || line[0] == '#') continue;
        std::istringstream in(line);
        std::string hash, anchor, base, off, state;
        Entry e;
        int width = 0, variant = 0;
        if (!(in >> hash >> e.rows >> e.cols >> anchor >> base >> off >> width >> variant >> state)) continue;
        e.hash = static_cast<u32>(std::strtoul(hash.c_str(), nullptr, 16));
        e.base = static_cast<u32>(std::strtoul(base.c_str(), nullptr, 16));
        e.off = static_cast<u32>(std::strtoul(off.c_str(), nullptr, 16));
        e.anchor = -1;
        for (int a = 0; a < 4; ++a) {
            if (anchor == ANCHORS[a]) e.anchor = a;
        }
        if (e.anchor < 0 || e.rows <= 0 || e.cols <= 0 || (width != 1 && width != 2 && width != 4) || variant < 0 ||
            variant > 3)
            continue;
        e.width = static_cast<u8>(width), e.variant = static_cast<u8>(variant), e.bad = state == "bad";
        entries.push_back(e);
    }
    if (!entries.empty()) LogInfo("fast menu cursor: {} lists known from {}", entries.size(), file_path);
}
Entry* FindEntry(u32 hash, int rows, int cols) {
    for (Entry& e : entries) {
        if (e.hash == hash && e.rows == rows && e.cols == cols) return &e;
    }
    return nullptr;
}

/// Every aligned u32 of the mapped heap equal to `value`.
std::vector<u32> FindWords(RCtx* ctx, const std::vector<Region>& regions, u32 value, std::size_t max) {
    std::vector<u32> hits;
    std::vector<u8> buf(0x10000);
    for (const Region& g : regions) {
        if (g.lo < HEAP_LO) continue;
        for (u32 c = g.lo; c < g.hi && hits.size() < max; c += 0x10000) {
            const u32 n = std::min<u32>(0x10000, g.hi - c);
            Copy(ctx, c, buf.data(), n);
            for (u32 i = 0; i + 4 <= n; i += 4) {
                u32 w;
                std::memcpy(&w, buf.data() + i, 4);
                if (w == value && hits.size() < max) hits.push_back(c + i);
            }
        }
    }
    return hits;
}
/// A pointer to G's object in the 0x400 bytes before `a`: its address (the nearest), or 0.
u32 GroupPointerBefore(RCtx* ctx, u32 a, u32 gaddr) {
    const u32 lo = a >= 0x400 ? (a - 0x400) & ~3u : 0;
    if (!Mapped(ctx, lo, a - lo)) return 0;
    for (u32 p = (a - 1) & ~3u; p >= lo && p < a; p -= 4) {
        if (rd32(ctx, p) == gaddr) return p;
        if (p < 4) break;
    }
    return 0;
}

/// The learned variable's address now (0: not found, or its value does not say the cursor's entry: no jump).
u32 Resolve(RCtx* ctx, Entry& e, u32 gaddr, int row, int col) {
    u32 a = 0;
    switch (e.anchor) {
    case A_STATIC:
    case A_HEAP: a = e.base; break;
    case A_POINTER: {
        const u32 p = Mapped(ctx, e.base, 4) ? rd32(ctx, e.base) : 0;
        a = DataPointer(p) ? p + e.off : 0;
        break;
    }
    default: {
        if (e.resolved_group == gaddr) {
            a = e.resolved;
            break;
        }
        e.resolved_group = gaddr, e.resolved = 0;
        const std::vector<Region> regions = MappedRegions(ctx);
        u32 found = 0;
        int n = 0;
        for (const u32 p : FindWords(ctx, regions, gaddr, 4096)) {
            const u32 c = p + e.off;
            if (InRegions(regions, c, e.width) && ReadW(ctx, c, e.width) == Value(e.variant, row, col, e.cols))
                found = c, ++n;
        }
        if (n == 1) e.resolved = found;
        a = e.resolved;
        break;
    }
    }
    if (a == 0 || (a & (e.width - 1)) != 0 || !Mapped(ctx, a, e.width)) return 0;
    if (ReadW(ctx, a, e.width) != Value(e.variant, row, col, e.cols)) return 0;
    return a;
}

/// The anchor of a variable found at `a` (G's object at gaddr): static, a pointer of .data / .bss to the object around
/// it, a pointer to G's object before it, or (none of those) the heap's address.
Entry Anchor(RCtx* ctx, u32 a, u32 gaddr) {
    Entry e;
    if (a >= STATIC_LO && a < STATIC_HI) {
        e.anchor = A_STATIC, e.base = a;
        return e;
    }
    std::vector<Region> statics;
    AddMapped(ctx, STATIC_LO, STATIC_HI, &statics);
    u32 best_s = 0, best_off = 0x2000;
    for (const Region& g : statics) {
        for (u32 s = g.lo; s + 4 <= g.hi; s += 4) {
            const u32 p = rd32(ctx, s);
            if (p >= HEAP_LO && p < HEAP_HI && (p & 3) == 0 && p <= a && a - p < best_off) best_s = s, best_off = a - p;
        }
    }
    const u32 gp = GroupPointerBefore(ctx, a, gaddr);
    if (best_s != 0 && (best_off < 0x1000 || gp == 0)) {
        e.anchor = A_POINTER, e.base = best_s, e.off = best_off;
    } else if (gp != 0) {
        e.anchor = A_GROUP, e.off = a - gp;
    } else {
        e.anchor = A_HEAP, e.base = a;
    }
    return e;
}

Learn& LearnFor(u32 hash, int rows, int cols) {
    for (Learn& l : learns) {
        if (l.hash == hash && l.rows == rows && l.cols == cols) return l;
    }
    if (learns.size() >= 64) learns.erase(learns.begin());
    Learn l;
    l.hash = hash, l.rows = rows, l.cols = cols;
    learns.push_back(std::move(l));
    return learns.back();
}

bool TakeBase(RCtx* ctx, Learn& l, int row, int col) {
    if (l.snapshots >= SNAPSHOTS_MAX) {
        l.phase = L_GIVEN_UP;
        LogInfo("fast menu cursor: group {:08X} ({}x{}): given up ({} snapshots without a variable)", l.hash, l.rows,
                l.cols, l.snapshots);
        return false;
    }
    for (Learn& o : learns) {  // (one snapshot kept at a time: another list's waiting for its step lets it go)
        if (&o != &l && o.phase == L_BASE) o.base.clear(), o.base.shrink_to_fit(), o.phase = L_NONE;
    }
    const s64 t0 = SteadyNs();
    l.regions = MappedRegions(ctx);
    if (!Snapshot(ctx, l.regions, &l.base)) {
        l.phase = L_GIVEN_UP;
        LogInfo("fast menu cursor: group {:08X}: the game's memory could not be read ({} MiB mapped): no learning",
                l.hash, RegionBytes(l.regions) >> 20);
        return false;
    }
    ++l.snapshots;
    l.base_row = row, l.base_col = col, l.phase = L_BASE;
    LogInfo("fast menu cursor: learning group {:08X} ({}x{}): memory taken at row {} col {} ({} MiB in {} regions, "
            "{:.1f} ms)", l.hash, l.rows, l.cols, row, col, l.base.size() >> 20, l.regions.size(),
            (SteadyNs() - t0) / 1e6);
    return true;
}

/// One settled frame of the list (row, col) while it is learned.
void LearnStep(RCtx* ctx, const GroupNote& g, int row, int col) {
    if (FindEntry(g.hash, seen.rows, seen.cols)) return;
    Learn& l = LearnFor(g.hash, seen.rows, seen.cols);
    const int cols = l.cols;
    switch (l.phase) {
    case L_NONE:
        TakeBase(ctx, l, row, col);
        return;
    case L_BASE: {
        if (row == l.base_row && col == l.base_col) return;
        if (std::abs(row - l.base_row) + std::abs(col - l.base_col) != 1) {  // (not one step: from here instead)
            l.base.clear(), l.phase = L_NONE;
            TakeBase(ctx, l, row, col);
            return;
        }
        auto job = std::make_shared<ScanJob>();
        job->regions = MappedRegions(ctx);
        bool same_map = job->regions.size() == l.regions.size();
        for (std::size_t i = 0; same_map && i < l.regions.size(); ++i)
            same_map = job->regions[i].lo == l.regions[i].lo && job->regions[i].hi == l.regions[i].hi;
        if (!same_map) {  // (the heap's pages changed: start again here)
            l.base.clear(), l.phase = L_NONE;
            TakeBase(ctx, l, row, col);
            return;
        }
        job->regions = l.regions;
        if (!Snapshot(ctx, job->regions, &job->b)) {
            l.phase = L_GIVEN_UP;
            return;
        }
        job->a = std::move(l.base);
        l.base.clear();
        for (int v = 0; v < 4; ++v) {
            job->va[v] = Value(v, l.base_row, l.base_col, cols), job->vb[v] = Value(v, row, col, cols);
            job->use[v] = job->va[v] != job->vb[v] && (v < 2 || cols > 1);
        }
        l.job = job, l.job_row = row, l.job_col = col, l.phase = L_SCAN;
        std::thread([job] { Scan(job); }).detach();
        LogInfo("fast menu cursor: group {:08X}: one step, row {} col {} to row {} col {}: comparing", l.hash, l.base_row,
                l.base_col, row, col);
        return;
    }
    case L_SCAN: {
        if (!l.job->done.load(std::memory_order_acquire)) return;
        std::shared_ptr<ScanJob> job = std::move(l.job);
        l.job.reset();
        if (job->overflow || job->out.empty()) {
            LogInfo("fast menu cursor: group {:08X}: {} after the first step: again", l.hash,
                    job->overflow ? "too many candidates" : "no candidate");
            l.phase = L_NONE;
            return;
        }
        l.cands = std::move(job->out);
        l.last_row = l.job_row, l.last_col = l.job_col, l.steps = 1, l.phase = L_CANDS;
        LogInfo("fast menu cursor: group {:08X}: {} candidates after the first step", l.hash, l.cands.size());
        [[fallthrough]];
    }
    case L_CANDS: {
        if (row == l.last_row && col == l.last_col) return;
        const std::vector<Region> regions = MappedRegions(ctx);
        std::vector<Cand> keep;
        for (const Cand& c : l.cands) {
            if (InRegions(regions, c.addr, c.width) && ReadW(ctx, c.addr, c.width) == Value(c.variant, row, col, cols))
                keep.push_back(c);
        }
        l.cands.swap(keep);
        l.last_row = row, l.last_col = col, ++l.steps;
        // (one address: its narrowest match, never wider than the variable; a wider one matched only with zeros above)
        std::sort(l.cands.begin(), l.cands.end(),
                  [](const Cand& a, const Cand& b) { return a.addr != b.addr ? a.addr < b.addr : a.width < b.width; });
        std::vector<Cand> unique;
        for (const Cand& c : l.cands) {
            if (unique.empty() || unique.back().addr != c.addr) unique.push_back(c);
        }
        if (unique.empty()) {
            LogInfo("fast menu cursor: group {:08X}: no candidate left after {} steps: again", l.hash, l.steps);
            l.cands.clear(), l.phase = L_NONE;
            return;
        }
        if (unique.size() != l.logged) {
            l.logged = unique.size();
            LogInfo("fast menu cursor: group {:08X}: {} addresses left after {} steps", l.hash, unique.size(), l.steps);
        }
        if (l.steps < STEPS_NEEDED) return;
        const Cand* pick = unique.size() == 1 ? &unique[0] : nullptr;
        if (!pick && unique.size() <= 8) {  // (a few: the one with a pointer to G's object before it, if one alone has)
            int n = 0;
            for (const Cand& c : unique) {
                if (GroupPointerBefore(ctx, c.addr, g.address)) pick = &c, ++n;
            }
            if (n != 1) pick = nullptr;
        }
        if (!pick) return;
        Entry e = Anchor(ctx, pick->addr, g.address);
        e.hash = l.hash, e.rows = l.rows, e.cols = l.cols, e.width = pick->width, e.variant = pick->variant;
        if (e.anchor == A_GROUP) e.resolved_group = g.address, e.resolved = pick->addr;
        entries.push_back(e);
        SaveFile();
        LogInfo("fast menu cursor: group {:08X} ({}x{}) learned after {} steps: {} at {:08X} (u{}), anchor {} {:08X} + "
                "{:X}", e.hash, e.rows, e.cols, l.steps, VariantName(e.variant), pick->addr, 8 * e.width,
                ANCHORS[e.anchor], e.base, e.off);
        l.cands.clear(), l.cands.shrink_to_fit();
        return;
    }
    default:
        return;
    }
}

void Fail(const char* why) {
    if (jump.state == J_ASKED) jump.state = J_FAILED;
    LogInfo("fast menu cursor: no jump on group {:08X} ({})", jump.hash, why);
}

/// The jump's states on this frame (the list read: `ok`).
void JumpStep(RCtx* ctx, const GroupNote* g, u32 frame) {
    const bool same = g && seen.ok && seen.hash == jump.hash && seen.rows == jump.rows && seen.cols == jump.cols;
    switch (jump.state) {
    case J_ASKED: {
        if (!same || frame - jump.asked > 30) return Fail("the list is gone");
        if (seen.row != jump.from_row || seen.col != jump.from_col) return Fail("the cursor moved");
        if (!seen.settled(frame)) return;
        Entry* e = FindEntry(jump.hash, jump.rows, jump.cols);
        if (!e || e->bad) return Fail("not known");
        const u32 a = Resolve(ctx, *e, g->address, seen.row, seen.col);
        if (a == 0) {
            if (e->missed_group != g->address) {
                e->missed_group = g->address;
                if (++e->misses >= 3) {  // (three openings where it was not found: learned again)
                    LogInfo("fast menu cursor: group {:08X}: its variable not found again: learned anew", e->hash);
                    entries.erase(entries.begin() + (e - entries.data()));
                    for (std::size_t i = 0; i < learns.size(); ++i) {
                        if (learns[i].hash == jump.hash && learns[i].rows == jump.rows && learns[i].cols == jump.cols)
                            learns.erase(learns.begin() + static_cast<std::ptrdiff_t>(i));
                    }
                    SaveFile();
                }
            }
            return Fail("its variable not found here, or it does not say the cursor's entry (scrolled?)");
        }
        jump.addr = a, jump.width = e->width;
        jump.old_value = ReadW(ctx, a, e->width);
        jump.written = Value(e->variant, jump.pre_row, jump.pre_col, jump.cols);
        WriteW(ctx, a, e->width, jump.written);
        jump.state = J_WRITTEN, jump.deadline = frame + 60;  // (the app takes the press within a few of its frames)
        return;
    }
    case J_WRITTEN:
        if (frame - jump.deadline < 0x80000000u) {  // (never handed over: put back)
            if (ReadW(ctx, jump.addr, jump.width) == jump.written) WriteW(ctx, jump.addr, jump.width, jump.old_value);
            jump.state = J_IDLE;
        }
        return;
    case J_VERIFY: {
        if (same && seen.row == jump.to_row && seen.col == jump.to_col) {
            Entry* e = FindEntry(jump.hash, jump.rows, jump.cols);
            if (e && e->jumps++ == 0)
                LogInfo("fast menu cursor: group {:08X}: jumped from row {} col {} to row {} col {} (one press)", jump.hash,
                        jump.from_row, jump.from_col, jump.to_row, jump.to_col);
            jump.state = J_IDLE;
            return;
        }
        if (!same) {  // (the list gone: nothing to tell)
            jump.state = J_IDLE;
            return;
        }
        if (frame - jump.deadline >= 0x80000000u) return;
        // the cursor is not on the target: the old value back (if the game left ours), and the list marked bad when
        // the write did nothing (the cursor where it was, or one step from there)
        const bool restored = ReadW(ctx, jump.addr, jump.width) == jump.written;
        if (restored) WriteW(ctx, jump.addr, jump.width, jump.old_value);
        const bool stuck = (seen.row == jump.from_row && seen.col == jump.from_col) ||
                           (seen.row == jump.from_row + jump.down && seen.col == jump.from_col + jump.right);
        Entry* e = FindEntry(jump.hash, jump.rows, jump.cols);
        if (stuck && e && !e->bad) {
            e->bad = true;
            SaveFile();
        }
        LogInfo("fast menu cursor: group {:08X}: the jump to row {} col {} left the cursor on row {} col {}{}{}",
                jump.hash, jump.to_row, jump.to_col, seen.row, seen.col, restored ? ", the old value back" : "",
                stuck && e ? ": marked bad (the menu mouse steps there)" : "");
        jump.state = J_IDLE;
        return;
    }
    default:
        return;
    }
}

/// A hash of the list's entries' places (the list moving or scrolling: not settled).
u32 Signature(const List& l, int cursor) {
    u32 h = 2166136261u;
    auto mix = [&h](u32 v) { h = (h ^ v) * 16777619u; };
    mix(static_cast<u32>(l.entries.size())), mix(static_cast<u32>(cursor));
    for (const menu_mouse::Box& b : l.boxes) {
        mix(static_cast<u32>(std::lround(b.x0 * 2))), mix(static_cast<u32>(std::lround(b.y0 * 2)));
        mix(static_cast<u32>(std::lround(b.x1 * 2))), mix(static_cast<u32>(std::lround(b.y1 * 2)));
    }
    return h;
}
}  // namespace fast_cursor

void UpdateActiveList() {
    using namespace menu_mouse;
    const auto& G = groups_shown;
    std::vector<GroupSeq> now;
    for (const GroupNote& g : G) {
        bool dup = false;
        for (const GroupSeq& n : now) dup |= n.hash == g.hash;
        if (dup) continue;
        u64 seq = 0;
        for (const GroupSeq& o : group_seq) {
            if (o.hash == g.hash) seq = o.seq;
        }
        now.push_back({g.hash, seq ? seq : ++group_seq_counter});
    }
    group_seq.swap(now);
    u32 best = 0;
    if (panes_wanted) {
        u64 best_seq = 0;
        for (int gi = 0; gi < static_cast<int>(G.size()); ++gi) {
            const GroupNote& g = G[gi];
            if (g.from_touch || !(g.x1 > g.x0)) continue;
            u64 seq = 0;
            for (const GroupSeq& o : group_seq) {
                if (o.hash == g.hash) seq = o.seq;
            }
            if (seq <= best_seq) continue;
            List l;
            const char* how = "";
            if (!FindList(g, 0, 0, &l, false) || FindCursor(gi, l, &how) < 0) continue;
            // (no column of item icons beside a list (16 px wide entries, their own group, shown with it: the item
            // pouch's, the combining list's, the Palico's gear's), nor the Palico status's info pane: the list is the
            // words' beside them)
            if (l.boxes.empty() || l.boxes[0].w() < 40 || g.hash == 0x68011828) continue;
            best = g.hash, best_seq = seq;
        }
    }
    if (best != active_list) {
        active_list = best;
        if (best) LogInfo("menu mouse: active list {:08X}", best);
    }
}

void FastCursorFrame(RCtx* ctx, bool loading) {
    using namespace fast_cursor;
    const u32 frame = game_state.frame;
    const bool on = fast_on.load(std::memory_order_relaxed) && japanese_controls && !loading && game_state.menu == 1;
    if (on) ReadFile();
    // the list under the pointer last, and its cursor
    const GroupNote* g = nullptr;
    int gi = -1;
    if (on && menu_mouse::watch_hash != 0) {
        for (int i = static_cast<int>(groups_shown.size()) - 1; i >= 0 && !g; --i) {
            if (groups_shown[i].hash == menu_mouse::watch_hash && !groups_shown[i].from_touch) g = &groups_shown[i], gi = i;
        }
    }
    List l;
    int cursor = -1;
    if (g && menu_mouse::FindList(*g, menu_mouse::watch_x, menu_mouse::watch_y, &l)) {
        const char* how = "";
        cursor = menu_mouse::FindCursor(gi, l, &how);
    }
    if (cursor < 0) {
        seen.ok = false;
        g = nullptr;
    } else {
        const int row = l.row[cursor], col = l.col[cursor];
        const u32 sig = Signature(l, cursor);
        if (!seen.ok || seen.hash != g->hash || seen.gaddr != g->address || seen.rows != l.rows || seen.cols != l.cols ||
            seen.sig != sig) {
            seen.ok = true, seen.hash = g->hash, seen.gaddr = g->address, seen.rows = l.rows, seen.cols = l.cols;
            seen.row = row, seen.col = col, seen.sig = sig, seen.since = frame;
            seen.present.assign(static_cast<std::size_t>(l.rows * l.cols), false);
            for (std::size_t e = 0; e < l.entries.size(); ++e)
                seen.present[static_cast<std::size_t>(l.row[e] * l.cols + l.col[e])] = true;
        }
    }
    if (jump.state != J_IDLE) {
        JumpStep(ctx, g, frame);
        return;  // (no learning around a jump)
    }
    if (g && seen.settled(frame)) LearnStep(ctx, *g, seen.row, seen.col);
}
}  // namespace mh4g

namespace mh4g {
/// A name as the layouts' hashes are made (~CRC-32: "ui407_cursor00" is 046CE912), to check a name read against its hash.
u32 NameHash(const std::string& name) {
    u32 c = 0xffffffffu;
    for (const char ch : name) {
        c ^= static_cast<u8>(ch);
        for (int k = 0; k < 8; ++k) c = (c >> 1) ^ (0xedb88320u & (0u - (c & 1u)));
    }
    return c;  // (the CRC's final inversion left out)
}

/// A name for the dump: ' name' (hash ok) or ' name' (hash differs), or nothing.
std::string DumpName(const std::string& name, u32 hash) {
    if (name.empty()) return {};
    return fmt::format(" '{}'{}", name, NameHash(name) == hash ? "" : " (not its hash)");
}

/// A text pane's characters (its glyphs' null after it, `null` in dump_panes, and that null's sprites): the small
/// font's as ASCII, the big font's as {cell} (GlyphCode - GLYPH_BIG: page * 4096 + row * 64 + column, in hex), and all as
/// codes in hex (a shadowed text has each glyph twice).
std::string DumpGlyphs(u32 null, u32 end) {
    std::string text, codes;
    for (u32 k = null + 1; k < end && dump_panes[k].depth > dump_panes[null].depth; ++k) {
        const DumpPane& c = dump_panes[k];
        if (c.kind != PANE.kind_sprite || !c.data_read) continue;
        u32 texture = 0;
        float uv[3] = {};
        std::memcpy(&texture, c.raw_data + PANE.sprite_texture, 4);
        std::memcpy(uv, c.raw_data + PANE.sprite_uv, sizeof uv);
        const s32 code = GlyphCode(texture, uv[0], uv[1], uv[2]);
        if (code < 0) text += "{?}", codes += " ?";
        else if (code < GLYPH_BIG) text += static_cast<char>(code), codes += fmt::format(" {:02X}", code);
        else text += fmt::format("{{{:X}}}", code - GLYPH_BIG), codes += fmt::format(" F{:X}", code - GLYPH_BIG);
    }
    return fmt::format(" text \"{}\" (codes{})", text, codes.empty() ? std::string(" none") : codes);
}

/// The menu dump (F8) of the frame just ended: the dumped groups (dump_groups, dump_panes), their notes (groups_shown,
/// panes_shown) and the menu mouse's reading of them. Under game_state_mutex.
std::string DumpText() {
    using namespace menu_mouse;
    std::string t;
    t.reserve(1u << 20);
    const float x = dump_x, y = dump_y;
    const bool pointer = std::isfinite(x) && std::isfinite(y);
    t += fmt::format("MH4G menu dump: game frame {}, menu {}, {} groups drawn ({} noted on the top screen), {} panes "
                     "dumped (at most {})\n", game_state.frame, game_state.menu, dump_groups.size(), groups_shown.size(),
                     dump_panes.size(), DUMP_PANES_MAX);
    t += "Pane offsets (hooks.cpp PaneLayout PANE): ";
    t += fmt::format("group first +{:X} flags +{:X} shown {:X}, place constants +{:X} +{:X}; pane hash +{:X} data +{:X} "
                     "kind +{:X} next +{:X} parent +{:X} child +{:X}; sprite pos +{:X} size +{:X} scale +{:X} colours "
                     "+{:X} alpha +{:X} flags +{:X} (shown {:X}, origin {:X}); null pos +{:X} scale +{:X} alpha +{:X}; "
                     "text pos +{:X} box +{:X} (x left, y up)\n", PANE.group_first, PANE.group_flags,
                     PANE.group_shown_bit, PANE.constants_x, PANE.constants_y, PANE.hash, PANE.data, PANE.kind,
                     PANE.next, PANE.parent, PANE.child, PANE.sprite_pos, PANE.sprite_size, PANE.sprite_scale,
                     PANE.sprite_colours, PANE.sprite_alpha, PANE.sprite_flags, PANE.sprite_shown_bit,
                     PANE.sprite_origin_mask, PANE.null_pos, PANE.null_scale, PANE.null_alpha, PANE.text_pos,
                     PANE.text_size);

    // the menu mouse at the pointer
    t += fmt::format("\n== The menu wheel's L/R icons (Mh4gMenuShowsLR): {} (group {:08X}, pane {:08X}: {})\n", menu_lr,
                     menu_lr_group, menu_lr_pane, menu_lr_why.empty() ? std::string("none") : menu_lr_why);
    t += "\n== The menu mouse at the pointer\n";
    if (!pointer) {
        t += "  (the pointer is not on the top screen)\n";
    } else {
        t += fmt::format("  pointer on the top screen (400 x 240): {:.1f},{:.1f}\n", x, y);
        ProjectedTouch p;
        if (ProjectedTouchLocked(x, y, &p, true))
            t += fmt::format("  Mh4gProjectedTouchAt: group {:08X} {}: the stylus at {},{}\n", p.group, GroupName(p.group),
                             p.touch_x, p.touch_y);
        else t += "  Mh4gProjectedTouchAt: none\n";
        const MenuClick c = MenuClickLocked(x, y, true);
        static const char* const KINDS[] = {"A", "choose (A)", "move"};
        t += fmt::format("  Mh4gMenuClick: {} (group {:08X} {}, entry {}, cursor {}, {} rows x {} cols, down {:+d} right "
                         "{:+d})\n", KINDS[std::clamp(c.kind, 0, 2)], c.group, GroupName(c.group), c.entry, c.cursor,
                         c.rows, c.cols, c.down, c.right);
    }
    t += "\n== The noted groups (groups_shown: the top screen's, shown), and their lists and cursors\n";
    for (int gi = 0; gi < static_cast<int>(groups_shown.size()); ++gi) {
        const GroupNote& g = groups_shown[gi];
        const Box top = OnTop(g, g.x0, g.y0, g.x1, g.y1);
        Box tb;
        const bool real = RealTouchGroup(g, &tb);
        int solid = 0, shown = 0;
        for (u32 i = g.first; i < g.first + g.count; ++i) solid += panes_shown[i].solid, shown += panes_shown[i].shown;
        t += fmt::format("  [{}] {:08X} {} at {:08X}: {}, move {:.3f} {:.1f} {:.1f}, {} panes ({} shown, {} solid), box "
                         "{:.1f},{:.1f}-{:.1f},{:.1f} (own screen) {:.1f},{:.1f}-{:.1f},{:.1f} (top){}\n", gi, g.hash,
                         GroupName(g.hash), g.address, g.from_touch ? "a touch-screen group" : "a top-screen group",
                         g.move.scale, g.move.tx, g.move.ty, g.count, shown, solid, g.x0, g.y0, g.x1, g.y1, top.x0, top.y0,
                         top.x1, top.y1, g.from_touch ? (real ? ", a real touch menu" : ", no real touch menu (no box)") : "");
        if (pointer && g.from_touch && g.move.scale > 0) {
            float bx = 0, by = 0;
            TouchOf(g, x, y, &bx, &by);
            t += fmt::format("      the pointer through its move: {:.1f},{:.1f} on the touch screen\n", bx, by);
        }
        if (g.from_touch) continue;
        for (int pass = 0; pass < 2; ++pass) {
            if (pass == 0 && !pointer) continue;
            List l;
            if (!FindList(g, pointer ? x : 0, pointer ? y : 0, &l, pass == 1)) {
                t += pass == 0 ? "      list under the pointer: none\n" : "      largest list: none\n";
                continue;
            }
            t += fmt::format("      {}: {} entries, {} rows x {} cols, clicked {}, twin {:08X} (on entry {})\n",
                             pass == 0 ? "list under the pointer" : "largest list", l.entries.size(), l.rows, l.cols,
                             l.clicked, l.twin, l.twin_entry);
            for (std::size_t e = 0; e < l.entries.size(); ++e) {
                const PaneNote& q = panes_shown[l.entries[e]];
                t += fmt::format("        entry {} (row {} col {}): pane #{} {:08X} at {:08X} kind {}, top {:.1f},{:.1f}-"
                                 "{:.1f},{:.1f}\n", e, l.row[e], l.col[e], l.entries[e] - g.first, q.hash, q.address,
                                 q.kind, l.boxes[e].x0, l.boxes[e].y0, l.boxes[e].x1, l.boxes[e].y1);
            }
            const char* how = "";
            const int cursor = FindCursor(gi, l, &how);
            t += cursor >= 0 ? fmt::format("        cursor: entry {} (by {})\n", cursor, how)
                             : std::string("        cursor: not found\n");
        }
    }

    t += "\n== Every group drawn this frame (either screen), its constants, and its panes\n";
    for (std::size_t di = 0; di < dump_groups.size(); ++di) {
        const DumpGroup& d = dump_groups[di];
        if (t.size() > DUMP_BYTES_MAX) {
            t += fmt::format("(cut: over {} bytes; {} groups more)\n", DUMP_BYTES_MAX, dump_groups.size() - di);
            break;
        }
        t += fmt::format("\n## group {} {:08X} {} at {:08X}: screen {} ({}), flags {:08X} ({}), {}, OneScreen move {}, "
                         "noted {}, {} panes{}\n", di, d.hash, GroupName(d.hash), d.address, d.screen,
                         d.screen == 0 ? "top" : "touch", d.flags, d.flags & PANE.group_shown_bit ? "shown" : "hidden",
                         d.from_touch ? "a touch-screen group" : "its own screen's",
                         d.moved ? fmt::format("{:.3f} {:.1f} {:.1f}", d.move.scale, d.move.tx, d.move.ty)
                                 : std::string("none"),
                         d.noted, d.count, d.name.empty() ? std::string() : ", name" + DumpName(d.name, d.hash));
        t += fmt::format("   constants at {:08X}:", d.constants);
        for (int i = 0; i < 24; ++i) t += fmt::format("{}{:.5g}", i % 4 == 0 ? (i ? " |" : " ") : " ", d.c[i]);
        t += "\n   group object (0x100 bytes):\n";
        HexDump(&t, d.raw, sizeof d.raw, true);
        const GroupNote* note = d.noted >= 0 && d.noted < static_cast<s32>(groups_shown.size()) &&
                                        groups_shown[d.noted].address == d.address ? &groups_shown[d.noted] : nullptr;
        for (u32 i = d.first; i < d.first + d.count; ++i) {
            const DumpPane& p = dump_panes[i];
            if (t.size() > DUMP_BYTES_MAX) {
                t += fmt::format("   (cut: over {} bytes)\n", DUMP_BYTES_MAX);
                break;
            }
            u32 hash = 0;
            std::memcpy(&hash, p.raw + PANE.hash, 4);
            t += fmt::format("   pane #{} depth {} parent {} at {:08X}: hash {:08X} kind {} data {:08X}{}{}", i - d.first,
                             p.depth, p.parent < 0 ? -1 : p.parent - static_cast<s32>(d.first), p.address, hash, p.kind,
                             p.data, p.data_read ? "" : " (not data)",
                             p.name.empty() ? std::string() : ", name" + DumpName(p.name, hash));
            if (p.kind == PANE.kind_text && i + 1 < d.first + d.count) {  // (its glyphs: the null of no name after it)
                const DumpPane& n = dump_panes[i + 1];
                u32 h = 0;
                std::memcpy(&h, n.raw + PANE.hash, 4);
                if (h == 0 && n.kind == PANE.kind_null && n.parent == p.parent)
                    t += DumpGlyphs(i + 1, d.first + d.count);
            }
            if (p.kind == PANE.kind_sprite && p.data_read) {  // (a picture: its texture and UV cell)
                u32 texture = 0;
                float uv[4] = {};
                std::memcpy(&texture, p.raw_data + PANE.sprite_texture, 4);
                std::memcpy(uv, p.raw_data + PANE.sprite_uv, sizeof uv);
                if (!(texture & PANE.sprite_glyph_bit))
                    t += fmt::format(" texture {} uv {:.4f},{:.4f} size {:.4f},{:.4f}", texture, uv[0], uv[1], uv[2],
                                     uv[3]);
            }
            const PaneNote* pn = nullptr;
            if (note) {
                for (u32 k = note->first; k < note->first + note->count; ++k) {
                    if (panes_shown[k].address == p.address) {
                        pn = &panes_shown[k];
                        break;
                    }
                }
            }
            if (pn) {
                const Box b = PaneTop(*note, *pn);
                t += fmt::format(" | rect {:.1f},{:.1f}-{:.1f},{:.1f} (own) {:.1f},{:.1f}-{:.1f},{:.1f} (top){}{}", pn->x0,
                                 pn->y0, pn->x1, pn->y1, b.x0, b.y0, b.x1, b.y1, pn->shown ? " shown" : " hidden",
                                 pn->solid ? " solid" : "");
            }
            t += "\n     pane object:\n";
            HexDump(&t, p.raw, sizeof p.raw, false);
            if (p.data_read) {
                t += "     its data:\n";
                HexDump(&t, p.raw_data, sizeof p.raw_data, true);
            }
        }
    }
    return t;
}
}  // namespace mh4g
}  // namespace

int Mh4gMenuShowsLR(std::uint32_t* group) {
    if (group) *group = 0;
    if (!japanese_controls) return -1;
    std::lock_guard lock(game_state_mutex);
    if (group) *group = mh4g::menu_lr_group;
    return mh4g::menu_lr;
}

bool Mh4gProjectedTouchAt(float x, float y, ProjectedTouch* hit) {
    if (!japanese_controls || hit == nullptr || !(x >= 0 && x < 400 && y >= 0 && y < 240)) return false;
    std::lock_guard lock(game_state_mutex);
    if ((game_state.menu != 1 && game_state.front_end != 1)) return false;
    return menu_mouse::ProjectedTouchLocked(x, y, hit, false);
}

void Mh4gProjectedToTouch(const ProjectedTouch& p, float x, float y, int* touch_x, int* touch_y) {
    const float s = p.scale > 0 ? p.scale : 1.0f;
    *touch_x = std::clamp(static_cast<int>(160 + (x - 200 - p.tx) / s), 0, 319);
    *touch_y = std::clamp(static_cast<int>(120 + (y - 120 - p.ty) / s), 0, 239);
}

MenuClick Mh4gMenuClick(float x, float y) {
    if (!japanese_controls || !(x >= 0 && x < 400 && y >= 0 && y < 240)) return {};
    std::lock_guard lock(game_state_mutex);
    if ((game_state.menu != 1 && game_state.front_end != 1)) return {};
    return menu_mouse::MenuClickLocked(x, y, false);
}

void Mh4gMenuCursorFile(const std::string& learned_path) {
    std::lock_guard lock(game_state_mutex);
    mh4g::fast_cursor::file_path = learned_path, mh4g::fast_cursor::file_read = false;
    mh4g::fast_cursor::ReadFile();
}

void Mh4gFastMenuCursor(bool on) {
    mh4g::fast_cursor::fast_on.store(on, std::memory_order_relaxed);
}

bool Mh4gMenuJumpKnown(std::uint32_t group, int rows, int cols) {
    using namespace mh4g::fast_cursor;
    if (!japanese_controls || !fast_on.load(std::memory_order_relaxed)) return false;
    std::lock_guard lock(game_state_mutex);
    const Entry* e = FindEntry(group, rows, cols);
    return e && !e->bad;
}

bool Mh4gMenuJump(std::uint32_t group, int rows, int cols, int cursor, int target) {
    using namespace mh4g::fast_cursor;
    if (!japanese_controls || !fast_on.load(std::memory_order_relaxed) || cols <= 0 || cursor < 0 || target < 0)
        return false;
    std::lock_guard lock(game_state_mutex);
    if (game_state.menu != 1 || jump.state != J_IDLE) return false;
    const Entry* e = FindEntry(group, rows, cols);
    if (!e || e->bad) return false;
    // (the list read at the frame's end the same, its cursor settled where the app saw it)
    const int fr = cursor / cols, fc = cursor % cols, tr = target / cols, tc = target % cols;
    if (!seen.ok || seen.hash != group || seen.rows != rows || seen.cols != cols || !seen.settled(game_state.frame) ||
        seen.row != fr || seen.col != fc || !seen.has(tr, tc))
        return false;
    if (std::abs(tr - fr) + std::abs(tc - fc) <= 1) return false;  // (next to it: one press, as before)
    // the entry before the target on the way (the rows first, as the steps go): put there, then one press
    int pr = tr, pc = tc, down = 0, right = 0;
    if (tr != fr) down = tr > fr ? 1 : -1, pr = tr - down;
    else right = tc > fc ? 1 : -1, pc = tc - right;
    const bool row_only = e->variant >= 2 && cols > 1;
    if (row_only && (tc != fc || down == 0)) return false;  // (a row's variable: up and down in one column only)
    if (!seen.has(pr, pc)) return false;
    jump = {};
    jump.state = J_ASKED, jump.hash = group, jump.rows = rows, jump.cols = cols;
    jump.from_row = fr, jump.from_col = fc, jump.pre_row = pr, jump.pre_col = pc, jump.to_row = tr, jump.to_col = tc;
    jump.down = down, jump.right = right, jump.asked = game_state.frame;
    return true;
}

int Mh4gMenuJumpPoll(int* down, int* right) {
    using namespace mh4g::fast_cursor;
    *down = *right = 0;
    std::lock_guard lock(game_state_mutex);
    switch (jump.state) {
    case J_ASKED:
        return JUMP_WAIT;
    case J_WRITTEN:
        *down = jump.down, *right = jump.right;
        jump.state = J_VERIFY, jump.deadline = game_state.frame + VERIFY_FRAMES;
        return JUMP_PRESS;
    case J_FAILED:
        jump.state = J_IDLE;
        return JUMP_FAILED;
    case J_VERIFY:
        return JUMP_IDLE;  // (the press is the app's now)
    default:
        return JUMP_IDLE;
    }
}

bool Mh4gRequestMenuDump(float x, float y, bool any) {
    if (!japanese_controls) return false;
    {
        std::lock_guard lock(game_state_mutex);
        if (!any && game_state.menu != 1 && game_state.front_end != 1) return false;
        mh4g::dump_x = x >= 0 && x < 400 && y >= 0 && y < 240 ? x : NAN;
        mh4g::dump_y = std::isfinite(mh4g::dump_x) ? y : NAN;
        mh4g::dump_ready = false, mh4g::dump_text.clear();
    }
    mh4g::dump_any = any;
    mh4g::dump_asked = true;
    return true;
}

std::uint64_t Mh4gSceneGroups(std::vector<std::uint32_t>* groups) {
    std::vector<u32> g;
    {
        std::lock_guard lock(game_state_mutex);
        g = mh4g::scene_shown;
    }
    std::sort(g.begin(), g.end());
    g.erase(std::unique(g.begin(), g.end()), g.end());
    std::uint64_t h = 1469598103934665603ull;  // (FNV-1a over the sorted set)
    for (u32 v : g)
        for (int i = 0; i < 4; ++i) h = (h ^ ((v >> (8 * i)) & 0xff)) * 1099511628211ull;
    if (groups) *groups = std::move(g);
    return h;
}

bool Mh4gTakeMenuDump(std::string* text) {
    std::lock_guard lock(game_state_mutex);
    if (!mh4g::dump_ready) return false;
    mh4g::dump_ready = false;
    *text = std::move(mh4g::dump_text);
    mh4g::dump_text.clear();
    return true;
}
#endif

#ifndef __ANDROID__
int Mh4gSpecialAttackShown() {
    const int s = mh4g::top_bar_special_shown.load(std::memory_order_relaxed);
    return s == 2 ? 1 : s == 3 ? 2 : 0;
}
#endif

bool Mh4gRosterVisible() {
    return japanese_controls && mh4g::roster_visible.load(std::memory_order_acquire);
}

int TargetCamMonster() {
    return target_cam_now.load(std::memory_order_relaxed);
}

bool LockOnFollowing() {
    const s64 at = lock_followed_at.load(std::memory_order_relaxed);
    return lock_on.load(std::memory_order_relaxed) && at != 0 && SteadyNs() - at < 300'000'000;
}

#ifndef __ANDROID__
int MapLayoutSeen() {
    return map_layout_seen.load(std::memory_order_relaxed);
}
void ClearMapLayout() {
    map_layout_seen.store(-1, std::memory_order_relaxed);
}
#endif

int MissingHookPoints() {
    return missing_hook_points;
}

GameState CurrentGameState() {
    std::lock_guard lock(game_state_mutex);
    return game_state;
}

bool QuickItemsOn() {
    return options.quick_items;
}

void ToggleQuestMap() {
    const bool off = !quest_map_off.load();
    quest_map_off = off;
    LogInfo("touch overlay: {} in quests", off ? "the whole touch screen" : "the map");
}

bool SkipOffered() {
    return skip_offered.load(std::memory_order_relaxed);
}

std::string SkipEndButtons() {
    return PadNames(options.skip_end_buttons);
}

float EndSkipHold() {
    return end_hold_fraction.load(std::memory_order_relaxed);
}

bool EndSkipRequested() {
    return end_requested.load(std::memory_order_relaxed);
}

std::string SkipButton() {
    return PadName(options.skip_button);
}

int SkipHint() {
    return options.skip_hint;
}

const char* HudPartKey(int part) {
    return part >= 0 && part < HUD_PART_COUNT ? HUD_KEYS[part] : "";
}

void OpenHuntBigPanel(int type) {
    open_big_asked = type;
}

void CloseHuntBigPanel() {
    close_big_asked = true;
}

void TapTargetCamera() {
    target_tap_asked = true;
}

void HoldItemBarOpen(bool open) {
    item_open_asked = open;
}

void ShowItemBarNeighbours(int ms) {
    item_open_until = ms > 0 ? SteadyNs() + static_cast<s64>(ms) * 1'000'000 : 0;
}

void PickItemSlot(int slot) {
    item_pick_at = SteadyNs();
    item_pick_asked = slot;
}

std::uint32_t ItemPicked() { return item_pick_done.load(std::memory_order_relaxed); }

void ScrollItemBar(int steps) {
    if (steps == 0) {
        return;
    }
    item_steps_at = SteadyNs();
    // (a few waiting at most: a long swipe while the hunter can't pick an item doesn't run on afterwards)
    const int now = item_steps_asked.load(std::memory_order_relaxed);
    item_steps_asked = std::clamp(now + steps, -4, 4);
}

bool SetOption(const std::string& key, const std::string& value) {
    if (HuntAids::SetOption(key, value)) {  // monsters_on_map, damage_numbers: taken at the next frame
        return true;
    }
    if (WeaponTree::SetOption(key, value)) {  // weapon_tree, weapon_tree_trace
        return true;
    }
    if (key == "lock_on") {  // (the runner's --set, for tests: the app calls SetLockOn)
        SetLockOn(IsOn(value));
        return true;
    }
    if (key == "camera_turn") {  // (tests: "yaw,pitch" in degrees, as the app's drag calls AddCameraTurn)
        char* rest = nullptr;
        const float yaw = std::strtof(value.c_str(), &rest);
        AddCameraTurn(yaw, rest && *rest == ',' ? std::strtof(rest + 1, nullptr) : 0.0f);
        return true;
    }
    if (key == "target_tap") {  // (tests: the app calls TapTargetCamera)
        TapTargetCamera();
        return true;
    }
    if (key == "item_open") {  // (tests: the app calls HoldItemBarOpen)
        HoldItemBarOpen(IsOn(value));
        return true;
    }
    if (key == "item_step") {  // (the runner's --set, for tests: the app calls ScrollItemBar)
        item_test_steps += static_cast<int>(std::strtol(value.c_str(), nullptr, 10));
        return true;
    }
    if (key == "net_sync" || key == "net_sync_slack") {  // (the app's switch, at once)
        Set(options, key, value);
        std::vector<std::string> lines;
        P().InstallNetSync(options.net_sync, options.net_sync_slack, lines);
        for (const std::string& line : lines) LogInfo("{}", line);
        return true;
    }
    if (key == "test_stall") {  // (the runner's --set, for tests: the next frame stalls that many ms)
        test_stall_ms = std::clamp(static_cast<int>(std::strtol(value.c_str(), nullptr, 10)), 0, 60000);
        return true;
    }
    if (Gather::SetOption(key, value)) {  // gather_all, gather_trace (and the tests' gather_test): at the next frame
        return true;
    }
    // the options the hooks read each time they run; the others are applied once at start-up
    static constexpr std::string_view live[] = {
        "fps", "refresh_rate", "steady", "dither", "stereo_3d", "antialiasing", "fov", "render_flags_set", "render_flags_clear",
        "kick",
        "target", "skip", "skip_panel", "skip_hint", "skip_end", "skip_end_hold", "touch_overlay",
        "quest_overlay", "target_overlay",
        "hud_edges", "hud_anchor", "trace_frames", "trace_layout", "trace_panels", "bloom", "motion_blur",
        "depth_of_field", "radial_blur", "haze", "trace_filters", "trace_state", "item_bar", "hud_probe", "hud_size",
        "qol_hold_gather", "qol_flex_cancel", "qol_sharpen_cancel", "qol_rewards_no_limit", "rewards_send_all",
        "supply_box_wait",
        "single_screen", "effects", "quick_items", "bow_aim"};
    if (std::find(std::begin(live), std::end(live), key) == std::end(live) && HudPartIndex(key) < 0) {
        return false;
    }
    Set(options, key, value);
    if ((key == "refresh_rate" || key == "fps") && frames > 0) {
        P().SetRefreshRate(RefreshRate()); // 0: the 3DS's
    }
    if (key == "touch_overlay" || key == "quest_overlay" || key == "target_overlay") {
        // the corner as the options now say, with the quest's map in it if it shows the map
        ApplyQuestOverlay(true);
    }
    return true;
}

void SetLayoutEditing(bool on) {
    if (on != layout_editing) {
        layout_editing = on;
        LogInfo("touch overlay: {}", on ? "the layout editor is up" : "the layout editor is done");
    }
    ApplyQuestOverlay(true);
}

ScreenOverlay ParseOverlay(std::string v) {
    std::transform(v.begin(), v.end(), v.begin(), [](unsigned char c) { return std::tolower(c); });
    using Corner = ScreenOverlay::Corner;
    ScreenOverlay overlay{0.30f, 0.85f, Corner::TopRight};
    std::istringstream words(v);
    std::string corner;
    words >> corner;
    std::replace(corner.begin(), corner.end(), '_', '-');
    const std::pair<const char*, Corner> corners[] = {{"top-left", Corner::TopLeft},
                                                      {"top-right", Corner::TopRight},
                                                      {"bottom-left", Corner::BottomLeft},
                                                      {"bottom-right", Corner::BottomRight}};
    const auto it = std::find_if(std::begin(corners), std::end(corners),
                                 [&](const auto& c) { return corner == c.first; });
    if (it == std::end(corners)) {
        return IsOn(corner) ? overlay : ScreenOverlay{};
    }
    overlay.corner = it->second;
    std::string height, opacity;
    if (words >> height) {
        overlay.height = std::clamp(std::strtof(height.c_str(), nullptr) / 100.0f, 0.05f, 1.0f);
    }
    if (words >> opacity) {
        overlay.opacity = std::clamp(std::strtof(opacity.c_str(), nullptr) / 100.0f, 0.1f, 1.0f);
    }
    return overlay;
}

namespace {

/// The rest of a panel view's option after its first word: "[SIZE] [at X Y]", in %.
PanelView ParsePanelView(std::istringstream& words) {
    PanelView view{true};
    std::string word;
    while (words >> word) {
        if (word == "at") {
            std::string x, y;
            if (words >> x >> y) {
                view.placed = true;
                view.x = std::clamp(std::strtof(x.c_str(), nullptr) / 100.0f, 0.0f, 1.0f);
                view.y = std::clamp(std::strtof(y.c_str(), nullptr) / 100.0f, 0.0f, 1.0f);
            }
            break;
        }
        view.height = std::clamp(std::strtof(word.c_str(), nullptr) / 100.0f, 0.03f, 1.0f);
    }
    return view;
}

/// A fraction as a percentage to 0.1, without a needless ".0".
std::string Percent(float fraction) {
    return fmt::format("{:g}", std::round(fraction * 1000.0f) / 10.0f);
}

std::string FormatPanelView(const char* on, const PanelView& view) {
    if (!view.on) {
        return "off";
    }
    std::string text = on;
    if (view.height > 0) {
        text += " " + Percent(view.height);
    }
    if (view.placed) {
        text += " at " + Percent(view.x) + " " + Percent(view.y);
    }
    return text;
}

std::string LowerCase(std::string v) {
    std::transform(v.begin(), v.end(), v.begin(), [](unsigned char c) { return std::tolower(c); });
    return v;
}

/// The part of the touch screen in `slot` that is `rows` slots tall, in fractions.
void CropToSlots(float& left, float& top, float& right, float& bottom, int slot, int rows) {
    // 0-2 are the left column from the top, 3-5 the right one
    const int column = slot / 3, row = slot % 3;
    const float x0 = static_cast<float>(column * SLOT_WIDTH);
    const float y0 = static_cast<float>(SLOTS_TOP + row * SLOT_HEIGHT);
    left = x0 / kBottomScreenWidth;
    right = (x0 + SLOT_WIDTH) / kBottomScreenWidth;
    top = y0 / kBottomScreenHeight;
    bottom = (y0 + static_cast<float>(rows * SLOT_HEIGHT)) / kBottomScreenHeight;
}

} // namespace

PanelView ParseQuestOverlay(std::string v) {
    std::istringstream words(LowerCase(v));
    std::string what;
    words >> what;
    if (what != "map" && !IsOn(what)) {
        return {};
    }
    return ParsePanelView(words);
}

PanelView ParseTargetOverlay(std::string v) {
    std::istringstream words(LowerCase(v));
    std::string what;
    words >> what;
    if (what != "target" && !IsOn(what)) {
        return {};
    }
    return ParsePanelView(words);
}

std::string FormatQuestOverlay(const PanelView& map) {
    return FormatPanelView("map", map);
}

std::string FormatTargetOverlay(const PanelView& target) {
    return FormatPanelView("on", target);
}

Placement MapPlacement(const ScreenOverlay& touch, const PanelView& map) {
    using Corner = ScreenOverlay::Corner;
    Placement p;
    // at the touch overlay's own scale unless a height is given
    p.height = map.height > 0 ? map.height
                              : touch.height * static_cast<float>(2 * SLOT_HEIGHT) / kBottomScreenHeight;
    if (map.placed) {
        p.x = map.x;
        p.y = map.y;
    } else {
        p.x = touch.corner == Corner::TopLeft || touch.corner == Corner::BottomLeft ? 0.0f : 1.0f;
        p.y = touch.corner == Corner::TopLeft || touch.corner == Corner::TopRight ? 0.0f : 1.0f;
    }
    return p;
}

Placement TargetPlacement(const ScreenOverlay& touch, const PanelView& map, const PanelView& target) {
    Placement p;
    p.height = target.height > 0 ? target.height
                                 : touch.height * static_cast<float>(SLOT_HEIGHT) / kBottomScreenHeight;
    p.height = std::min(p.height, 1.0f);
    if (target.placed) {
        p.x = target.x;
        p.y = target.y;
        return p;
    }
    // right under the map (over it if there is no room), on the same side: positions are in
    // fractions of the window's height, so this holds at any window size
    const Placement m = MapPlacement(touch, map);
    const float map_top = m.y * (1.0f - std::min(m.height, 1.0f));
    const float under = map_top + m.height;
    const float top = under + p.height <= 1.0f ? under : std::max(0.0f, map_top - p.height);
    p.x = m.x;
    p.y = p.height < 1.0f ? std::clamp(top / (1.0f - p.height), 0.0f, 1.0f) : 0.0f;
    return p;
}

ScreenOverlay QuestOverlay(const ScreenOverlay& touch, int map_slot, const PanelView& map,
                                   int target_slot, const PanelView& target) {
    ScreenOverlay overlay = touch;
    // the map takes two slots, one above the other
    CropToSlots(overlay.crop_left, overlay.crop_top, overlay.crop_right, overlay.crop_bottom, map_slot, 2);
    const Placement m = MapPlacement(touch, map);
    overlay.height = m.height;
    overlay.x = m.x;
    overlay.y = m.y;
    overlay.views = {};
    if (target_slot >= 0 && target_slot < static_cast<int>(PANEL_SLOTS) && target.on) {
        auto& view = overlay.views[0];
        CropToSlots(view.crop_left, view.crop_top, view.crop_right, view.crop_bottom, target_slot, 1);
        const Placement t = TargetPlacement(touch, map, target);
        view.height = t.height;
        view.x = t.x;
        view.y = t.y;
    }
    return overlay;
}

bool QuestOverlayChoice::Update(double time, bool panels, int map_slot, bool map_drawn, bool touch_ui,
                                int forced) {
    if (panels || map_drawn) {
        panels_seen = true;
        panels_last = time;
    }
    const bool gone = !panels_seen || time - panels_last >= HOLD;
    const int want = forced != FREE     ? forced
                     : panels           ? map_slot
                     : touch_ui || gone ? -1
                                        : shown; // a short break: keep what is shown
    if (want != next) {
        next = want;
        next_since = time;
    }
    if (want == shown || time - next_since < SETTLE) {
        return false;
    }
    shown = want;
    return true;
}

} // namespace Port::Hooks
