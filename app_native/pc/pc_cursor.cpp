// MH4G for PC: the mouse pointer drawn in code (pc_cursor.h). Original artwork: a blade's tip with a claw-like tail, a
// warm brown fill with a vertical gradient, an antique-gold edge, a thin dark rim outside it (to be seen on a bright
// picture) and a small highlight. The pixels are made at the start, anti-aliased by 4x4 supersampling.
#include "pc_cursor.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace {

struct P {
    float x, y;
};

// The shape on a 32 x 32 grid, tip at the top left (clockwise on the screen): the left edge straight down, the right
// edge a little bowed, a notch, and the claw's tail.
std::vector<P> shape() {
    std::vector<P> v;
    auto quad = [&v](P a, P c, P b, int n) {  // (a bowed edge from a to b, not including a)
        for (int i = 1; i <= n; ++i) {
            const float t = float(i) / n, u = 1 - t;
            v.push_back({u * u * a.x + 2 * u * t * c.x + t * t * b.x, u * u * a.y + 2 * u * t * c.y + t * t * b.y});
        }
    };
    v.push_back({3.0f, 2.5f});                         // the tip
    quad({3.0f, 2.5f}, {15.5f, 8.0f}, {21.5f, 21.0f}, 8);  // the blade's back, bowed out
    v.push_back({14.4f, 20.2f});                       // the notch
    quad({14.4f, 20.2f}, {17.5f, 24.0f}, {19.0f, 29.5f}, 5);  // the tail's back, curving down
    quad({19.0f, 29.5f}, {14.0f, 28.0f}, {10.5f, 23.5f}, 5);  // the claw's point, turning back
    quad({10.5f, 23.5f}, {7.5f, 26.5f}, {4.0f, 28.0f}, 4);   // under the tail, to the heel
    quad({4.0f, 28.0f}, {3.0f, 16.0f}, {3.0f, 2.5f}, 8);     // the front edge, back up to the tip
    v.pop_back();
    return v;
}

struct Hit {
    float dist;  // signed: negative inside
    float nx, ny;  // the nearest edge's outward normal
};

Hit probe(const std::vector<P>& poly, float x, float y) {
    float best = 1e9f, bnx = 0, bny = 0;
    bool inside = false;
    const size_t n = poly.size();
    for (size_t i = 0, j = n - 1; i < n; j = i++) {
        const P a = poly[j], b = poly[i];
        if (((a.y > y) != (b.y > y)) && (x < (b.x - a.x) * (y - a.y) / (b.y - a.y) + a.x)) inside = !inside;
        const float ex = b.x - a.x, ey = b.y - a.y, l2 = ex * ex + ey * ey;
        float t = l2 > 0 ? ((x - a.x) * ex + (y - a.y) * ey) / l2 : 0;
        t = std::clamp(t, 0.0f, 1.0f);
        const float dx = x - (a.x + t * ex), dy = y - (a.y + t * ey), d = std::sqrt(dx * dx + dy * dy);
        if (d < best) {
            best = d;
            const float l = std::sqrt(l2);
            bnx = l > 0 ? ey / l : 0, bny = l > 0 ? -ex / l : 0;  // (clockwise on the screen: the outside is to the right of the walk's... checked below)
        }
    }
    return {inside ? -best : best, bnx, bny};
}

struct C {
    float r, g, b, a;
};
C mix(C a, C b, float t) { return {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t, a.a + (b.a - a.a) * t}; }
C rgb(int r, int g, int b) { return {float(r), float(g), float(b), 1.0f}; }

}  // namespace

void pc_cursor_draw(int size, bool pressed, uint8_t* rgba, int* hotspot_x, int* hotspot_y) {
    static const std::vector<P> poly = shape();
    // (the walk is clockwise on the screen: the outward normal is (ey, -ex) flipped if the area says so)
    static const float sign = [] {
        float area = 0;
        for (size_t i = 0, j = poly.size() - 1; i < poly.size(); j = i++) area += poly[j].x * poly[i].y - poly[i].x * poly[j].y;
        return area > 0 ? -1.0f : 1.0f;
    }();
    const float k = float(size) / 32.0f;  // pixels per grid unit
    const float gold_w = std::clamp(1.5f * k, 1.0f, 3.0f) / k;  // (grid units: 1 to 3 pixels)
    const float rim_w = std::clamp(1.0f * k, 1.0f, 2.0f) / k;
    const C top = pressed ? rgb(0x5c, 0x35, 0x1c) : rgb(0x84, 0x52, 0x2c);
    const C bottom = pressed ? rgb(0x26, 0x14, 0x0a) : rgb(0x3b, 0x21, 0x12);
    const C gold = pressed ? rgb(0xff, 0xd9, 0x6a) : rgb(0xc8, 0xa2, 0x4a);
    const C gold_dark = pressed ? rgb(0xd9, 0xa8, 0x2e) : rgb(0x9a, 0x77, 0x2e);
    const C rim = rgb(0x12, 0x0a, 0x06);
    const C light = rgb(0xff, 0xe9, 0xb0);
    constexpr int N = 4;
    for (int py = 0; py < size; ++py) {
        for (int px = 0; px < size; ++px) {
            float ar = 0, ag = 0, ab = 0, aa = 0;
            for (int sy = 0; sy < N; ++sy) {
                for (int sx = 0; sx < N; ++sx) {
                    const float x = (px + (sx + 0.5f) / N) / k, y = (py + (sy + 0.5f) / N) / k;
                    const Hit h = probe(poly, x, y);
                    if (h.dist > rim_w) continue;
                    C c;
                    float cov = 1.0f;
                    if (h.dist > 0) {  // the dark rim outside, fading at its outer edge
                        c = rim, cov = 0.85f * (1.0f - 0.5f * h.dist / rim_w);
                    } else if (h.dist > -gold_w) {  // the gold edge, lighter on the upper left
                        const float up = (-h.nx * sign - h.ny * sign) * 0.7071f;
                        c = mix(gold_dark, gold, std::clamp(0.5f + up * 0.7f, 0.0f, 1.0f));
                    } else {
                        c = mix(top, bottom, std::clamp(y / 30.0f, 0.0f, 1.0f));
                        // a thin highlight just inside the gold, on the edges that face the upper left
                        const float up = (-h.nx * sign - h.ny * sign) * 0.7071f;
                        if (h.dist > -(gold_w + 0.9f) && up > 0.55f && y < 22.0f)
                            c = mix(c, light, 0.38f * std::clamp((up - 0.55f) / 0.3f, 0.0f, 1.0f));
                    }
                    ar += c.r * cov, ag += c.g * cov, ab += c.b * cov, aa += cov;
                }
            }
            uint8_t* o = rgba + (size_t(py) * size + px) * 4;
            if (aa <= 0) {
                o[0] = o[1] = o[2] = o[3] = 0;
                continue;
            }
            o[0] = uint8_t(std::lround(ar / aa)), o[1] = uint8_t(std::lround(ag / aa)), o[2] = uint8_t(std::lround(ab / aa));
            o[3] = uint8_t(std::lround(255.0f * aa / (N * N)));
        }
    }
    if (hotspot_x) *hotspot_x = int(std::lround(3.0f * k - 0.5f));
    if (hotspot_y) *hotspot_y = int(std::lround(2.5f * k - 0.5f));
}

#ifndef PC_CURSOR_HOST_TEST
#include "app_settings.h"

#include <string>

namespace {
SDL_Window* g_window = nullptr;
SDL_Cursor* g_free = nullptr;     // the hunter's pointer
SDL_Cursor* g_pressed = nullptr;  // (a button held)
int g_size = 0;
bool g_hunter = false;
bool g_down = false;  // (a button held, on the game's windows)
int g_buttons = 0;

int WantedSize() {
    float scale = g_window != nullptr ? SDL_GetWindowDisplayScale(g_window) : 1.0f;
    if (!(scale >= 1.0f)) scale = 1.0f;
    if (scale > 4.0f) scale = 4.0f;
    return std::clamp(int(std::lround(32.0f * scale / 8.0f)) * 8, 32, 128);  // (32 at 100%, 48 at 150%, 64 at 200%)
}

SDL_Cursor* Make(int size, bool pressed) {
    std::vector<uint8_t> px(size_t(size) * size * 4);
    int hx = 0, hy = 0;
    pc_cursor_draw(size, pressed, px.data(), &hx, &hy);
    SDL_Surface* s = SDL_CreateSurfaceFrom(size, size, SDL_PIXELFORMAT_RGBA32, px.data(), size * 4);
    if (s == nullptr) return nullptr;
    SDL_Cursor* c = SDL_CreateColorCursor(s, hx, hy);
    SDL_DestroySurface(s);
    return c;
}

void Drop() {
    SDL_SetCursor(nullptr);  // (back to the system's default before the cursors go)
    if (g_free != nullptr) SDL_DestroyCursor(g_free);
    if (g_pressed != nullptr) SDL_DestroyCursor(g_pressed);
    g_free = g_pressed = nullptr;
    g_size = 0;
}

void Apply() {
    if (!g_hunter || g_free == nullptr) {
        SDL_SetCursor(nullptr);
        return;
    }
    SDL_SetCursor(g_down && g_pressed != nullptr ? g_pressed : g_free);
}
}  // namespace

void pc_cursor_init(SDL_Window* window) {
    g_window = window;
    pc_cursor_update();
}

void pc_cursor_update() {
    const bool hunter = SDL_strcasecmp(app_setting("Mouse", "CursorStyle", "hunter").c_str(), "system") != 0;
    const int size = hunter ? WantedSize() : 0;
    if (hunter == g_hunter && size == g_size) return;
    Drop();
    g_hunter = hunter;
    if (hunter) {
        g_free = Make(size, false);
        g_pressed = Make(size, true);
        g_size = size;
        if (g_free == nullptr) g_hunter = false;  // (the system's own then)
    }
    Apply();
}

void pc_cursor_event(const SDL_Event& e) {
    if (e.type == SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED || e.type == SDL_EVENT_WINDOW_DISPLAY_CHANGED) {
        pc_cursor_update();
        return;
    }
    if (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN || e.type == SDL_EVENT_MOUSE_BUTTON_UP) {
        if (e.button.which == SDL_TOUCH_MOUSEID) return;
        const int bit = 1 << (e.button.button & 15);
        g_buttons = e.type == SDL_EVENT_MOUSE_BUTTON_DOWN ? (g_buttons | bit) : (g_buttons & ~bit);
        g_down = g_buttons != 0;
        Apply();
    } else if (e.type == SDL_EVENT_WINDOW_FOCUS_LOST) {
        g_buttons = 0, g_down = false;
        Apply();
    }
}

void pc_cursor_shutdown() {
    Drop();
    g_hunter = false;
    g_window = nullptr;
}
#endif
