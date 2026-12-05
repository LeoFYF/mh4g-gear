#include "ui_zh.h"
#ifndef __ANDROID__
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <unordered_map>
#include <vector>

namespace {
bool g_zh = false;
const struct Entry {
    const char *en, *zh;
} kTable[] = {
#include "ui_zh_table.inc"
};
}  // namespace

bool ui_zh_on() { return g_zh; }
void ui_zh_set(bool on) { g_zh = on; }

const char* ui_zh_font(int* font_no) {
    static std::string found;
    static bool looked = false;
    if (!looked) {
        looked = true;
        const char* windir = std::getenv("WINDIR");
        const std::string fonts = std::string(windir ? windir : "C:\\Windows") + "\\Fonts\\";
        std::vector<std::string> names = {fonts + "msyh.ttc", fonts + "msyh.ttf", fonts + "Deng.ttf", fonts + "simhei.ttf",
                                          fonts + "simsun.ttc", fonts + "mingliub.ttc",
                                          "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc",
                                          "/usr/share/fonts/noto-cjk/NotoSansCJK-Regular.ttc"};
        for (const std::string& n : names) {
            std::error_code ec;
            if (std::filesystem::exists(n, ec)) {
                found = n;
                break;
            }
        }
    }
    if (font_no) *font_no = 0;
    return found.empty() ? nullptr : found.c_str();
}

const char* ui_zh_find(const char* english) {
    static const std::unordered_map<std::string, const char*> map = [] {
        std::unordered_map<std::string, const char*> m;
        m.reserve(sizeof kTable / sizeof *kTable * 2);
        for (const Entry& e : kTable) m.emplace(e.en, e.zh);
        return m;
    }();
    const auto it = map.find(english);
    return it == map.end() ? nullptr : it->second;
}
#endif
