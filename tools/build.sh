#!/bin/sh
# Build libReachControl.so for arm64-v8a with the Android NDK.
#
#   NDK - Android NDK folder (r28c tested). PL - preloader-android's include
#   folder (github.com/LiteLDev/preloader-android). CI checks it out into
#   .deps/preloader-android inside the repository; run both scripts from the
#   repo root or pass NDK/PL explicitly.
set -e
NDK=${NDK:-${ANDROID_NDK_HOME:-}}
PL=${PL:-.deps/preloader-android/include}
[ -d "$NDK/toolchains/llvm" ] || { echo "Set NDK to an Android NDK folder (r28c)" >&2; exit 1; }
[ -f "$PL/pl/memory/Hook.hpp" ] || { echo "Set PL to preloader-android's include folder" >&2; exit 1; }
BIN=$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin
OUT=${OUT:-build}
mkdir -p "$OUT"

# Link-time stand-in for libpreloader.so; the launcher's real library supplies
# the symbols at runtime. Same soname keeps the DT_NEEDED entry correct.
CXX="$BIN/clang++ --target=aarch64-linux-android28"
$CXX -std=c++20 -fPIC -shared -O2 -I"$PL" -Wl,-soname,libpreloader.so \
    -o "$OUT/libpreloader.so" stub/preloader_stub.cpp

$CXX -std=c++20 -fPIC -shared -O2 -Wall -Wextra -Wno-unused-parameter \
    -fvisibility=hidden -fvisibility-inlines-hidden -ffunction-sections -fdata-sections \
    -I"$PL" -Isrc src/Mod.cpp -o "$OUT/libReachControl.so" \
    -L"$OUT" -lpreloader -llog -static-libstdc++ \
    -Wl,--gc-sections -Wl,--exclude-libs,ALL -Wl,-z,max-page-size=16384 \
    -Wl,--no-undefined -Wl,-soname,libReachControl.so

"$BIN/llvm-strip" --strip-unneeded "$OUT/libReachControl.so"
ls -la "$OUT/libReachControl.so"
