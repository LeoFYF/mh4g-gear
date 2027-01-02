/* Android screen placement in the stock touch/HUD editor. */
typedef unsigned int u32;
typedef unsigned char u8;
typedef unsigned long long u64;

typedef struct { float x, y, w, h; } Rect;
typedef struct { float x, y; } Point;
typedef struct { Rect top, bottom; u8 shown, opacity; } Layout;
typedef struct { int mode, before, corner; float size; u8 opacity; } DisplayOptions;
typedef struct { Rect top, bottom; u8 shown; } UiScreens;
typedef struct { float x, y, size; } Placement;
typedef struct {
    u32 type, reserved;
    u64 timestamp, touch_id, finger_id;
    float x, y;
} TouchEvent;
typedef struct {
    Placement saved[5], draft[5];
    Rect shown[2], start_rect;
    float w, h, start_x, start_y;
    u64 finger;
    int loaded, editing, mode, grabbed, resizing;
} Editor;

_Static_assert(sizeof(Layout) == 36 && sizeof(DisplayOptions) == 20, "Gear display ABI");
_Static_assert(sizeof(Editor) <= 0x100, "Gear screen editor state reservation");
extern Editor mh4g_screen_state;
extern float stock_cut_left, stock_cut_right;
extern Placement stock_editor_panel;
extern u8 gear_one_screen;
extern Layout stock_compute_layout(int, int, u32, u32, u32, u32, _Bool, const DisplayOptions *);
extern _Bool stock_touch_editing(void);
extern u64 gear_ticks_ns(void);
extern u64 stock_hud_moved_ns;
extern void stock_touch_frame(int, int, const UiScreens *, _Bool, void *);
extern int stock_setting_int(const char *, const char *, int);
extern void stock_setting_set_int(const char *, const char *, int);
extern _Bool stock_settings_save(void *);
extern void *imgui_foreground(void *);
extern void *imgui_current_font(void);
extern float stock_font_size(void);
extern void stock_rect_fill(void *, const Point *, const Point *, u32, float, int);
extern void stock_menu_draw(void *, void *, float, const Point *, u32, const char *, void *, float, void *);

static const char keys[5][3][21] = {
    {"DualTopX", "DualTopY", "DualTopHeight"},
    {"DualBottomX", "DualBottomY", "DualBottomHeight"},
    {"OverlayX", "OverlayY", "OverlayHeight"},
    {"StackedTopX", "StackedTopY", "StackedTopHeight"},
    {"StackedBottomX", "StackedBottomY", "StackedBottomHeight"}
};
enum { POSITION_UNITS = 1000000 };

static float lo(float a, float b) { return a < b ? a : b; }
static float hi(float a, float b) { return a > b ? a : b; }
static float clamp(float x, float a, float b) { return hi(a, lo(b, x)); }
static int dual_mode(int mode) { return mode == 1 || mode == 2; }
static int slot_for(int mode, int screen) { return mode == 1 ? 3 + screen : mode == 2 ? screen : 2; }
static int inside(Rect r, float x, float y) {
    return x >= r.x && y >= r.y && x <= r.x + r.w && y <= r.y + r.h;
}
static int overlap(Rect a, Rect b) {
    return a.x < b.x + b.w - .5f && b.x < a.x + a.w - .5f &&
           a.y < b.y + b.h - .5f && b.y < a.y + a.h - .5f;
}

static Placement normal(Rect r, float w, float h) {
    Placement p = {(r.x + r.w * .5f) / w, (r.y + r.h * .5f) / h, r.h / h};
    return p;
}

static Rect placed(Placement p, Rect fallback, float w, float h) {
    if (!(p.size > 0) || fallback.w <= 0 || fallback.h <= 0) return fallback;
    const float aspect = fallback.w / fallback.h;
    const float room = w - stock_cut_left - stock_cut_right;
    if (room <= 0) return fallback;
    const float rh = lo(clamp(p.size, .10f, 1.f) * h, room / aspect), rw = rh * aspect;
    Rect r = {clamp(p.x * w - rw * .5f, stock_cut_left, w - stock_cut_right - rw),
              clamp(p.y * h - rh * .5f, 0, h - rh), rw, rh};
    return r;
}

static void start_frame(Editor *s) {
    if (!s->loaded) {
        for (int i = 0; i < 5; ++i)
            s->saved[i] = (Placement){
                stock_setting_int("Display", keys[i][0], POSITION_UNITS / 2) / (float)POSITION_UNITS,
                stock_setting_int("Display", keys[i][1], POSITION_UNITS / 2) / (float)POSITION_UNITS,
                stock_setting_int("Display", keys[i][2], 0) / (float)POSITION_UNITS
            };
        s->loaded = 1;
    }
    const int editing = stock_touch_editing();
    if (editing && !s->editing) {
        for (int i = 0; i < 5; ++i) s->draft[i] = s->saved[i];
        // Let the stock editor draw a few frames, including a previously hidden touch screen.
        stock_hud_moved_ns = gear_ticks_ns();
    }
    if (!editing) s->grabbed = 0;
    s->editing = editing;
}

Layout mh4g_compute_layout(int w, int h, u32 tw, u32 th, u32 bw, u32 bh, _Bool shown,
                           const DisplayOptions *config) {
    Editor *s = &mh4g_screen_state;
    start_frame(s);
    DisplayOptions options = *config;
    if (options.mode == 0 && !gear_one_screen) options.mode = 2;
    const int dual = dual_mode(options.mode);
    const _Bool edit_overlay = options.mode == 0 && s->editing && gear_one_screen;
    Layout l = stock_compute_layout(w, h, tw, th, bw, bh, dual || edit_overlay || shown, &options);
    if (s->w != w || s->h != h) s->grabbed = 0;
    s->w = w;
    s->h = h;
    s->mode = options.mode;
    if (w > 0 && h > 0) {
        const Placement *p = s->editing ? s->draft : s->saved;
        if (dual) {
            if (options.mode == 2) l.bottom.y = h - l.bottom.h;
            Rect top = placed(p[slot_for(options.mode, 0)], l.top, w, h);
            Rect bottom = placed(p[slot_for(options.mode, 1)], l.bottom, w, h);
            if (!overlap(top, bottom)) l.top = top, l.bottom = bottom;
        } else if (options.mode == 0 && l.shown) {
            l.bottom = placed(p[2], l.bottom, w, h);
        }
    }
    s->shown[0] = l.top;
    s->shown[1] = l.shown ? l.bottom : (Rect){0};
    return l;
}

static Rect handle(Rect r, float size, int resize, Rect panel) {
    const float right = r.x + r.w - size;
    Rect box = {resize ? right : r.x, resize ? r.y + r.h - size : r.y, size, size};
    if (overlap(box, panel)) box.x = resize ? r.x : right;
    if (overlap(box, panel)) box.w = 0;
    return box;
}

static float grip_size(Rect r, float h) {
    return lo(clamp(h * .042f, 26, 62), lo(r.w, r.h) / 3);
}

static Rect panel_rect(float w, float h) {
    // The same geometry as touch.cpp's editor_panel, which keeps priority over grips.
    const Placement p = stock_editor_panel;
    const float k = clamp(p.size, .6f, 1);
    const float pw = clamp(w - 1.04f * h, lo(w * .9f, 1.1f * h), lo(w * .9f, 1.8f * h)) * k;
    const float ph = .28f * h * k;
    const float x = p.x < 0 ? (w - pw) * .5f : p.x * w - pw * .5f;
    const float y = p.y < 0 ? (h - ph) * .4f : p.y * h - ph * .5f;
    return (Rect){clamp(x, 0, w - pw), clamp(y, 0, h - ph), pw, ph};
}

extern u64 gear_grid_marks(void);
static void draw_grid_marks(Rect top,u64 bits){
    if(!(bits&(1ull<<49))||top.w<=0||top.h<=0)return;
    void *draw=imgui_foreground(0);
    if(!draw)return;
    const float scale=top.h/240.f;
    for(int i=0;i<6;i++){
        int cell=(int)((bits>>(8*i))&255)-1;
        if(cell<0||cell>=100)continue;
        float x=top.x+top.w/2+(24.8f+19*(cell%10))*scale;
        float y=top.y+(51.4f+18*(cell/10))*scale;
        Point a={x-4*scale,y-4*scale},b={x+4*scale,y+4*scale};
        stock_rect_fill(draw,&a,&b,0xff101e00u,scale,0);
        a=(Point){x-3*scale,y-3*scale};b=(Point){x+3*scale,y-1.3f*scale};
        stock_rect_fill(draw,&a,&b,0xff7fff59u,0,0);
        a=(Point){x-scale,y-2*scale};b=(Point){x+scale,y+3*scale};
        stock_rect_fill(draw,&a,&b,0xff7fff59u,0,0);
    }
}

#ifdef GEAR_LOAD74
#include "dial_host.inc"
#endif
void mh4g_touch_frame(int w, int h, const UiScreens *screens, _Bool controller, void *input) {
    stock_touch_frame(w, h, screens, controller, input);
#ifdef GEAR_LOAD74
    Dial92 *d = dial92();
    if (d && screens && w>0 && h>0 && READ92(d->enabled)) {
        Rect t = screens->top;
        SET92(d->top[0],(int)(t.x * 1000000.f / w));
        SET92(d->top[1],(int)(t.y * 1000000.f / h));
        SET92(d->top[2],(int)(t.w * 1000000.f / w));
        SET92(d->top[3],(int)(t.h * 1000000.f / h));
    }
    dial92_frame(input,mh4g_screen_state.editing);
#endif
    Editor *s = &mh4g_screen_state;
    if (!s->editing && screens) draw_grid_marks(screens->top,gear_grid_marks());
    if (!s->editing || s->mode == 3) return;
    void *draw = imgui_foreground(0), *font = imgui_current_font();
    const Rect panel = panel_rect(w, h);
    for (int screen = dual_mode(s->mode) ? 0 : 1; screen < 2; ++screen) {
        Rect r = s->shown[screen];
        const float size = grip_size(r, h);
        if (size < 6) continue;
        for (int resize = 0; resize < 2; ++resize) {
            const Rect box = handle(r, size, resize, panel);
            if (box.w == 0) continue;
            Point a = {box.x, box.y}, b = {box.x + box.w, box.y + box.h};
            Point at = {box.x + size * .24f, box.y + size * .15f};
            stock_rect_fill(draw, &a, &b, 0xf04a351au, 5, 0);
            stock_menu_draw(draw, font, lo(stock_font_size(), size * .66f), &at, 0xfff5dda6u,
                            resize ? "+" : "↔", 0, 0, 0);
        }
    }
}

_Bool mh4g_screen_touch(const TouchEvent *event) {
    Editor *s = &mh4g_screen_state;
    if (!s->editing || s->w <= 0 || s->h <= 0 || s->mode == 3) return 0;
    if (event->type < 0x700 || event->type > 0x703) return 0;
    const float x = event->x * s->w, y = event->y * s->h;
    if (s->grabbed) {
        if (s->finger != event->finger_id) return 0;
        const int screen = s->grabbed - 1, slot = slot_for(s->mode, screen);
        if (event->type == 0x702) {
            Rect r = s->start_rect;
            const float dx = x - s->start_x, dy = y - s->start_y;
            if (s->resizing) {
                const float scale = clamp(1 + (dx * r.w + dy * r.h) / (r.w * r.w + r.h * r.h), .2f, 3.f);
                r.w *= scale;
                r.h *= scale;
            } else {
                r.x += dx;
                r.y += dy;
            }
            const Placement p = normal(r, s->w, s->h);
            r = placed(p, s->start_rect, s->w, s->h);
            if (!dual_mode(s->mode) || !overlap(r, s->shown[1 - screen]))
                s->draft[slot] = normal(r, s->w, s->h);
        } else if (event->type == 0x701 || event->type == 0x703) {
            if (event->type == 0x703) s->draft[slot] = normal(s->start_rect, s->w, s->h);
            s->grabbed = 0;
        }
        return 1;
    }
    if (event->type != 0x700) return 0;
    const Rect panel = panel_rect(s->w, s->h);
    for (int screen = 1; screen >= (dual_mode(s->mode) ? 0 : 1); --screen) {
        const Rect r = s->shown[screen];
        const float size = grip_size(r, s->h);
        if (size < 6) continue;
        for (int resize = 0; resize < 2; ++resize) {
            const Rect box = handle(r, size, resize, panel);
            if (box.w == 0 || !inside(box, x, y)) continue;
            s->finger = event->finger_id;
            s->grabbed = screen + 1;
            s->resizing = resize;
            s->start_x = x;
            s->start_y = y;
            s->start_rect = r;
            return 1;
        }
    }
    return 0;
}

void mh4g_finish_screen_edit(int keep) {
    Editor *s = &mh4g_screen_state;
    int changed = 0;
    if (keep && s->editing) for (int i = 0; i < 5; ++i) {
        const Placement a = s->draft[i], b = s->saved[i];
        if (a.x == b.x && a.y == b.y && a.size == b.size) continue;
        stock_setting_set_int("Display", keys[i][0], (int)(a.x * POSITION_UNITS + .5f));
        stock_setting_set_int("Display", keys[i][1], (int)(a.y * POSITION_UNITS + .5f));
        stock_setting_set_int("Display", keys[i][2], (int)(a.size * POSITION_UNITS + .5f));
        s->saved[i] = a;
        changed = 1;
    }
    if (changed) stock_settings_save(0);
    s->grabbed = 0;
    s->editing = 0;
}
