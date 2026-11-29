#!/usr/bin/env python3
"""Offline verification of ReachControl's game bindings.

Usage:
    python3 tools/verify_bindings.py /path/to/libminecraftpe.so

Checks that each signature in src/Mod.cpp resolves exactly once in the given
game library, at the documented virtual address, and that the semantic range
constant words are present at their fixed offsets. Run this whenever rebinding
to a new Minecraft build; the same checks run in-process at load time.
"""
import json
import re
import struct
import sys
from pathlib import Path

# (name, sig_va, body_delta, [(offset, expected_word), ...])
EXPECTED = {
    "maxPickRange": (0x100A0DF4, 8, [(0x10, 0x528CCCC8), (0x1C, 0x72A81AC8)]),
    "interactionRangeMode": (0x100A0D98, 0, [(0x14, 0x52866668), (0x18, 0x72A81668)]),
}


def parse(pattern):
    tokens = pattern.split()
    n = len(tokens)
    fixed = {}
    for i, t in enumerate(tokens):
        if "?" not in t:
            fixed[i] = int(t, 16)
    return fixed, n


def find(data, base, fixed, n, limit=8):
    hits = []
    keys = sorted(fixed.items())
    for i in range(0, len(data) - n + 1):
        for idx, val in keys:
            if data[i + idx] != val:
                break
        else:
            hits.append(base + i)
            if len(hits) >= limit:
                break
    return hits


def main(path_str):
    path = Path(path_str)
    data = path.read_bytes()
    src = (Path(__file__).resolve().parent.parent / "src" / "Mod.cpp").read_text()
    # {"name", "seg1" "seg2" ...} concatenated string literals (hex/?? only)
    sigs = {}
    for m in re.finditer(r'\{"(\w+)",\s*((?:"[0-9a-f? ]+"(?:\s*"[0-9a-f? ]+")*))', src):
        segs = re.findall(r'"([0-9a-f? ]+)"', m.group(2))
        sigs[m.group(1)] = " ".join(s.strip() for s in segs).strip()
    assert set(sigs) == set(EXPECTED), f"signature names mismatch: {sorted(sigs)} vs {sorted(EXPECTED)}"
    ok = True
    for name, pattern in sigs.items():
        sig_va, delta, checks = EXPECTED[name]
        fixed, n = parse(pattern)
        hits = find(data, 0, fixed, n)
        good = len(hits) == 1 and hits[0] == sig_va
        body = hits[0] + delta if len(hits) == 1 else None
        words_ok = body is not None and all(
            struct.unpack_from("<I", data, body + off)[0] == word for off, word in checks)
        state = "OK" if good and words_ok else "FAIL"
        ok &= good and words_ok
        print(f"{state} {name}: {len(hits)} match(es), sig={hex(hits[0]) if hits else 'n/a'}, "
              f"body={hex(body) if body is not None else 'n/a'}, constants={'ok' if words_ok else 'bad'}")
    print("build id:", end=" ")
    idx = data.find(bytes.fromhex("c60fa32908019eecae39ebfe7bac5755dc35cde2"))
    print("c60fa329... (1.26.62.01_RC0) found" if idx >= 0 else "NOT FOUND")
    return 0 if ok else 1


if __name__ == "__main__":
    if len(sys.argv) != 2:
        print(__doc__)
        sys.exit(2)
    sys.exit(main(sys.argv[1]))
