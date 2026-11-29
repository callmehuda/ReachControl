#!/bin/sh
# Run the host test suite: unit tests for the pure logic plus the lifecycle
# integration test that loads the real Mod.cpp against a mock preloader.
set -e
cd "$(dirname "$0")/.."
PL=${PL:-.deps/preloader-android/include}
[ -f "$PL/pl/memory/Hook.hpp" ] || { echo "Set PL to preloader-android's include folder" >&2; exit 1; }
OUT=${OUT:-build}
mkdir -p "$OUT"

echo "== unit tests =="
c++ -std=c++20 -O2 -Wall -Wextra -Isrc tests/host_test.cpp -o "$OUT/host_test"
"$OUT/host_test"

echo "== lifecycle tests =="
# 1. The mod itself, compiled for the host against the stub headers. The
#    preloader symbols it references are defined by the test driver.
c++ -std=c++20 -O2 -Wall -Wextra -shared -fPIC -fvisibility=hidden \
    -I"$PL" -Isrc -Itests/stubs \
    src/Mod.cpp -o "$OUT/libReachControl_host.so"
# 2. The driver: defines the mock preloader + dlopen interposition. The mod's
#    dlopen/dlsym calls bind to the driver through the global scope.
c++ -std=c++20 -O2 -Wall -Wextra -rdynamic \
    -I"$PL" -Isrc -Itests \
    tests/host_lifecycle_test.cpp -o "$OUT/host_lifecycle_test" -ldl
"$OUT/host_lifecycle_test" "$OUT/libReachControl_host.so"
