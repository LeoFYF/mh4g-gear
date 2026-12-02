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

const char *mh4g_translate_label(const char *text) {
    if (!text) return text;
    u32 hash = 2166136261u;
    for (const u8 *p = (const u8 *)text; *p; ++p)
        hash = (hash ^ *p) * 16777619u;
    u32 first = 0, last = gear_zh_count;
    while (first < last) {
        const u32 mid = first + (last - first) / 2;
        if (gear_zh_rows[mid].hash < hash) first = mid + 1;
        else last = mid;
    }
    for (; first < gear_zh_count && gear_zh_rows[first].hash == hash; ++first) {
        const Row *row = gear_zh_rows + first;
        const char *original = (const char *)gear_zh_pool + row->original;
        const char *p = text;
        while (*p && *p == *original) ++p, ++original;
        if (*p == *original) return (const char *)gear_zh_pool + row->translated;
    }
    return text;
}

void *mh4g_menu_font(void *atlas, const char *path, float size, const MenuFontConfig *config, const void *ranges) {
    MenuFontConfig local;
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
