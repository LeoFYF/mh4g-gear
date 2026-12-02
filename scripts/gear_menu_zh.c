/* Position-independent labels and font for the official Android host. */
typedef unsigned int u32;
typedef unsigned char u8;
typedef struct {
    u32 hash, original, translated;
} Row;
extern const Row gear_zh_rows[];
extern const u32 gear_zh_count;
extern const u8 gear_zh_pool[], gear_zh_font[], gear_zh_font_end[];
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

const char *mh4g_translate_label(const char *text) {
    if (!text) return text;
    const u8 *p = (const u8 *)text, *trimmed_end = p;
    u32 hash = 2166136261u, trimmed_hash = hash;
    for (; *p; ++p) {
        hash = (hash ^ *p) * 16777619u;
        if (*p != ' ') {
            trimmed_end = p + 1;
            trimmed_hash = hash;
        }
    }
    const char *label = find_label((const u8 *)text, p, hash);
    if (!label && trimmed_end != p)
        label = find_label((const u8 *)text, trimmed_end, trimmed_hash);
    return label ? label : text;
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

MenuSize mh4g_menu_measure(const char *text, const char *end, _Bool hide_id, float wrap) {
    if (!end) text = mh4g_local_menu_text(text);
    return stock_menu_measure(text, end, hide_id, wrap);
}

MenuSize mh4g_font_measure(void *font, float size, float max_width, float wrap, const char *text,
                          const char *end, const char **remaining) {
    if (!end && !remaining) text = mh4g_local_menu_text(text);
    return stock_font_measure(font, size, max_width, wrap, text, end, remaining);
}

void mh4g_menu_draw(void *draw, void *font, float size, const void *position, u32 color, const char *text,
                    const char *end, float wrap, const void *clip) {
    if (!end) text = mh4g_local_menu_text(text);
    stock_menu_draw(draw, font, size, position, color, text, end, wrap, clip);
}

const char mh4g_verify_region_en[] = "MH4G (Japan)";
const char mh4g_verify_region_es[] = "MH4G (Jap\u00f3n)";
const char mh4g_verify_update_en[] = "MH4G 1.2 Chinese update";
const char mh4g_verify_update_es[] = "actualizaci\u00f3n china 1.2 de MH4G";

const char mh4g_verify_region_zh[] = "日版 MH4G";
const char mh4g_verify_update_zh[] = "MH4G 1.2 汉化补丁";
