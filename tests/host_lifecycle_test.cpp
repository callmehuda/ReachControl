// Host-side integration test: builds src/Mod.cpp for the host against a mock
// preloader and exercises the full lifecycle end to end:
//   PLMod_Load -> signature resolution (real game bytes) -> hook installation
//   -> Mod Menu callbacks -> detour math -> persistence -> PLMod_Unload.
//
// The test executable interposes dlopen/dlclose so that the mod's
// "wait for the game library" probe succeeds once the test arms it, exactly
// like LeviLauncher mapping libminecraftpe.so on device.
//
// Build & run via tools/test_host.sh.
#include <cmath>
#include <cstdio>
#include <cstring>
#include <dlfcn.h>
#include <string>
#include <vector>
#include <unistd.h>
#include <sys/mman.h>

#include "pl/ModMenu.hpp"
#include "pl/memory/Hook.hpp"
#include "pl/memory/Signature.hpp"
#include "game_bytes.hpp"

// ------------------------------------------------------------ mock preloader
namespace pl::memory {

struct RecordedHook {
    FuncPtr target;
    FuncPtr detour;
    FuncPtr* original;
};

std::vector<RecordedHook> g_hooks;
std::unordered_map<std::string, uintptr_t> g_sigs;

int hook(FuncPtr target, FuncPtr detour, FuncPtr* original, HookPriority) {
    if (!target || !detour || !original) return -1;
    g_hooks.push_back({target, detour, original});
    *original = nullptr;  // test assigns the mock trampolines afterwards
    return 0;
}

bool unhook(FuncPtr target, FuncPtr detour) {
    for (size_t i = 0; i < g_hooks.size(); ++i) {
        if (g_hooks[i].target == target && g_hooks[i].detour == detour) {
            g_hooks.erase(g_hooks.begin() + static_cast<long>(i));
            return true;
        }
    }
    return false;
}

uintptr_t resolveSignature(std::string_view, std::string_view) { return 0; }

std::unordered_map<std::string, uintptr_t> resolveSignatures(
    std::span<const std::string> signatures, std::string_view moduleName) {
    (void) moduleName;
    std::unordered_map<std::string, uintptr_t> out;
    for (const auto& s : signatures) {
        auto it = g_sigs.find(s);
        if (it != g_sigs.end()) out[s] = it->second;
    }
    return out;
}

}  // namespace pl::memory

namespace pl::modmenu {
ModuleInfo g_lastModule;
bool g_moduleRegistered = false;

bool registerModule(const ModuleInfo& info) {
    g_lastModule = info;  // copy: callbacks must stay callable post-registration
    g_moduleRegistered = true;
    return true;
}

void unregisterModule(std::string_view moduleId) {
    if (g_lastModule.moduleId == moduleId) g_moduleRegistered = false;
}
}  // namespace pl::modmenu

// ------------------------------------------------------- dlopen interposition
// The mod probes dlopen("libminecraftpe.so", RTLD_NOLOAD) to wait for the
// game library. The test arms this switch to emulate LeviLauncher having
// mapped the game library, so the same probe code path runs on host.
static bool g_gameLoaded = false;
static void* g_realDlopen = nullptr;
static int (*g_realDlclose)(void*) = nullptr;
static void* const kMagicHandle = reinterpret_cast<void*>(0x5a5a5a5a5aULL);

using pl::memory::FuncPtr;

extern "C" void* dlopen(const char* filename, int flags) {
    if (filename && std::strstr(filename, "libminecraftpe.so"))
        return g_gameLoaded ? kMagicHandle : nullptr;
    if (!g_realDlopen) g_realDlopen = dlsym(RTLD_NEXT, "dlopen");
    return reinterpret_cast<void* (*)(const char*, int)>(g_realDlopen)(filename, flags);
}

extern "C" int dlclose(void* handle) {
    if (handle == kMagicHandle) return 0;
    if (!g_realDlclose) g_realDlclose = reinterpret_cast<int (*)(void*)>(dlsym(RTLD_NEXT, "dlclose"));
    return g_realDlclose(handle);
}

// ------------------------------------------------------------- mock trampolines
// What the vanilla getters return (values documented in docs/BINDINGS.md).
static float origMaxPickRange(void*) { return 6.7f; }
static float origMode(void*) { return 6.7f; }

// Mock addresses handed to the resolver; the mod's sig->body delta applies on
// top of them. Layout mirrors the real VAs (kGameVa == 0x100a0d98).
static uintptr_t kMockMode = rc_test::kGameVa;
static uintptr_t kMockMaxPickRange = rc_test::kGameVa + 0x64;

static void assignTrampolines() {
    for (auto& h : pl::memory::g_hooks) {
        if (h.target == reinterpret_cast<FuncPtr>(kMockMaxPickRange))
            *h.original = reinterpret_cast<FuncPtr>(&origMaxPickRange);
        else if (h.target == reinterpret_cast<FuncPtr>(kMockMode))
            *h.original = reinterpret_cast<FuncPtr>(&origMode);
    }
}

using RangeFn = float (*)(void*);

static size_t countGameHooks() {
    size_t n = 0;
    for (auto& h : pl::memory::g_hooks)
        if (h.target == reinterpret_cast<FuncPtr>(kMockMode) ||
            h.target == reinterpret_cast<FuncPtr>(kMockMaxPickRange))
            ++n;
    return n;
}

static int g_failures = 0;
#define CHECK(cond)                                                        \
    do {                                                                   \
        if (!(cond)) {                                                     \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);    \
            ++g_failures;                                                  \
        }                                                                  \
    } while (0)

static float callHook(uintptr_t target, void* self) {
    for (auto& h : pl::memory::g_hooks)
        if (h.target == reinterpret_cast<FuncPtr>(target))
            return reinterpret_cast<RangeFn>(h.detour)(self);
    return -999.f;
}

extern "C" {
typedef struct PLModInfo {
    uint32_t size;
    const char* mod_id;
    const char* display_name;
    const char* author;
    const char* version;
    const char* entry_path;
    const char* entry_file_name;
    const char* library_path;
    const char* icon_path;
    const char* manifest_path;
    const char* mod_root_path;
} PLModInfo;
}

int main(int argc, char** argv) {
    std::setvbuf(stdout, nullptr, _IONBF, 0);  // survive crashes: no buffering
    // The mod guards setup with a process-name check (launcher vs game). On
    // host the guard would reject this test executable, so re-exec with a
    // game-like argv[0]; /proc/self/cmdline then reads as the game process.
    if (argc != 2) {
        std::printf("usage: %s <path/to/libReachControl_host.so>\n", argv[0]);
        return 2;
    }
    if (std::strcmp(argv[0], "com.mojang.minecraftpe") != 0) {
        char* newargv[] = {const_cast<char*>("com.mojang.minecraftpe"), argv[1], nullptr};
        execv("/proc/self/exe", newargv);
        std::perror("execv");
        return 2;
    }
    // Load the real mod library (host build) before resolving its exports.
    // RTLD_GLOBAL puts the PLMod_* exports in the global scope so the
    // RTLD_DEFAULT lookups below find them, mirroring how the launcher loads
    // preload-native mods.
    if (!g_realDlopen) g_realDlopen = dlsym(RTLD_NEXT, "dlopen");

    // Map the real game bytes at their genuine virtual addresses so the
    // mod's constant-word checks and signature windows read authentic memory.
    {
        const uintptr_t page = rc_test::kGameVa & ~uintptr_t(0xFFF);
        void* m = mmap(reinterpret_cast<void*>(page), 0x2000,
                       PROT_READ | PROT_WRITE | PROT_EXEC,
                       MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
        if (m == MAP_FAILED) {
            std::perror("mmap");
            return 2;
        }
        std::memcpy(reinterpret_cast<void*>(rc_test::kGameVa), rc_test::kGameBytes,
                    rc_test::kGameSize);
    }
    std::printf("[trace] game bytes mapped\n");

    void* mod = reinterpret_cast<void* (*)(const char*, int)>(g_realDlopen)(argv[1], RTLD_NOW | RTLD_GLOBAL);
    if (!mod) {
        std::printf("cannot load %s: %s\n", argv[1], dlerror());
        return 2;
    }
    std::printf("[trace] mod loaded\n");

    // Signature table: pattern -> mock address (sig match start).
    const std::string maxPickSig =
        "fd 7b c1 a8 c0 03 5f d6 fd 7b bf a9 fd 03 00 91 00 04 40 f9 ?? ?? ?? ?? "
        "c8 cc 8c 52 00 10 25 1e 1f 00 00 72 c8 1a a8 72 01 01 27 1e 00 1c 21 1e "
        "fd 7b c1 a8 c0 03 5f d6";
    const std::string modeSig =
        "28 00 40 b9 1f 05 00 71 ?? ?? ?? ?? 1f 0d 00 71 ?? ?? ?? ?? 68 66 86 52 "
        "68 16 a8 72 00 01 27 1e c0 03 5f d6 c8 cc 8c 52 c8 16 a8 72 00 01 27 1e";
    pl::memory::g_sigs = {
        {maxPickSig, rc_test::kGameVa + 0x5c},  // 0x100a0df4
        {modeSig, rc_test::kGameVa},            // 0x100a0d98
    };

    const std::string root = "/tmp/rc_test_mod_root";
    std::system(("rm -rf " + root).c_str());

    auto load = reinterpret_cast<bool (*)(void*, const PLModInfo*)>(dlsym(RTLD_DEFAULT, "PLMod_Load"));
    auto enable = reinterpret_cast<bool (*)()>(dlsym(RTLD_DEFAULT, "PLMod_Enable"));
    auto unload = reinterpret_cast<bool (*)()>(dlsym(RTLD_DEFAULT, "PLMod_Unload"));
    CHECK(load && enable && unload);
    if (!load || !enable || !unload) return 2;

    // 1. Load with a fresh mod root (creates the config dir + default config).
    PLModInfo info{};
    info.mod_id = "reachcontrol";
    info.mod_root_path = root.c_str();
    CHECK(load(nullptr, &info));

    // 2. Enable registers the Mod Menu module.
    CHECK(enable());
    CHECK(pl::modmenu::g_moduleRegistered);
    CHECK(pl::modmenu::g_lastModule.moduleId == "reachcontrol.main");
    // Block-only: one whole-block slider, no text fields, presets or a
    // second (entity) slider.
    CHECK(pl::modmenu::g_lastModule.configs.size() == 1);
    CHECK(pl::modmenu::g_lastModule.configs[0].key == "blockReach");
    CHECK(pl::modmenu::g_lastModule.configs[0].type == pl::modmenu::ConfigType::SliderInt);
    CHECK(pl::modmenu::g_lastModule.configs[0].minValue == "0");
    CHECK(pl::modmenu::g_lastModule.configs[0].maxValue == "64");
    // No mod_id is declared: the preloader auto-fills it with the owning
    // lifecycle mod id (the on-disk folder name), which is what makes the
    // registration accepted on device.
    CHECK(pl::modmenu::g_lastModule.modId.empty());
    // The entry is pre-filled with the persisted value, not a hardcoded default.
    CHECK(pl::modmenu::g_lastModule.configs[0].defaultValue == "2");

    // Default config written on first load: block only, no entity key.
    {
        FILE* f = std::fopen((root + "/config/reach_control.json").c_str(), "rb");
        CHECK(f != nullptr);
        if (f) {
            std::string text;
            char buf[256];
            size_t n;
            while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) text.append(buf, n);
            std::fclose(f);
            CHECK(text.find("\"blockReach\": 2") != std::string::npos);
            CHECK(text.find("entity") == std::string::npos);
        }
    }

    // 3. Game library "maps": the launcher toggling the module re-runs the
    //    probe (exactly like PLMod_Enable -> trySetup on device).
    auto disable = reinterpret_cast<bool (*)()>(dlsym(RTLD_DEFAULT, "PLMod_Disable"));
    CHECK(disable != nullptr);
    g_gameLoaded = true;
    CHECK(disable());
    CHECK(enable());

    // 4. Hooks installed against the real bytes; assign trampolines.
    //    (A third mock record exists for the dlopen detour; only the two
    //    game getters count here.)
    CHECK(countGameHooks() == 2);
    assignTrampolines();

    // 5. Slider change through the Mod Menu callback: 6.7 + 4 = 10.7 on both
    //    hooked getters.
    CHECK(pl::modmenu::g_lastModule.onConfigChanged);
    pl::modmenu::g_lastModule.onConfigChanged("reachcontrol.main", "blockReach", "4");
    CHECK(std::abs(callHook(kMockMaxPickRange, nullptr) - 10.7f) < 1e-4);
    CHECK(std::abs(callHook(kMockMode, nullptr) - 10.7f) < 1e-4);
    // Fractional payloads round to whole blocks.
    pl::modmenu::g_lastModule.onConfigChanged("reachcontrol.main", "blockReach", "5.7");
    CHECK(std::abs(callHook(kMockMaxPickRange, nullptr) - (6.7f + 6.0f)) < 1e-4);

    // 6. Module toggle off: vanilla values pass through untouched.
    CHECK(pl::modmenu::g_lastModule.onToggle);
    pl::modmenu::g_lastModule.onToggle("reachcontrol.main", false);
    CHECK(std::abs(callHook(kMockMaxPickRange, nullptr) - 6.7f) < 1e-4);
    CHECK(std::abs(callHook(kMockMode, nullptr) - 6.7f) < 1e-4);
    pl::modmenu::g_lastModule.onToggle("reachcontrol.main", true);
    CHECK(std::abs(callHook(kMockMaxPickRange, nullptr) - 12.7f) < 1e-4);

    // 7. Clamped slider input stays in range (cap is 64 extra blocks).
    pl::modmenu::g_lastModule.onConfigChanged("reachcontrol.main", "blockReach", "99");
    CHECK(callHook(kMockMaxPickRange, nullptr) == 6.7f + 64.0f);
    // A glitchy slider payload keeps the current setting (no clamping of the
    // previous value, no accidental resets).
    pl::modmenu::g_lastModule.onConfigChanged("reachcontrol.main", "blockReach", "junk");
    CHECK(callHook(kMockMaxPickRange, nullptr) == 6.7f + 64.0f);
    pl::modmenu::g_lastModule.onConfigChanged("reachcontrol.main", "blockReach", "2");

    // 8. Persisted value reflects the callback.
    {
        FILE* f = std::fopen((root + "/config/reach_control.json").c_str(), "rb");
        CHECK(f != nullptr);
        if (f) {
            std::string text;
            char buf[256];
            size_t n;
            while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) text.append(buf, n);
            std::fclose(f);
            CHECK(text.find("\"blockReach\": 2") != std::string::npos);
            CHECK(text.find("entity") == std::string::npos);
        }
    }

    // 9. Unload removes every hook and the menu module.
    CHECK(unload());
    CHECK(countGameHooks() == 0);
    CHECK(!pl::modmenu::g_moduleRegistered);

    if (g_failures == 0) {
        std::puts("lifecycle tests passed");
        return 0;
    }
    std::printf("%d failure(s)\n", g_failures);
    return 1;
}
