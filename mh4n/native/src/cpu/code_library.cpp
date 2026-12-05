// Loading a code library and handing it the host's callbacks (N1-04). The Windows branch
// (LoadLibraryExW) and the macOS one (dlopen, as Linux) run in the native-windows and native-macos
// jobs of .github/workflows/native.yml (N1-22).
#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>

#include <fmt/format.h>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#undef Yield  // winbase.h defines it as an empty macro; GuestThread::Yield (mh4n/cpu.h) is a method
#else
#include <dlfcn.h>
#endif

#include "callbacks.h"
#include "mh4n/cpu.h"
#include "mh4n/crc32.h"
#include "mh4g_dynamic.h"  // tools/recomp/runtime: the MH4G instruction-cheat ABI (no macros of recomp.h's)
#include "recomp_c.h"  // last: it defines macros

namespace mh4n {

namespace {

// The loaders search their library path for a name without a directory. A file of that name in
// the current directory is what `--code lib.so` means, so it gets an absolute path; any other
// name is left to the loader's search (a system library). The altered search path of Windows needs
// an absolute path too.
std::filesystem::path ResolvePath(const std::filesystem::path& path) {
    if (path.has_parent_path() || std::filesystem::exists(path)) {
        return std::filesystem::absolute(path);
    }
    return path;
}

// ---- the platform's dynamic loader ------------------------------------------------------------

#if defined(_WIN32)

std::wstring ToWide(const std::string& utf8) {
    const int n = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    std::wstring wide(static_cast<std::size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), wide.data(), n);
    return wide;
}

std::string LastError() {
    char* text = nullptr;
    const DWORD code = GetLastError();
    FormatMessageA(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
                   nullptr, code, 0, reinterpret_cast<char*>(&text), 0, nullptr);
    std::string message = text ? text : "";
    LocalFree(text);
    while (!message.empty() && (message.back() == '\n' || message.back() == '\r' || message.back() == ' ')) {
        message.pop_back();
    }
    return message.empty() ? fmt::format("error {}", code) : message;
}

void* OpenLibrary(const std::string& path, std::string* error) {
    const std::wstring wide = ResolvePath(std::filesystem::path(ToWide(path))).wstring();
    void* handle = LoadLibraryExW(wide.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
    if (!handle) {
        *error = LastError();
    }
    return handle;
}

void* FindSymbol(void* handle, const char* name) {
    return reinterpret_cast<void*>(GetProcAddress(static_cast<HMODULE>(handle), name));
}

void CloseLibrary(void* handle) {
    FreeLibrary(static_cast<HMODULE>(handle));
}

#else

void* OpenLibrary(const std::string& path, std::string* error) {
    void* handle = dlopen(ResolvePath(std::filesystem::path(path)).string().c_str(), RTLD_NOW | RTLD_LOCAL);
    if (!handle) {
        const char* message = dlerror();
        *error = message ? message : "dlopen failed";
    }
    return handle;
}

void* FindSymbol(void* handle, const char* name) {
    return dlsym(handle, name);
}

void CloseLibrary(void* handle) {
    dlclose(handle);
}

#endif

// The RHost callbacks have C linkage in recomp.h, so these do too.
extern "C" {
void HostCall(RCtx* ctx, u32 target) { CodeHostCallbacks::Call(ctx, target); }
void HostSvc(RCtx* ctx, u32 imm, u32 next_pc) { CodeHostCallbacks::Svc(ctx, imm, next_pc); }
void HostTrap(RCtx* ctx, u32 pc, u32 kind) { CodeHostCallbacks::Trap(ctx, pc, kind); }
void HostBadReturn(RCtx* ctx, u32 got, u32 expected) { CodeHostCallbacks::BadReturn(ctx, got, expected); }
void HostBudget(RCtx* ctx) { CodeHostCallbacks::Budget(ctx); }
// MH4G instruction cheats (tools/recomp/runtime/mh4g_dynamic.h, mh4g_dynamic_glue.c). The host offers one function
// in both of RHost's slow slots: a library made with the glue sees slow_read == slow_write and asks it, with ctx null
// and MH4G_PATCH_MAGIC, for the patch state; its functions whose code a cheat rewrote then call it with their
// address, and that runs in the interpreter (the code host's missing-function handler) instead. A flat-memory library
// never makes a slow access, so any other call is the failure SlowRead / SlowWrite report. (The Android Gear
// host does the same with gear_dynamic_cheats.c / .S over the stock libmain.so.)
unsigned long long HostPatchBridge(RCtx* ctx, u32 target, u32 tag, u32 unused);
}

Mh4gPatchState g_patch_state{};
std::vector<unsigned int> g_patch_bitmap;
std::mutex g_patch_mutex;  // NoteCodeWrite against a Load on another thread

extern "C" unsigned long long HostPatchBridge(RCtx* ctx, u32 target, u32 tag, u32 unused) {
    if (tag == MH4G_PATCH_MAGIC && ctx == nullptr) {
        g_patch_state.accepted = 1;
        return reinterpret_cast<unsigned long long>(&g_patch_state);
    }
    if (tag == MH4G_PATCH_MAGIC && g_patch_state.bitmap != nullptr) {
        CodeHostCallbacks::Interpret(ctx, target);
        return 0;
    }
    // (a slow read is (ctx, address, size), a slow write (ctx, address, value, size))
    if (unused != 0) {
        CodeHostCallbacks::SlowWrite(ctx, target, tag, unused);
    } else {
        CodeHostCallbacks::SlowRead(ctx, target, tag);
    }
    return 0;
}

}  // namespace

std::unique_ptr<CodeLibrary> CodeLibrary::Load(const std::string& path, bool deterministic,
                                               volatile u32* preempt_flag, std::string* error) {
    std::string scratch;
    std::string& message = error ? *error : scratch;

    std::string load_error;
    void* handle = OpenLibrary(path, &load_error);
    if (!handle) {
        message = fmt::format("can't load {}: {}", path, load_error);
        return nullptr;
    }
    const auto fail = [&](std::string text) -> std::unique_ptr<CodeLibrary> {
        CloseLibrary(handle);
        message = std::move(text);
        return nullptr;
    };

    const auto init = reinterpret_cast<RCodeInit>(FindSymbol(handle, RC_CODE_INIT_SYMBOL));
    if (!init) {
        return fail(fmt::format("{} is not a recompiled code library (it has no {})", path,
                                RC_CODE_INIT_SYMBOL));
    }
    const auto* mode_symbol = static_cast<const u32*>(FindSymbol(handle, "rc_build_mode"));
    if (!mode_symbol) {
        return fail(fmt::format("{} was built by an older recompiler (it has no rc_build_mode): "
                                "rebuild it with --native",
                                path));
    }
    const u32 mode = *mode_symbol;
    if (mode == 0) {
        return fail(fmt::format("{} was built for Azahar (rc_build_mode 0): rebuild with --native", path));
    }
    if (mode > 2) {
        return fail(fmt::format("{} has an unknown rc_build_mode {}: rebuild it with this version's "
                                "tools",
                                path, mode));
    }
    if (mode == 2 && !deterministic) {
        return fail(fmt::format("{} is a deterministic build (rc_build_mode 2): run with "
                                "--deterministic, or rebuild without --deterministic",
                                path));
    }
    if (mode == 1 && deterministic) {
        return fail(fmt::format("{} is not a deterministic build (rc_build_mode 1): rebuild with "
                                "--native --deterministic, or run without --deterministic",
                                path));
    }

    // (one bridge in both slow slots: see HostPatchBridge)
    // (through void (*)(): a cast GCC's -Wcast-function-type accepts)
    const auto bridge_any = reinterpret_cast<void (*)()>(HostPatchBridge);
    const auto bridge = reinterpret_cast<u32 (*)(RCtx*, u32, u32)>(bridge_any);
    const auto bridge_write = reinterpret_cast<void (*)(RCtx*, u32, u32, u32)>(bridge_any);
    const RHost host{RC_HOST_VERSION, sizeof(RCtx), HostCall, HostSvc,      HostTrap,
                     HostBadReturn,   HostBudget,   bridge,   bridge_write, preempt_flag};
    auto info = std::make_unique<RCodeInfo>();
    std::unique_lock patch_lock(g_patch_mutex);
    g_patch_state = Mh4gPatchState{};
    g_patch_bitmap.clear();
    if (!init(&host, info.get())) {
        return fail(fmt::format("{} was built against a different recomp.h (host version or context "
                                "size): rebuild it with this version's tools",
                                path));
    }
    // A library with the MH4G glue asked for the patch state: a bitmap of its code's words, all clean.
    if (g_patch_state.accepted && info->text_size != 0 &&
        static_cast<u64>(info->text_base) + info->text_size <= 0x40000000ull) {
        g_patch_state.first_word = info->text_base >> MH4G_PATCH_WORD_SHIFT;
        g_patch_state.word_count =
            ((info->text_base + info->text_size - 1) >> MH4G_PATCH_WORD_SHIFT) - g_patch_state.first_word + 1;
        g_patch_bitmap.assign((g_patch_state.word_count + 31) / 32, 0u);
        g_patch_state.bitmap = g_patch_bitmap.data();
        g_patch_state.dirty_first = ~0u;
        g_patch_state.dirty_last = 0;
    }
    patch_lock.unlock();

    std::unique_ptr<CodeLibrary> library(new CodeLibrary());
    library->path_ = path;
    library->deterministic_ = deterministic;
    library->handle_ = handle;
    library->info_ = std::move(info);
    library->ReadGameVersion();
    return library;
}

void CodeLibrary::ReadGameVersion() {
    // (tools/game_version.py's version_source: optional symbols, so a library made before them loads as it did)
    if (const auto* version = static_cast<const char*>(FindSymbol(handle_, "rc_game_version"))) {
        game_version_.assign(version, strnlen(version, 64));
    }
    if (const auto* id = static_cast<const char*>(FindSymbol(handle_, "rc_library_id"))) {
        library_id_.assign(id, strnlen(id, 64));
    }
    const auto* count = static_cast<const u32*>(FindSymbol(handle_, "rc_port_addr_count"));
    const auto* usa = static_cast<const u32*>(FindSymbol(handle_, "rc_port_addr_usa"));
    const auto* here = static_cast<const u32*>(FindSymbol(handle_, "rc_port_addr_here"));
    if (count && usa && here && *count < 0x10000) {
        for (u32 i = 0; i < *count; ++i) port_addresses_.emplace_back(usa[i], here[i]);
        std::sort(port_addresses_.begin(), port_addresses_.end());
    }
    const auto symbol32 = [&](const char* name) {
        const auto* value = static_cast<const u32*>(FindSymbol(handle_, name));
        return value ? *value : 0u;
    };
    ext_base_ = symbol32("rc_ext_base");
    ext_size_ = symbol32("rc_ext_size");
    ext_crc32_ = symbol32("rc_ext_crc32");
}

namespace {
std::mutex g_game_addresses_mutex;
std::vector<std::pair<u32, u32>> g_game_addresses;
}  // namespace

bool NoteCodeWrite(u32 address, u32 size) {
    std::lock_guard lock(g_patch_mutex);
    Mh4gPatchState& s = g_patch_state;
    if (s.bitmap == nullptr || size == 0 || size > 4 || address >= 0x40000000u) {
        return false;
    }
    u32 start = address >> MH4G_PATCH_WORD_SHIFT;
    u32 end = (address + size - 1) >> MH4G_PATCH_WORD_SHIFT;
    const u32 last = s.first_word + s.word_count - 1;
    if (end < s.first_word || start > last) {
        return false;
    }
    start = std::max(start, s.first_word);
    end = std::min(end, last);
    for (u32 i = start; i <= end; ++i) {
        const u32 offset = i - s.first_word;
        s.bitmap[offset >> 5] |= 1u << (offset & 31);
    }
    s.dirty_first = std::min(s.dirty_first, start);
    s.dirty_last = std::max(s.dirty_last, end);
    const u32 epoch = s.epoch + 1;
    __atomic_store_n(&s.epoch, epoch ? epoch : 1u, __ATOMIC_RELEASE);
    return true;
}

void SetGameAddresses(std::vector<std::pair<u32, u32>> table) {
    std::sort(table.begin(), table.end());
    std::lock_guard lock(g_game_addresses_mutex);
    g_game_addresses = std::move(table);
}

u32 GameAddress(u32 usa_address) {
    std::lock_guard lock(g_game_addresses_mutex);
    const auto it = std::lower_bound(g_game_addresses.begin(), g_game_addresses.end(), std::make_pair(usa_address, 0u));
    return it != g_game_addresses.end() && it->first == usa_address ? it->second : usa_address;
}

std::string ReadLibraryIdFile(const std::string& library_path) {
#if defined(_WIN32)
    std::filesystem::path id = ResolvePath(std::filesystem::path(ToWide(library_path)));
#else
    std::filesystem::path id = ResolvePath(std::filesystem::path(library_path));
#endif
    id.replace_extension(".id");
    std::ifstream in(id);
    std::string word;
    in >> word;
    return word;
}

CodeLibrary::~CodeLibrary() {
    if (handle_) {
        CloseLibrary(handle_);
    }
}

u32 CodeLibrary::TextBase() const { return info_->text_base; }
void* CodeLibrary::Symbol(const char* name) const { return FindSymbol(handle_, name); }
u32 CodeLibrary::TextSize() const { return info_->text_size; }
u32 CodeLibrary::TextCrc32() const { return info_->text_crc32; }
u64 CodeLibrary::TitleId() const { return info_->title_id; }
u32 CodeLibrary::FunctionCount() const { return info_->count; }

GuestFunction CodeLibrary::Find(u32 target) const {
    // The table is sorted by address; an entry's mode is its Thumb bit.
    const RFuncEntry* first = info_->table;
    const RFuncEntry* last = first + info_->count;
    const u32 address = target & ~1u;
    const RFuncEntry* it = std::lower_bound(first, last, address,
                                            [](const RFuncEntry& entry, u32 value) { return entry.addr < value; });
    for (; it != last && it->addr == address; ++it) {
        if (it->mode == (target & 1u)) {
            return it->fn;
        }
    }
    return nullptr;
}

bool CodeLibrary::MatchesWithin(std::span<const u8> text, std::span<const u8> pages, u32 text_base,
                                std::string* error) const {
    if (info_->text_size > text.size() && info_->text_size <= pages.size() && text.data() == pages.data()) {
        return Matches(pages.first(info_->text_size), text_base, error);
    }
    return Matches(text, text_base, error);
}

bool CodeLibrary::Matches(std::span<const u8> text, u32 text_base, std::string* error) const {
    const u32 crc = Crc32(text.data(), text.size());
    if (text_base == info_->text_base && text.size() == info_->text_size && crc == info_->text_crc32) {
        return true;
    }
    if (error) {
        *error = fmt::format("the program's code (0x{:08X}+0x{:X}, crc32 {:08X}) is not the code {} was "
                             "built from (0x{:08X}+0x{:X}, crc32 {:08X}): rebuild the code library "
                             "from this version of the game",
                             text_base, text.size(), crc, path_, info_->text_base, info_->text_size,
                             info_->text_crc32);
    }
    return false;
}

}  // namespace mh4n
