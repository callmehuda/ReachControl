#!/usr/bin/env python3
"""Dump vtable slots around a given file offset (VA)."""
import struct
import sys
from pathlib import Path

if len(sys.argv) < 3:
    print("usage: vtable_dump.py <libminecraftpe.so> <center offset hex> [before] [after]")
    sys.exit(2)
PATH = sys.argv[1]
data = Path(PATH).read_bytes()

center = int(sys.argv[2], 16)
before = int(sys.argv[3]) if len(sys.argv) > 3 else 40
after = int(sys.argv[4]) if len(sys.argv) > 4 else 40
start = center - before * 8
end = center + after * 8
print(f"vtable dump around {hex(center)} (slots -{before}..+{after}):")
for off in range(start, end, 8):
    val = struct.unpack_from("<Q", data, off)[0]
    rel = (off - center) // 8
    is_code = 0x6834C80 <= val < 0x14318000
    tag = ""
    if off == center:
        tag = "   <== REF"
    if is_code:
        print(f"slot {rel:+4d} @{hex(off)}: {hex(val)}{tag}")
    elif val:
        print(f"slot {rel:+4d} @{hex(off)}: {hex(val)}  (data/off-vtable){tag}")
    else:
        print(f"slot {rel:+4d} @{hex(off)}: 0{tag}")
