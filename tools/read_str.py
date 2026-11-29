#!/usr/bin/env python3
"""Read a C string at a VA in the binary."""
import sys
from pathlib import Path

if len(sys.argv) < 3:
    print("usage: read_str.py <libminecraftpe.so> <VA hex> ...")
    sys.exit(2)
PATH = sys.argv[1]
data = Path(PATH).read_bytes()

for arg in sys.argv[2:]:
    va = int(arg, 16)
    end = data.find(b"\0", va)
    if end < 0 or end - va > 200:
        end = va + 200
    s = data[va:end]
    print(f"{hex(va)}: {s!r}")
