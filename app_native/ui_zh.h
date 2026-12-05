// Simplified Chinese for the PC app's own texts (the launcher, the settings, the notices and dialogs). The code writes every
// text in English and Spanish; Chinese is a table English -> 简体中文 (ui_zh_table.inc, made by scripts/gen_ui_zh.py from
// scripts/gear_settings_zh.tsv, the Android menu's words, and app_native/pc/ui_zh_pc.tsv, the PC's own) consulted when the
// language is Chinese. A text the table lacks stays English. Android: no Chinese here (its own menu has it in gear_*_zh).
#pragma once
#ifdef __ANDROID__
inline bool ui_zh_on() { return false; }
inline void ui_zh_set(bool) {}
inline const char* ui_zh_find(const char*) { return nullptr; }
inline const char* ui_zh_font(int*) { return nullptr; }
#else
bool ui_zh_on();                      // the language is Chinese (set by settings_spanish() / the menu's own choice)
void ui_zh_set(bool on);
const char* ui_zh_find(const char* english);
// A system font with Chinese glyphs (Windows: Microsoft YaHei, DengXian, SimHei, SimSun), or nullptr: merged after the Latin
// font, so a missing one only leaves Chinese as boxes. Its collection index is in *font_no (the .ttc's first face).
const char* ui_zh_font(int* font_no);  // the table's Chinese for this exact English text, or nullptr
#endif
inline const char* ui_zh_text(const char* english) { return ui_zh_on() && english ? ui_zh_find(english) : nullptr; }
// (the code's own "es ? spanish : english": Chinese first when the table has the English)
inline const char* ui_pick(bool es, const char* spanish, const char* english) {
    if (const char* zh = ui_zh_text(english)) return zh;
    return es ? spanish : english;
}
