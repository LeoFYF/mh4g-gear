/* Position-independent labels and font for the official Android host. */
typedef unsigned int u32;
typedef unsigned char u8;
typedef struct {
    u32 hash, original, translated;
} Row;
extern const Row gear_zh_rows[];
extern const u32 gear_zh_count;
extern const u8 gear_zh_pool[], gear_zh_font[], gear_zh_font_end[];
extern void *imgui_alloc(unsigned long size);
extern void *imgui_font_file(void *, const char *, float, const void *, const void *);
extern void *imgui_font_memory(void *, void *, int, float, const void *, const void *);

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

void *mh4g_menu_font(void *atlas, const char *path, float size, const void *config, const void *ranges) {
    const unsigned long bytes = gear_zh_font_end - gear_zh_font;
    volatile u8 *font = imgui_alloc(bytes);
    if (!font) return path ? imgui_font_file(atlas, path, size, config, ranges) : 0;
    // AddFontFromMemoryTTF takes ownership of the ImGui-allocated buffer.
    for (unsigned long i = 0; i < bytes; ++i) font[i] = gear_zh_font[i];
    return imgui_font_memory(atlas, (void *)font, (int)bytes, size, config, ranges);
}
