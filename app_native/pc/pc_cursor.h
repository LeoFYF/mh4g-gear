// MH4G for PC: the mouse pointer's own look, drawn in code (pc_cursor.cpp): a blade's tip in dark leather and antique gold,
// in two forms (free, and a button held), as big as the display's scale asks. [Mouse] CursorStyle = hunter (default) or system.
#pragma once
#include <SDL3/SDL.h>
#include <cstdint>

// The pointer's form, size x size RGBA8 bytes (R, G, B, A in memory order, straight alpha), tip at (hotspot, hotspot)
void pc_cursor_draw(int size, bool pressed, uint8_t* rgba, int* hotspot_x, int* hotspot_y);

// After the game's window is made (and again after the setting changes: pc_cursor_update)
void pc_cursor_init(SDL_Window* window);
// Every event: a button down or up swaps the form; a change of the display's scale remakes the cursors (true: not used)
void pc_cursor_event(const SDL_Event& e);
// Once a frame: follows [Mouse] CursorStyle and the display's scale
void pc_cursor_update();
void pc_cursor_shutdown();
