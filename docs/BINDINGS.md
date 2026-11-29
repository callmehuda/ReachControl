# Game bindings (Minecraft Bedrock 1.26.62.1, arm64)

Reach Control is a native LeviLauncher (Preloader `preload-native`) mod. It
hooks two tiny block-range getters inside `libminecraftpe.so` so that every
block distance check and the client pick ray see a larger range. Block-only
by design: entity targeting stays vanilla. This document records the
reverse-engineered bindings for
**Minecraft 1.26.62.1** (internal version string `1.26.62.01_RC0`, ELF build id
`c60fa32908019eecae39ebfe7bac5755dc35cde2`, SHA-256
`4de40e1dcbbca6d4773af57fa6753afd991b95878bc5d51dcceaebf0d65283d8`).

## How the original Fabric mod works

`reachcontrol-1.0.0.jar` registers a `ServerTickEvents.END_SERVER_TICK`
callback that applies transient `ADD_VALUE` attribute modifiers to the
`BLOCK_INTERACTION_RANGE` and `ENTITY_INTERACTION_RANGE` attributes of every
`ServerPlayer`. Both amounts come from the config (`blockReachInt` /
`entityReachInt`, `BoundedDiscrete(min=0, max=60)`, divided by 10 → 0.0 - 6.0
extra blocks, default 20/10 = 2.0).

## What the native port hooks

The Bedrock client implements the same reach semantics with tiny `GameMode`
getter leaf functions; their bodies encode the range constants (`movz/movk` +
`fmov` immediates), which is what the signatures pin. Two are hooked; the
third is documented for completeness but left untouched:

| Binding | VA in 1.26.62.1 | Returns (vanilla) | Used by the game for |
| --- | --- | --- | --- |
| `GameMode::maxPickRange` | `0x100a0dfc` | `12.0` with a build ability, else `6.7` | block pick raycast length and every block interaction validator, the entity attack range validation (distance vs `maxPickRange` in the `ItemUseInventoryTransaction` handling), and the client pick ray length |
| `GameMode::maxPickRangeWithWiggle` (NOT hooked) | `0x100a0e2c` | `144.0` with the same ability, else `44.89` (**squared** radii: `12^2` / `6.7^2`) | client-side actor selection around the aimed block (compared against a squared actor-to-block distance) |
| mode range getter (`GameMode` vtable slot 11 target) | `0x100a0d98` | `5.7` for mode `1`, `5.6` for mode `3`, else the `maxPickRange` pair | per-mode interaction range lookups |

## How the extra range is applied

* The **block slider** value is added to both hooked getters, so every block
  interaction validator and the client pick ray see `vanilla + extra`.
  With `extra = 0` (or the module toggled off) the vanilla values pass
  through bit-exact.
* The setting is a whole block: the Mod Menu uses `SliderInt`, values are
  rounded to the nearest integer on arrival and serialized without decimals.
* An earlier revision also had an entity slider that extended
  `maxPickRangeWithWiggle`; it never worked reliably (the getter holds a
  squared radius, and Bedrock routes entity validation through the same
  `maxPickRange` the block validators use), so it was removed and entity
  targeting stays vanilla.

As with the original mod, the counterpart (a Bedrock server for remote
servers) still applies its own limits; in local worlds and on servers that
accept the client's interactions the extra range is fully effective, mirroring
the attribute-based Fabric mod on vanilla Java servers.

## Signatures

The patterns are generated from the exact function bodies and verified to
resolve **exactly once** in the target library (see
`tools/verify_bindings.py`). Branch immediates are wildcarded (`??`); the
semantic float constants stay fixed:

* `maxPickRange` — the signature includes the preceding `ldp x29,x30,[sp],#0x10`
  / `ret` pair and matches at `0x100a0df4`; the function body starts `+8`
  bytes later. The same instruction sequence exists verbatim as the fallback
  tail of the mode getter (`0x100a0dcc`), so the prefix is required.
* `interactionRangeMode` — matches at `0x100a0d98` directly.

In addition to signature resolution, the mod verifies two fixed constant words
per getter at load time (for example `movk w8, #0x40d6` in `maxPickRange`,
which is the upper half of the `6.7f` constant). If any binding or constant
check fails, the mod logs the reason, writes it to its `status.txt`, and stays
inert.

## Version gating

`manifest.json` declares `minecraft_versions: ["1.26.62*"]`. Signatures are
byte-pinned to the 1.26.62.1 function bodies; other builds are expected to
fail resolution, in which case the mod reports "Unsupported Minecraft
version" and does not install hooks.
