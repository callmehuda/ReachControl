// Pure, host-testable logic for Reach Control: configuration parsing,
// serialization and the reach math. No Android dependencies, so the same
// code paths run in host unit tests and on device.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <string_view>

namespace reach {

// The block slider is whole-block only: 0 - 64 extra blocks, integers.
constexpr int kMaxExtra = 64;
constexpr int kDefaultExtra = 2;

struct Config {
    bool enabled = true;
    int blockReach = kDefaultExtra;  // extra blocks for block interaction
};

inline int clampBlocks(long v) {
    return static_cast<int>(std::min(std::max(v, 0L), static_cast<long>(kMaxExtra)));
}

// Parses one slider value as delivered by the Mod Menu or stored in the
// config file. The value is rounded to the nearest whole block and clamped
// to [0, kMaxExtra]; anything that is not a finite number keeps the previous
// value, so a transport glitch never resets the current setting.
inline int parseBlocks(std::string_view value, int fallback) {
    const size_t start = value.find_first_not_of(" \t");
    if (start == std::string_view::npos) return fallback;
    const size_t end = value.find_last_not_of(" \t");
    const std::string text(value.substr(start, end - start + 1));
    const char* s = text.c_str();
    char* stop = nullptr;
    const double parsed = std::strtod(s, &stop);
    if (stop == s || !std::isfinite(parsed)) return fallback;
    while (*stop == ' ' || *stop == '\t') ++stop;
    if (*stop != '\0') return fallback;  // trailing junk
    return clampBlocks(std::lround(parsed));
}

// Applies one Mod Menu / config-file value. Unknown keys are ignored;
// `enabled` accepts true/false and 1/0.
inline void applyValue(Config& cfg, const std::string& key, std::string_view value) {
    if (key == "enabled") {
        cfg.enabled = value == "true" || value == "1";
    } else if (key == "blockReach") {
        cfg.blockReach = parseBlocks(value, cfg.blockReach);
    }
}

inline std::string serializeConfig(const Config& cfg) {
    char buf[96];
    std::snprintf(buf, sizeof buf, "{\"enabled\": %s, \"blockReach\": %d}\n",
                  cfg.enabled ? "true" : "false", cfg.blockReach);
    return buf;
}

// Scanner for the known keys in the config JSON. No JSON dependency, bounded
// to avoid runaway scans on corrupt files; returns false when no key could
// be extracted at all.
inline bool parseConfigText(std::string_view text, Config& cfg) {
    bool any = false;
    for (const char* key : {"enabled", "blockReach"}) {
        const std::string needle = std::string("\"") + key + "\"";
        const size_t i = text.find(needle);
        if (i == std::string::npos) continue;
        const size_t c = text.find(':', i + needle.size());
        if (c == std::string::npos) continue;
        const size_t j = text.find_first_not_of(" \t\r\n", c + 1);
        if (j == std::string::npos) continue;
        size_t k = j;
        while (k < text.size() && text[k] != ',' && text[k] != '}' && text[k] != '\n') ++k;
        applyValue(cfg, key, text.substr(j, k - j));
        any = true;
    }
    return any;
}

// The detour math: extend the engine's block range by the configured extra
// amount. Inactive or zero -> pass the vanilla value through untouched.
inline float scale(float base, bool active, int extra) {
    if (!active || extra <= 0) return base;
    const float out = base + static_cast<float>(extra);
    return std::isfinite(out) ? out : base;
}

}  // namespace reach
