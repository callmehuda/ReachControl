// Reach Control for LeviLauncher - native client-side mod for Minecraft
// Bedrock 1.26.62.1 (arm64), a native port of the "Reach Control" Fabric mod.
//
// The original Fabric mod extended the players' BLOCK_INTERACTION_RANGE on
// every server tick. This port does the same inside the Bedrock client: the
// engine's block range getters are hooked so every block distance check sees
// a larger range. The Mod Menu exposes one whole-block slider (0 - 64 extra
// blocks), applied live and persisted.
//
// Layout of this file:
//   1. state & config      - settings, persistence, status file
//   2. game bindings       - signatures and sanity words
//   3. detours             - hooked range getters
//   4. setup & teardown    - resolution, hook installation, dlopen wait
//   5. Mod Menu            - module + slider
//   6. Preloader lifecycle - PLMod_Load/Enable/Disable/Unload
#include <android/log.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <jni.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

#include "pl/ModMenu.hpp"
#include "pl/memory/Hook.hpp"
#include "pl/memory/Signature.hpp"
#include "reach_logic.hpp"

#define RC_EXPORT extern "C" __attribute__((visibility("default")))
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, "ReachControl", __VA_ARGS__)
#define LOGW(...) __android_log_print(ANDROID_LOG_WARN, "ReachControl", __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, "ReachControl", __VA_ARGS__)

// Preloader's C lifecycle ABI (LiteLDev/preloader-android src/pl/legacy/LegacyMod.h).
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

namespace {

// ===================================================================== state
// NOTE: the Mod Menu module deliberately declares NO mod_id. The preloader
// validates a declared mod_id against the owning lifecycle mod id, which is
// the mod's on-disk folder name and can differ from any hardcoded value
// (e.g. "ReachControl" vs "reachcontrol"), rejecting the registration. An
// empty mod_id is auto-filled with the real owner at registration time.
constexpr char kVersion[] = "1.0.0";
reach::Config g_cfg;
std::string g_modRoot;
std::string g_statusPath;
std::atomic<bool> g_active{false};
std::atomic<bool> g_wantEnabled{false};
std::atomic<int> g_blockExtra{reach::kDefaultExtra};
bool g_hooked = false;
bool g_menuRegistered = false;

void status(const char* line, bool truncate = false) {
    if (g_statusPath.empty()) return;
    if (FILE* f = std::fopen(g_statusPath.c_str(), truncate ? "wb" : "ab")) {
        std::fputs(line, f);
        std::fputc('\n', f);
        std::fclose(f);
    }
}

// ================================================================ 1. config
std::string configPath() { return g_modRoot + "/config/reach_control.json"; }

void saveConfig() {
    if (g_modRoot.empty()) return;
    // Root normally exists (launcher-provided); create both levels defensively.
    ::mkdir(g_modRoot.c_str(), 0775);
    const std::string dir = g_modRoot + "/config";
    ::mkdir(dir.c_str(), 0775);
    FILE* f = std::fopen(configPath().c_str(), "wb");
    if (!f) {
        LOGW("cannot write config: errno=%d", errno);
        return;
    }
    const std::string text = reach::serializeConfig(g_cfg);
    std::fwrite(text.data(), 1, text.size(), f);
    std::fclose(f);
}

void loadConfig() {
    if (g_modRoot.empty()) return;
    std::string text;
    if (FILE* f = std::fopen(configPath().c_str(), "rb")) {
        char buf[512];
        size_t n;
        while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) text.append(buf, n);
        std::fclose(f);
    } else {
        saveConfig();  // first run: write the defaults
        return;
    }
    reach::parseConfigText(text, g_cfg);
}

void syncActive() {
    g_active.store(g_hooked && g_cfg.enabled && g_wantEnabled.load(std::memory_order_relaxed),
                   std::memory_order_release);
}

// ========================================================== 2. game bindings
// Game bindings for Minecraft Bedrock 1.26.62.1 (build id
// c60fa32908019eecae39ebfe7bac5755dc35cde2, internal version string
// "1.26.62.01_RC0"), documented in docs/BINDINGS.md.
//
// Both getters feed every block interaction validator and the client pick
// ray. The signature includes the preceding ldp/ret pair because the same
// code sequence also exists verbatim as the fallback tail of the mode
// getter; the prefix makes the whole window unique. +8 lands on the function.
struct Binding {
    const char* name;
    const char* pattern;   // IDA-style, verified unique in the target binary
    size_t bodyDelta;      // sig match -> function entry, in bytes
    // Words that must appear at fixed offsets after bodyDelta; they encode
    // the semantic range constants, so a match with wrong words is not ours.
    size_t checkOffset[2];
    uint32_t checkWord[2];
};

constexpr Binding kBindings[] = {
    {"maxPickRange",
     "fd 7b c1 a8 c0 03 5f d6 fd 7b bf a9 fd 03 00 91 00 04 40 f9 ?? ?? ?? ?? "
     "c8 cc 8c 52 00 10 25 1e 1f 00 00 72 c8 1a a8 72 01 01 27 1e 00 1c 21 1e "
     "fd 7b c1 a8 c0 03 5f d6",
     8,
     {0x10, 0x1c},
     {0x528CCCC8U, 0x72A81AC8U}},  // mov w8,#0x6666 / movk w8,#0x40d6
    {"interactionRangeMode",
     "28 00 40 b9 1f 05 00 71 ?? ?? ?? ?? 1f 0d 00 71 ?? ?? ?? ?? 68 66 86 52 "
     "68 16 a8 72 00 01 27 1e c0 03 5f d6 c8 cc 8c 52 c8 16 a8 72 00 01 27 1e",
     0,
     {0x14, 0x18},
     {0x52866668U, 0x72A81668U}},  // mov w8,#0x3333 / movk w8,#0x40b3
};
constexpr int kBindingCount = 2;

uintptr_t g_addr[kBindingCount] = {};

// Function types: both are tiny float getters taking `this`.
using RangeFn = float (*)(void* self);

// ================================================================ 3. detours
inline float apply(float base) {
    return reach::scale(base, g_active.load(std::memory_order_relaxed),
                        g_blockExtra.load(std::memory_order_relaxed));
}

RangeFn origMaxPickRange = nullptr;
RangeFn origInteractionRangeMode = nullptr;

float maxPickRangeDetour(void* self) { return apply(origMaxPickRange(self)); }
float interactionRangeModeDetour(void* self) { return apply(origInteractionRangeMode(self)); }

// ====================================================== 4. setup & teardown
bool wordsMatch(uintptr_t addr, const Binding& b) {
    const uint32_t w0 = *reinterpret_cast<const volatile uint32_t*>(addr + b.checkOffset[0]);
    const uint32_t w1 = *reinterpret_cast<const volatile uint32_t*>(addr + b.checkOffset[1]);
    return w0 == b.checkWord[0] && w1 == b.checkWord[1];
}

bool install(int index, void* detour, RangeFn* original) {
    const Binding& b = kBindings[index];
    void* target = reinterpret_cast<void*>(g_addr[index]);
    if (!target) return false;
    const int rc = pl::memory::hook(target, detour, reinterpret_cast<void**>(original),
                                    pl::memory::HookPriority::Normal);
    if (rc != 0) {
        LOGE("hook failed for %s (rc=%d)", b.name, rc);
        status((std::string("Hook failed: ") + b.name).c_str());
        return false;
    }
    LOGI("hooked %s at %p", b.name, target);
    return true;
}

bool setup() {
    std::vector<std::string> patterns;
    patterns.reserve(kBindingCount);
    for (const Binding& b : kBindings) patterns.emplace_back(b.pattern);

    const auto found = pl::memory::resolveSignatures(
        std::span<const std::string>(patterns.data(), patterns.size()),
        "libminecraftpe.so");

    for (int i = 0; i < kBindingCount; ++i) {
        const Binding& b = kBindings[i];
        const auto it = found.find(patterns[i]);
        g_addr[i] = it == found.end() ? 0 : it->second + b.bodyDelta;
        if (!g_addr[i] || !wordsMatch(g_addr[i], b)) {
            LOGE("binding not found in this game version: %s", b.name);
            status((std::string("Not found in this game version: ") + b.name).c_str());
            status("Unsupported Minecraft version. Reach Control needs Minecraft "
                   "Bedrock 1.26.62.1 (arm64). Reach changes stay off.");
            return false;
        }
    }

    bool all = true;
    all &= install(0, reinterpret_cast<void*>(&maxPickRangeDetour), &origMaxPickRange);
    all &= install(1, reinterpret_cast<void*>(&interactionRangeModeDetour),
                   &origInteractionRangeMode);
    if (!all) status("Hooks NOT installed - Reach Control stays off.");
    return all;
}

// The game library is usually loaded after preload-native mods, so setup waits
// for dlopen("libminecraftpe.so") the same way the other LeviLauncher mods do.
std::mutex g_setupMutex;
bool g_setupDone = false;
thread_local bool t_inSetup = false;
using DlopenFn = void* (*)(const char*, int);
DlopenFn g_dlopenOrig = nullptr;

bool gameProcess() {
    char cmd[256] = {};
    const int fd = ::open("/proc/self/cmdline", O_RDONLY);
    if (fd < 0) return true;
    const ssize_t n = ::read(fd, cmd, sizeof cmd - 1);
    ::close(fd);
    if (n <= 0) return true;
    return !std::strcmp(cmd, "org.levimc.launcher") ||
           !std::strcmp(cmd, "org.levimc.launcher:minecraft") ||
           !std::strcmp(cmd, "com.mojang.minecraftpe");
}

void trySetup() {
    std::lock_guard<std::mutex> lock(g_setupMutex);
    if (g_setupDone) return;
    const bool outer = !t_inSetup;
    t_inSetup = true;
    if (gameProcess()) {
        void* mc = dlopen("libminecraftpe.so", RTLD_NOW | RTLD_NOLOAD);
        if (mc) {
            dlclose(mc);
            g_setupDone = true;
            g_hooked = setup();
            LOGI("%s", g_hooked ? "hooks installed" : "hooks not installed");
            status(g_hooked ? "Hooks installed. Load a world and adjust the slider "
                            "in Mod Menu."
                            : "Hooks NOT installed - reach changes are off.");
            syncActive();
        }
    }
    if (outer) t_inSetup = false;
}

void* dlopenDetour(const char* filename, int flags) {
    void* handle = g_dlopenOrig ? g_dlopenOrig(filename, flags) : nullptr;
    if (handle && filename && !t_inSetup && std::strstr(filename, "libminecraftpe.so"))
        trySetup();
    return handle;
}

bool installDlopenHook() {
    void* sym = dlsym(RTLD_DEFAULT, "dlopen");
    if (!sym) return false;
    const int rc = pl::memory::hook(sym, reinterpret_cast<void*>(&dlopenDetour),
                                    reinterpret_cast<void**>(&g_dlopenOrig),
                                    pl::memory::HookPriority::Normal);
    if (rc != 0) LOGW("dlopen hook failed (rc=%d); falling back to Enable-time probe", rc);
    return rc == 0;
}

bool removeHooks() {
    void* detours[kBindingCount] = {
        reinterpret_cast<void*>(&maxPickRangeDetour),
        reinterpret_cast<void*>(&interactionRangeModeDetour),
    };
    bool ok = true;
    for (int i = 0; i < kBindingCount; ++i) {
        void* target = reinterpret_cast<void*>(g_addr[i]);
        if (!target) continue;
        if (!pl::memory::unhook(target, detours[i])) {
            LOGE("unhook failed for target %p", target);
            ok = false;
        }
    }
    return ok;
}

// ============================================================ 5. Mod Menu
void registerModMenu() {
    // Registered synchronously from PLMod_Enable so the preloader attributes
    // the module to this mod (mod_id left empty on purpose, see the state
    // section above). One whole-block slider, pre-filled with the persisted
    // value so it survives restarts; changes apply live.
    g_menuRegistered = pl::modmenu::ModuleBuilder("reachcontrol.main", "Reach Control")
        .description("Native port of the Reach Control Fabric mod. Adds extra "
                     "blocks to your block interaction range. Set any range "
                     "you like with a whole number slider, up to +64 blocks. "
                     "Applies immediately in game.")
        .defaultEnabled(g_cfg.enabled)
        .onToggle([](std::string_view, bool on) {
            g_cfg.enabled = on;
            syncActive();
            saveConfig();
            status(on ? "Reach Control enabled." : "Reach Control disabled.");
        })
        .onConfigChanged([](std::string_view, std::string_view key,
                            std::string_view value) {
            reach::applyValue(g_cfg, std::string(key), value);
            g_blockExtra.store(g_cfg.blockReach, std::memory_order_relaxed);
            saveConfig();
            char line[96];
            std::snprintf(line, sizeof line, "Settings: +%d blocks.", g_cfg.blockReach);
            status(line);
        })
        .config("blockReach", "Block Reach", pl::modmenu::ConfigType::SliderInt,
                std::to_string(g_cfg.blockReach), "0", "64")
        .registerModule();
    if (!g_menuRegistered) LOGW("Mod Menu registration failed");
    else LOGI("Mod Menu module registered");
}

}  // namespace

// ================================================== 6. Preloader lifecycle
RC_EXPORT bool PLMod_Load(JavaVM*, const PLModInfo* info) {
    const char* root = info ? info->mod_root_path : nullptr;
    if (root && *root) {
        g_modRoot = root;
        g_statusPath = std::string(root) + "/status.txt";
    }
    char line[128];
    std::snprintf(line, sizeof line, "Reach Control %s for Minecraft 1.26.62.1",
                  kVersion);
    status(line, true);
    loadConfig();
    g_blockExtra.store(g_cfg.blockReach, std::memory_order_relaxed);
    LOGI("loaded (block +%d, enabled=%d)", g_cfg.blockReach, g_cfg.enabled ? 1 : 0);
    // Preload-native mods run before the game library; watch for its dlopen.
    installDlopenHook();
    trySetup();  // no-op when the game lib is not mapped yet
    return true;
}

RC_EXPORT bool PLMod_Enable() {
    g_wantEnabled.store(true, std::memory_order_release);
    registerModMenu();
    if (!g_setupDone) trySetup();
    syncActive();
    status(g_active.load(std::memory_order_acquire)
               ? "Active."
               : "Waiting for the Minecraft library...");
    return true;
}

RC_EXPORT bool PLMod_Disable() {
    g_wantEnabled.store(false, std::memory_order_release);
    g_active.store(false, std::memory_order_release);
    if (g_menuRegistered) {
        pl::modmenu::unregisterModule("reachcontrol.main");
        g_menuRegistered = false;
    }
    status("Disabled.");
    return true;
}

RC_EXPORT bool PLMod_Unload() {
    PLMod_Disable();
    if (g_hooked) {
        g_setupDone = false;
        g_hooked = false;
        if (!removeHooks()) return false;
    }
    return true;
}
