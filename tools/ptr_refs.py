#!/usr/bin/env python3
"""Find 8-byte pointer references to given VAs (vtable slots) in the ELF."""
import struct
import sys
from pathlib import Path

if len(sys.argv) < 3:
    print("usage: ptr_refs.py <libminecraftpe.so> <VA hex> ...")
    sys.exit(2)
PATH = sys.argv[1]
data = Path(PATH).read_bytes()

for arg in sys.argv[2:]:
    va = int(arg, 16)
    pat = struct.pack("<Q", va)
    idx = 0
    hits = []
    while True:
        i = data.find(pat, idx)
        if i < 0:
            break
        hits.append(i)
        idx = i + 1
    print(f"VA {hex(va)}: {len(hits)} pointer refs at " + " ".join(hex(h) for h in hits[:20]))
