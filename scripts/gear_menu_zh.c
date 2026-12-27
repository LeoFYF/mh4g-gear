/* AI水印：AI_GEN_WATERMARK::GNL#GPT6#cdo_mkt#20261203#FIX#翻译带显式长度的设置文本 */
/* AI水印：AI_GEN_WATERMARK::GNL#GPT6#cdo_mkt#20261203#FIX#绘制单屏版本号并翻译布局编辑器动态标签 */
/* Position-independent labels and font for the official Android host. */
typedef unsigned int u32;
typedef unsigned char u8;
const char mh4g_startup_author[] = "日版MH4G适配-花露水企鹅";
const char mh4g_startup_source[] = "https://github.com/LeoFYF/mh4g-gear";
const char mh4g_startup_upstream_author[] = "原作者 - khorne-hub";
const char mh4g_startup_upstream_source[] = "https://github.com/khorne-hub/4u-native";
const char mh4g_startup_empty[] = "";
const char mh4g_controls_page[] = "controls";
const char gear_hide_settings_env[] = "MH4G_HIDE_SETTINGS";
typedef struct {
    u32 hash, original, translated;
} Row;
extern const Row gear_zh_rows[];
extern const u32 gear_zh_count;
extern const u8 gear_zh_pool[], gear_zh_font[], gear_zh_font_end[];
extern const u8 mh4g_version_ui;
/* The pinned ARM64 host's ImFontConfig layout, as used by AddFontFromFileTTF. */
typedef struct {
    char name[40];
    const void *data;
    int data_size;
    u8 atlas_owns_data;
    u8 options[7];
    float size;
    const void *ranges;
    unsigned long tail[10];
} MenuFontConfig;
_Static_assert(sizeof(MenuFontConfig) == 0x98, "unexpected font config size");
extern void imgui_font_config(MenuFontConfig *);
extern void *imgui_add_font(void *, const MenuFontConfig *);

static const char *find_label(const u8 *text, const u8 *end, u32 hash) {
    u32 first = 0, last = gear_zh_count;
    while (first < last) {
        const u32 mid = first + (last - first) / 2;
        if (gear_zh_rows[mid].hash < hash) first = mid + 1;
        else last = mid;
    }
    for (; first < gear_zh_count && gear_zh_rows[first].hash == hash; ++first) {
        const Row *row = gear_zh_rows + first;
        const u8 *original = gear_zh_pool + row->original;
        const u8 *p = text;
        while (p < end && *p == *original) ++p, ++original;
        if (p == end && !*original) return (const char *)gear_zh_pool + row->translated;
    }
    return 0;
}

static const char *span_label(const char *text, const char *limit, _Bool hide_id) {
    if (!text) return text;
    const u8 *start = (const u8 *)text, *p = start, *trimmed_end = start;
    const u8 *end = (const u8 *)limit;
    u32 hash = 2166136261u, trimmed_hash = hash;
    for (; (!end || p < end) && *p; ++p) {
        if (hide_id && *p == '#' && (!end || p + 1 < end) && p[1] == '#') break;
        hash = (hash ^ *p) * 16777619u;
        if (*p != ' ') {
            trimmed_end = p + 1;
            trimmed_hash = hash;
        }
    }
    const char *label = find_label(start, p, hash);
    if (!label && trimmed_end != p) label = find_label(start, trimmed_end, trimmed_hash);
    return label ? label : text;
}

const char *mh4g_translate_label(const char *text) {
    return span_label(text, 0, 0);
}

extern int phone_spanish_cache;

void *mh4g_menu_font(void *atlas, const char *path, float size, const MenuFontConfig *config, const void *ranges) {
    MenuFontConfig local;
    phone_spanish_cache = 0;  // Auto is Simplified Chinese. The explicit Spanish option still applies.
    (void)path;
    if (config) {
        volatile u8 *destination = (volatile u8 *)&local;
        const u8 *source = (const u8 *)config;
        for (unsigned long i = 0; i < sizeof(local); ++i) destination[i] = source[i];
    } else {
        imgui_font_config(&local);
    }
    // The mapped data remains available for the lifetime of the font atlas.
    local.data = gear_zh_font;
    local.data_size = (int)(gear_zh_font_end - gear_zh_font);
    local.atlas_owns_data = 0;
    if (size > 0.0f) local.size = size;
    if (ranges) local.ranges = ranges;
    return imgui_add_font(atlas, &local);
}

typedef struct { float x, y; } MenuSize;
extern int menu_language;
extern MenuSize stock_menu_measure(const char *, const char *, _Bool, float);
extern MenuSize stock_font_measure(void *, float, float, float, const char *, const char *, const char **);
extern void stock_menu_draw(void *, void *, float, const void *, u32, const char *, const char *, float, const void *);

const char *mh4g_local_menu_text(const char *text) {
    return menu_language == 0 ? mh4g_translate_label(text) : text;
}

static _Bool same_text(const char *left, const char *right) {
    while (*left && *left == *right) ++left, ++right;
    return *left == *right;
}

void mh4g_touch_format_args(const char **args) {
    if (menu_language != 0) return;
    const char *format = args[0];
    if (same_text(format, "%s%s%s") || same_text(format, "%s%s%s  %d%%")) {
        args[1] = mh4g_translate_label(args[1]);
        args[3] = mh4g_translate_label(args[3]);
    } else if (same_text(format, "Picture for: %s") || same_text(format, "%s %d%%")) {
        args[1] = mh4g_translate_label(args[1]);
    }
    args[0] = mh4g_translate_label(format);
}

typedef struct { float x, y, w, h; } ScreenRect;
extern u8 gear_one_screen, jpn_title_visible;
extern void jpn_frame_state(void *);
extern void stock_hunt_numbers(const ScreenRect *);
extern void *imgui_foreground(void);
extern void *imgui_current_font(void);

static _Bool guest_heap(u32 p) {
    return (p & 0xf8000003u) == 0x08000000u;
}

static u32 guest_word(const u8 *mem, u32 p) {
    return *(const u32 *)(mem + p);
}

static _Bool title_screen_shown(const u8 *mem) {
    const u32 layout = guest_word(mem, 0x01037ea0);
    const u32 main = guest_heap(layout) ? guest_word(mem, layout + 0x100) : 0;
    const u32 list = guest_heap(main) ? guest_word(mem, main + 0x154) : 0;
    const u32 count = guest_heap(main) ? guest_word(mem, main + 0x160) : 0;
    if (!guest_heap(list) || count > 0x2000) return 0;
    for (u32 i = 0; i < count; ++i) {
        const u32 group = guest_word(mem, list + i * 4);
        if (!guest_heap(group) || !(guest_word(mem, group + 0x44) & 0x400)) continue;
        const u32 hash = guest_word(mem, group);
        if (hash == 0x5ecda63d || hash == 0x654a24ee) return 1; /* ui805_u_title, ui803_top_menu */
    }
    return 0;
}

void mh4g_update_title_frame(void *ctx) {
    const u8 *mem = *(const u8 **)((u8 *)ctx + 0xf8);
    __atomic_store_n(&jpn_title_visible, gear_one_screen && title_screen_shown(mem), __ATOMIC_RELEASE);
    jpn_frame_state(ctx);
}

void mh4g_draw_title_version(const ScreenRect *top) {
    stock_hunt_numbers(top);
    if (!gear_one_screen || !__atomic_load_n(&jpn_title_visible, __ATOMIC_ACQUIRE) ||
        top->w <= 0.0f || top->h <= 0.0f)
        return;
    const char version[] = "ver 1.2";
    void *font = imgui_current_font();
    void *draw = imgui_foreground();
    const float size = top->h * 0.045f;
    const MenuSize text = stock_font_measure(font, size, 3.402823466e38f, 0, version, 0, 0);
    const float x = top->x + top->w * 0.94f - text.x;
    const float y = top->y + top->h * 0.12f;
    const float offset = size * 0.075f;
    const MenuSize shadow = {x + offset, y + offset};
    const MenuSize position = {x, y};
    stock_menu_draw(draw, font, size, &shadow, 0xe8000000u, version, 0, 0, 0);
    stock_menu_draw(draw, font, size, &position, 0xfff7f3eau, version, 0, 0, 0);
}

static const char *local_span(const char *text, const char **end, _Bool hide_id) {
    if (menu_language != 0) return text;
    const char *label = span_label(text, *end, hide_id);
    if (label != text) *end = 0;
    return label;
}

MenuSize mh4g_menu_measure(const char *text, const char *end, _Bool hide_id, float wrap) {
    text = local_span(text, &end, hide_id);
    return stock_menu_measure(text, end, hide_id, wrap);
}

MenuSize mh4g_font_measure(void *font, float size, float max_width, float wrap, const char *text,
                          const char *end, const char **remaining) {
    if (!remaining) text = local_span(text, &end, 0);
    return stock_font_measure(font, size, max_width, wrap, text, end, remaining);
}

void mh4g_menu_draw(void *draw, void *font, float size, const void *position, u32 color, const char *text,
                    const char *end, float wrap, const void *clip) {
    text = local_span(text, &end, 0);
    stock_menu_draw(draw, font, size, position, color, text, end, wrap, clip);
}

const char mh4g_verify_region_en[] = "MH4G (Japan)";
const char mh4g_verify_region_es[] = "MH4G (Jap\u00f3n)";
const char mh4g_verify_update_en[] = "MH4G 1.2 Chinese update";
const char mh4g_verify_update_es[] = "actualizaci\u00f3n china 1.2 de MH4G";

const char mh4g_verify_region_zh[] = "日版 MH4G";
const char mh4g_verify_update_zh[] = "MH4G 1.2 汉化补丁";

/* The official fmt calls use 16-byte argument slots. Only MH4G's archives
 * are redirected. Shared extdata and other titles keep the stock paths. */
typedef union {
    struct { const char *text; unsigned long length; } string;
    u32 word;
} PathArg;
extern const char *stock_getenv(const char *);

_Bool mh4g_save_path_arg(const PathArg *args, unsigned int kind, PathArg *out) {
    const char *name;
    if (kind < 2) {
        if (args[1].word != 0x00040000 || args[2].word != 0x0011d700) return 0;
        name = kind == 0 ? "MH4G_MAIN_SAVE" : "MH4G_MAIN_SAVE_META";
    } else {
        if (kind == 2 ? (args[1].word != 0 || args[2].word != 0x11d7) : args[3].word != 0x11d7)
            return 0;
        name = "MH4G_EXTRA_SAVE";
    }
    const char *path = stock_getenv(name);
    if (!path || *path != '/') return 0;
    const char *end = path;
    while (*end) ++end;
    out->string.text = path;
    out->string.length = (unsigned long)(end - path);
    return 1;
}

/* Stock row strings use the pinned libc++ short/long-string representation. */
typedef union {
    struct { u8 size; char text[23]; } small;
    struct { unsigned long capacity, size; const char *text; } large;
} GearString;
typedef struct { GearString id, title; } GearRow;
typedef struct { float red, green, blue, alpha; } MenuColor;
_Static_assert(sizeof(GearString) == 24, "Gear row string ABI");
extern MenuSize stock_cursor_pos(void);
extern void stock_cursor_set(const MenuSize *);
extern float stock_font_size(void);
extern _Bool stock_button(const char *, const MenuSize *);
extern void stock_push_color(int, const MenuColor *);
extern void stock_pop_colors(int);
extern int stock_setenv(const char *, const char *, int);
extern void stock_activity(const char *);
extern void stock_pop_clip(void *);
extern void stock_rect_fill(void *, const MenuSize *, const MenuSize *, u32, float, int);
typedef struct { MenuSize at, size; u8 shown; } SideOverlay;
extern SideOverlay mh4g_cheat_overlay;

static const char *row_string(const GearString *s) {
    return (s->small.size & 1) ? s->large.text : s->small.text;
}

extern unsigned long stock_cheat_load(void *engine);
extern struct { char *begin, *end, *capacity; } stock_cheat_draft;

void mh4g_reload_cheat_file(void *engine) {
    // The engine owns its filename as the first field. Keep the shared owner alive in the original caller.
    const char *path = row_string(engine);
    if (!*path) return;
    const char *published = stock_getenv("MH4G_CHEAT_FILE");
    if (!published || !same_text(published, path)) stock_setenv("MH4G_CHEAT_FILE", path, 1);
    const char *requested = stock_getenv("MH4G_CHEAT_RELOAD");
    if (requested && same_text(requested, path) && stock_setenv("MH4G_CHEAT_RELOAD", "", 1) == 0) {
        stock_cheat_load(engine);
        // Force stock sync_cheats to take the saved flags even when the names did not change.
        stock_cheat_draft.end = stock_cheat_draft.begin;
    }
}

static const char *cheat_index(const char *key) {
    const char *prefix = "cheat.";
    while (*prefix && *key == *prefix) ++key, ++prefix;
    if (*prefix || !*key) return 0;
    const char *end = key;
    while (*end >= '0' && *end <= '9') ++end;
    return *end ? 0 : key;
}

static _Bool side_button(const char *label, MenuSize where, MenuSize size, MenuSize restore) {
    const MenuColor colors[] = {{0.27f, 0.15f, 0.07f, 1}, {0.44f, 0.27f, 0.12f, 1}, {0.55f, 0.33f, 0.13f, 1}};
    stock_cursor_set(&where);
    for (int i = 0; i < 3; ++i) stock_push_color(0x16 + i, colors + i);
    const _Bool clicked = stock_button(label, &size);
    stock_pop_colors(3);
    stock_cursor_set(&restore);
    return clicked;
}

static const char *menu_label(const char *zh, const char *en, const char *es) {
    return menu_language == 0 ? zh : menu_language == 2 ? es : en;
}

static float variable_button_width(float font) {
    return font * (menu_language == 0 ? 5.3f : 7.2f);
}

static const char *mod_index(const char *key) {
    const char *prefix="gx.";
    while (*prefix && *key==*prefix) ++key,++prefix;
    if (*prefix || !*key) return 0;
    for(const char *p=key;*p;p++) if(*p<'0'||*p>'9')return 0;
    return key;
}
static int side_kind(const char *key) {
    return cheat_index(key)?1:mod_index(key)?2:same_text(key,"files.library")?3:0;
}
static const char *side_title(int kind) {
    if(kind==2)return menu_label("详情","Details","Detalles");
    if(kind==3)return menu_label("创建游戏库","Build library","Crear biblioteca");
    return menu_label("修改变量","Edit vars","Variables");
}
static float side_width(int kind,float font) {
    if(kind==3)return font*(menu_language==0?6.5f:9.2f);
    return variable_button_width(font);
}
float mh4g_cheat_wrap(const GearRow *row, float width, float font) {
    int kind=side_kind(row_string(&row->id));
    if(!kind)return width;
    width -= side_width(kind,font) + font * 0.6f;
    return width > font ? width : font;
}

_Bool mh4g_cheat_row_button(const char *label, const MenuSize *size, const GearRow *row) {
    mh4g_cheat_overlay.shown = 0;
    const char *index = cheat_index(row_string(&row->id));
    int kind=side_kind(row_string(&row->id));
    if(!kind)return stock_button(label,size);
    const float font = stock_font_size();
    const MenuSize pos = stock_cursor_pos();
    const MenuSize button = {side_width(kind,font), font * 1.55f};
    const MenuSize at = {pos.x + size->x - font * (kind==3?1.7f:3.8f) - button.x, pos.y + (size->y - button.y) * 0.5f};
    mh4g_cheat_overlay.at = at;
    mh4g_cheat_overlay.size = button;
    mh4g_cheat_overlay.shown = (u8)kind;
    const _Bool edit = side_button(kind==2?"###gx-details":kind==3?"###build-code":menu_label("修改变量###cheat-vars", "Edit vars###cheat-vars", "Variables###cheat-vars"),
                                   at, button, pos);
    const _Bool toggle = stock_button(label, size);
    if (edit) {
        if(kind==2) {
            if(!stock_setenv("MH4G_GX_TARGET",mod_index(row_string(&row->id)),1))
                stock_activity("showModDetails");
            return 0;
        }
        if(kind==3) {stock_activity("showLibraryBuild");return 0;}
        const char *name = row_string(&row->title);
        if (stock_setenv("MH4G_CHEAT_INDEX", index, 1) == 0 &&
            stock_setenv("MH4G_CHEAT_NAME", name, 1) == 0)
            stock_activity("showCheatVariables");
        return 0;
    }
    return toggle;
}

void mh4g_cheat_row_draw(void *draw) {
    stock_pop_clip(draw);
    int kind=mh4g_cheat_overlay.shown;
    if (!kind) return;
    mh4g_cheat_overlay.shown = 0;
    const MenuSize at = mh4g_cheat_overlay.at, size = mh4g_cheat_overlay.size;
    const MenuSize end = {at.x + size.x, at.y + size.y};
    const float font_size = stock_font_size() * 0.85f;
    void *font = imgui_current_font();
    const char *label = side_title(kind);
    const MenuSize text = stock_font_measure(font, font_size, 3.402823466e38f, 0, label, 0, 0);
    const MenuSize center = {at.x + (size.x - text.x) * 0.5f, at.y + (size.y - text.y) * 0.5f};
    stock_rect_fill(draw, &at, &end, 0xff1d3d5cu, font_size * 0.18f, 0);
    stock_menu_draw(draw, font, font_size, &center, 0xffe8f4ffu, label, 0, 0, 0);
}

typedef struct { void **vtable; const char *method; unsigned long key; } ActivityCallback;
typedef struct { ActivityCallback callback; void *padding[1]; void *self; } GearAction;
extern void *stock_action_vtable[9];
extern void **mh4g_activity_vtable_addr(void);
extern void *stock_new(unsigned long);
extern void stock_section_action(void *, const GearString *, const GearString *, GearAction *, _Bool, const char *);
extern void stock_free(void *);

static void *clone_activity(const ActivityCallback *source) {
    ActivityCallback *object = stock_new(sizeof(*object));
    *object = *source;
    return object;
}
static void place_activity(const ActivityCallback *source, ActivityCallback *object) {
    *object = *source;
}
extern void section_verify(void *);
extern void section_set_text(GearString *, const char *);
static void run_activity(const ActivityCallback *callback) {
    if(callback->key) {
        char digits[24],*q=digits+sizeof(digits)-1;
        *q=0;
        for(unsigned long n=callback->key;n;n/=10)*--q='0'+n%10;
        if(!stock_setenv("MH4G_GX_TARGET",q,1))stock_activity(callback->method);
    }
    else if (same_text(callback->method, "@verify")) section_verify(0);
    else stock_activity(callback->method);
}

static GearString small_string(const char *text) {
    GearString result = {0};
    u8 n = 0;
    while (text[n] && n < 22) { result.small.text[n] = text[n]; ++n; }
    result.small.size = n * 2;
    return result;
}

static void append_tagged(void *rows, const char *key, const char *title, const char *method, _Bool enabled, const char *icon, unsigned long token) {
    void **vtable = mh4g_activity_vtable_addr();
    for (int i = 0; i < 9; ++i) vtable[i] = stock_action_vtable[i];
    vtable[2] = (void *)clone_activity;
    vtable[3] = (void *)place_activity;
    vtable[6] = (void *)run_activity;
    _Static_assert(sizeof(GearAction)==40,"host activity callback storage");
    GearAction action = {{vtable, method, token}, {0}, 0};
    action.self = &action;
    const GearString id = small_string(key);
    GearString label = {0};
    section_set_text(&label, title);
    stock_section_action(rows, &id, &label, &action, enabled, icon);
    if (label.small.size & 1) stock_free((void *)label.large.text);
    if (action.self && action.self != &action) stock_free(action.self);
}

static void append_activity(void *rows,const char *id,const char *title,const char *method,_Bool enabled,const char *icon) {
    append_tagged(rows,id,title,method,enabled,icon,0);
}
void mh4g_append_system_actions(void *rows) {
    append_activity(rows, "update.manual", menu_label("手动检查更新", "Check now", "Buscar ahora"), "checkGearUpdates", 1, 0);
    append_activity(rows, "update.gray", menu_label("检测灰度更新", "Check preview builds", "Buscar preliminares"), "checkGrayUpdates", 1, 0);
    if (mh4g_version_ui) {
        append_activity(rows, "update.current", menu_label("查看当前版本", "View current version", "Versión actual"), "showGearVersion", 1, 0);
        append_activity(rows, "update.history", menu_label("版本更新记录", "Version history", "Historial de versiones"), "showGearHistory", 1, 0);
    }
    append_activity(rows, "log.share", menu_label("导出日志", "Share log", "Compartir registro"), "showShareLog", 1, "log");
}

const char *mh4g_log_location(void) {
    return menu_label("完整结果见日志，可从「系统 → 导出日志」打开。",
                      "The full list is in the log: System › Share log.",
                      "La lista completa está en el registro: Sistema › Compartir registro.");
}

extern _Bool gear_settings_shown;
extern _Bool gear_textures_enabled;
extern void stock_add_bool(void *rows, const char *id, const char *title, _Bool *value, const char *key);

static const char texture_switch_env[] = "MH4G_TEXTURES_ENABLED";

void mh4g_texture_rows(void *callback, void *rows) {
    (void)callback;
    const char *enabled = stock_getenv(texture_switch_env);
    gear_textures_enabled = !enabled || *enabled != '0';
    stock_add_bool(rows, "textures.enabled", menu_label("启用自定义材质", "Use custom textures", "Usar texturas propias"),
                   &gear_textures_enabled, 0);
}

void mh4g_store_textures_switch(_Bool enabled) {
    if (enabled != gear_textures_enabled && stock_setenv(texture_switch_env, enabled ? "1" : "0", 1) == 0) {
        gear_textures_enabled = enabled;
        stock_activity(enabled ? "enableGearTextures" : "disableGearTextures");
    }
}

void mh4g_append_settings_button(void *rows) {
    const char *hidden = stock_getenv(gear_hide_settings_env);
    gear_settings_shown = !hidden || *hidden != '1';
    stock_add_bool(rows, "gear.button", menu_label("设置键", "Settings button", "Botón de ajustes"),
                   &gear_settings_shown, 0);
}

void mh4g_store_settings_button(_Bool shown) {
    if (shown != gear_settings_shown && stock_setenv(gear_hide_settings_env, shown ? "0" : "1", 1) == 0) {
        gear_settings_shown = shown;
        stock_activity(shown ? "showGearButton" : "hideGearButton");
    }
}

void mh4g_cheat_actions(void *rows, const GearString *id, const GearString *title,
                        GearAction *editor, _Bool ready, const char *help) {
    /* Creation lives one level up. Keep the caller's normal cleanup. */
    (void)rows; (void)id; (void)title; (void)editor; (void)ready; (void)help;
}

#include "gear_sections.inc"
#include "gear_hunter72.inc"
#include "gear_rewards.inc"
#include "gear_ini72.inc"
