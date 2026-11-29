// Host unit tests for Reach Control's pure logic (src/reach_logic.hpp).
// Built and run by the CI workflow and locally with any C++20 compiler:
//   c++ -std=c++20 -O2 -Wall -Wextra -Isrc tests/host_test.cpp -o host_test && ./host_test
#include "reach_logic.hpp"

#include <cassert>
#include <cmath>
#include <cstdio>
#include <string>

using namespace reach;

static void testDefaults() {
    Config cfg;
    assert(cfg.enabled);
    assert(cfg.blockReach == 2);
    assert(kDefaultExtra == 2 && kMaxExtra == 64);
}

static void testRoundTrip() {
    Config cfg;
    cfg.enabled = false;
    cfg.blockReach = 4;
    const std::string text = serializeConfig(cfg);
    Config parsed;
    assert(parseConfigText(text, parsed));
    assert(!parsed.enabled);
    assert(parsed.blockReach == 4);
}

static void testClamping() {
    Config cfg;
    applyValue(cfg, "blockReach", "100");
    assert(cfg.blockReach == kMaxExtra);   // above the cap -> clamped
    applyValue(cfg, "blockReach", "-1");
    assert(cfg.blockReach == 0);           // below zero -> clamped
    applyValue(cfg, "blockReach", "64");
    assert(cfg.blockReach == 64);          // exactly the cap stays
    // Fabric default: 2 extra blocks.
    applyValue(cfg, "blockReach", "2.0");
    assert(cfg.blockReach == 2);
}

// The slider is whole-block only: fractional input rounds to the nearest
// integer (half away from zero) before it is stored.
static void testIntegerRounding() {
    Config cfg;
    applyValue(cfg, "blockReach", "3.4");
    assert(cfg.blockReach == 3);
    applyValue(cfg, "blockReach", "3.5");
    assert(cfg.blockReach == 4);
    applyValue(cfg, "blockReach", "7.49");
    assert(cfg.blockReach == 7);
    applyValue(cfg, "blockReach", "0.5");
    assert(cfg.blockReach == 1);
    applyValue(cfg, "blockReach", "-0.5");
    assert(cfg.blockReach == 0);           // rounds to -1, clamps to 0
    // The serializer never emits decimals either.
    cfg.blockReach = 8;
    const std::string text = serializeConfig(cfg);
    assert(text.find("8") != std::string::npos);
    assert(text.find(".0") == std::string::npos && text.find(".5") == std::string::npos);
}

static void testEnabledParsing() {
    Config cfg;
    applyValue(cfg, "enabled", "true");
    assert(cfg.enabled);
    applyValue(cfg, "enabled", "false");
    assert(!cfg.enabled);
    applyValue(cfg, "enabled", "1");
    assert(cfg.enabled);
    applyValue(cfg, "enabled", "0");
    assert(!cfg.enabled);
}

static void testGarbageValuesKeepBounds() {
    Config cfg;
    // Invalid input never changes the setting: garbage, half typed text and
    // non-finite numbers all keep the current value.
    applyValue(cfg, "blockReach", "garbage");
    assert(cfg.blockReach == kDefaultExtra);
    applyValue(cfg, "blockReach", "nan");
    assert(cfg.blockReach == kDefaultExtra);
    applyValue(cfg, "blockReach", "inf");
    assert(cfg.blockReach == kDefaultExtra);
    applyValue(cfg, "blockReach", "-inf");
    assert(cfg.blockReach == kDefaultExtra);
    applyValue(cfg, "unknown", "42");
    assert(cfg.blockReach == kDefaultExtra);  // unknown keys ignored
    // A valid value still wins afterwards.
    applyValue(cfg, "blockReach", "10");
    assert(cfg.blockReach == 10);
}

static void testSliderTransport() {
    Config cfg;
    cfg.blockReach = 3;
    // Whitespace is tolerated on the slider transport path; fractional
    // values still land on whole blocks.
    applyValue(cfg, "blockReach", "  7.25  ");
    assert(cfg.blockReach == 7);
    // Garbage and trailing junk keep the previous value.
    cfg.blockReach = 5;
    applyValue(cfg, "blockReach", "");
    assert(cfg.blockReach == 5);
    applyValue(cfg, "blockReach", "   ");
    assert(cfg.blockReach == 5);
    applyValue(cfg, "blockReach", "-");
    assert(cfg.blockReach == 5);
    applyValue(cfg, "blockReach", "2.");   // "2." is a complete valid float
    assert(cfg.blockReach == 2);           // per C grammar; harmless
    cfg.blockReach = 5;
    applyValue(cfg, "blockReach", "12abc");
    assert(cfg.blockReach == 5);
    applyValue(cfg, "blockReach", "inf");
    assert(cfg.blockReach == 5);
    // The retired entity/text/preset keys are plain unknown keys now.
    applyValue(cfg, "entityReach", "9");
    applyValue(cfg, "blockExact", "7.5");
    applyValue(cfg, "presetFar", "apply");
    assert(cfg.blockReach == 5);
    // In-bounds values pass through.
    applyValue(cfg, "blockReach", "9");
    assert(cfg.blockReach == 9);
}

static void testCorruptConfigBounded() {
    Config cfg;
    // No recognizable keys at all: parse reports failure, config untouched.
    assert(!parseConfigText("this is not json at all ::::", cfg));
    // Truncated but with one full key: parses that key only (and rounds
    // fractional values to whole blocks).
    Config cfg2;
    assert(parseConfigText("{\"blockReach\": 1.5", cfg2));
    assert(cfg2.blockReach == 2);
    // Long garbage line must not loop forever (bounded scan).
    std::string huge(200000, '"');
    Config cfg3;
    parseConfigText(huge, cfg3);
}

static void testScale() {
    assert(scale(6.7f, false, 4) == 6.7f);   // inactive: untouched
    assert(scale(6.7f, true, 0) == 6.7f);    // zero extra: untouched
    assert(scale(6.7f, true, 2) == 8.7f);    // base + extra
    assert(scale(12.0f, true, 6) == 18.0f);
    assert(scale(6.7f, true, 64) == 70.7f);  // full-cap reach
    assert(std::isfinite(scale(1e30f, true, kMaxExtra)));
}

static void testSerialization() {
    Config cfg;
    cfg.blockReach = 7;
    Config parsed;
    assert(parseConfigText(serializeConfig(cfg), parsed));
    assert(parsed.blockReach == 7);
    assert(serializeConfig(cfg).find("blockReach\": 7") != std::string::npos);
    // No entity key is written anymore.
    assert(serializeConfig(cfg).find("entity") == std::string::npos);
}

int main() {
    testDefaults();
    testRoundTrip();
    testClamping();
    testIntegerRounding();
    testEnabledParsing();
    testGarbageValuesKeepBounds();
    testSliderTransport();
    testCorruptConfigBounded();
    testScale();
    testSerialization();
    std::puts("host tests passed");
    return 0;
}
