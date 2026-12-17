// One screen: the game's touch-screen menus drawn on the top screen by the game itself (single_screen in mh4u.ini).
#pragma once

#include <cstdint>
#include <string>

struct RCtx;

namespace Port::OneScreen {

/// hooks.cpp's sMhMain::frame, before the game's frame. Returns a line for the log, or "". `wide`: the top screen is
/// rendered wider than the console's 400 pixels (wide_render), so the menus placed on it are cut to those 400.
std::string Frame(RCtx* ctx, bool on, bool wide = false);

/// hooks.cpp's nLayout::objectConstants, after the game's, for every object of a layout pass (`screen` as below): the
/// scissor the object is drawn with, cut to the console's 400 pixels for a group placed on a wider top screen.
void ObjectScissor(RCtx* ctx, std::uint32_t object, std::uint32_t draw, std::uint32_t screen);

/// hooks.cpp's nLayout::objectConstants, after the game wrote the object's constants at `constants` (x, y, z, w, then
/// the colour) for the layout pass of `screen` (0 the top screen, 7 the touch screen).
void ObjectConstants(RCtx* ctx, std::uint32_t object, std::uint32_t draw, std::uint32_t constants,
                     std::uint32_t screen);

/// (1.0.2) Whether `object` is a group this frame's arrangement places on the top screen (its own scale and move).
bool Placed(std::uint32_t object);

// (MH4G) The combining screen's Reset order button where this frame put it on the top screen (400 x 240: x0, y0, x1,
// y1), just over the keys' help at its bottom left; false when it is not placed so (any thread)
bool ResetOrderBox(float box[4]);

// (MH4G) The guild quest info's held quests (ui532) shown, by the last Frame (their groups' flags: on the touch screen
// whether it is drawn or not; any thread)
bool GuildListShown();
// (MH4G) The yes / no box (ui006's buttons bound as Yes and No) up, by the last Frame (any thread)
bool PromptOpen();

/// (1.0.2, the HUD's size: hooks.cpp) After ObjectConstants, a top-screen object that is not placed drawn with a copy of
/// the pass's constants as a placed group is: the top screen's pixels p go to scale * (p - centre) + centre + (tx, ty)
/// (the picture's centre; tx right, ty down). False when nothing was done (placed, nothing to do, or no room left).
bool ScaleObject(RCtx* ctx, std::uint32_t object, std::uint32_t draw, float scale, float tx, float ty);

/// (MH4G, Japanese 1.2: scripts/gear_jpn_touch.c's jpn_menu_projection) Called for every group ObjectConstants moved
/// onto the top screen this frame, with the move it was drawn with (scale, tx, ty as ScaleObject's). Null: none.
using MoveObserver = void (*)(RCtx* ctx, std::uint32_t object, float scale, float tx, float ty);
void SetMoveObserver(MoveObserver observer);

/// (MH4G, Japanese 1.2: scripts/gear_jpn_menu.S's keep_lobby_player_panel) The Gathering Hall's player list
/// (ui500_PL_list), shown in a town, was kept on the touch screen by the last Frame (MH4G's layout only).
bool LobbyRosterKept();

#ifndef __ANDROID__
/// (MH4G, the PC's menu mouse) Whether `object` is a touch-screen group this frame's arrangement sends to the top screen
/// (the game had it on the touch screen: its pixels there are the top screen's 40 to the left, before its move).
bool FromTouchScreen(std::uint32_t object);
#endif

}  // namespace Port::OneScreen
