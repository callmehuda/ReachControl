# Reach Control

Native port of the **Reach Control** Fabric mod (`reachcontrol-1.0.0.jar` by
kazufuji04) as a [LeviLauncher](https://github.com/LiteLDev) native mod for
**Minecraft Bedrock 1.26.62.1** (Android, arm64).

Makes survival easier by letting you reach blocks from further away:

* Place & break blocks from further away
* Fully configurable through the LeviLauncher Mod Menu (v1.0.0):
  * **Block Reach** — one whole-number slider, 0 – 64 extra blocks
    (integer steps, no decimals)
  * Everything applies live in game and persists across restarts.
    Default matches the original mod (2 extra blocks).

## Install

1. Build or download `ReachControl.levipack` (see Releases).
2. Import it into LeviLauncher and enable the mod.
3. Requires Minecraft Bedrock **1.26.62.1** (`1.26.62.01_RC0`, arm64). Other
   builds fail signature resolution and the mod stays inert with a message in
   `status.txt`.

## How it works

The original Fabric mod added transient `ADD_VALUE` modifiers to the
`BLOCK_INTERACTION_RANGE` attribute on every server tick. The native port
hooks the two engine block-range getters the Bedrock client uses for the same
checks (`GameMode::maxPickRange` and the per-mode interaction range getter),
so every block distance check and the client pick ray see the larger range.
Block-only by design: entity targeting stays vanilla. Details, verified
addresses and signatures: [docs/BINDINGS.md](docs/BINDINGS.md).

Settings persist in `<mod folder>/config/reach_control.json`; diagnostics land
in `<mod folder>/status.txt`.

## Build

Requires the Android NDK (r28c tested) and the
[preloader-android](https://github.com/LiteLDev/preloader-android) headers:

```sh
cd ReachControl
export NDK=/path/to/android-ndk-r28c
export PL=/path/to/preloader-android/include
sh tools/build.sh          # -> build/libReachControl.so
python3 tools/package.py   # -> build/ReachControl.levipack
```

Offline binding check against a game library (optional but recommended when
rebinding to another Minecraft build):

```sh
python3 tools/verify_bindings.py /path/to/libminecraftpe.so
```

## Testing

Host test suite (no device required):

```sh
export PL=/path/to/preloader-android/include
sh tools/test_host.sh
```

* `tests/host_test.cpp` — unit tests for the config parser/serializer and the
  reach scale math (clamping to the 64-block cap, whole-block rounding,
  corrupt configs, NaN/inf handling).
* `tests/host_lifecycle_test.cpp` — integration test that compiles the real
  `src/Mod.cpp` for the host against a mock preloader, maps the genuine
  1.26.62.1 getter bytes at their true virtual addresses, and drives the whole
  lifecycle: `PLMod_Load` → signature resolution → hook installation → Mod
  Menu slider callback → detour math (6.7 + 4 = 10.7, clamped and glitchy
  input) → persistence → `PLMod_Unload` unhooks everything.

On-device checks: the mod logs every hook address and writes `status.txt`; if
a signature or constant check fails it reports the exact binding that did not
match and stays inert.

## GitHub Actions

Every push to `main`, every pull request and every `v*` tag runs
`.github/workflows/build.yml`: it resolves the pinned preloader-android
headers, installs the NDK, builds `libReachControl.so`, packages
`ReachControl.levipack`, checks the ELF, and uploads both files as artifacts.
A GitHub release with both assets is published automatically when a `v*` tag
is pushed, or when a push to `main` contains `[release]` in its commit
message (the tag comes from `manifest.json`).

## License

MIT — see [LICENSE](LICENSE). The original Reach Control Fabric mod is also
MIT licensed by kazufuji04; this port only reimplements the documented
behavior and shares no code with it.
