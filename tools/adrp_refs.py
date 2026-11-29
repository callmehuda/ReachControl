#!/usr/bin/env python3
"""Find ADRP+ADD immediate references to a target VA in AArch64 code."""
import struct
import sys
from pathlib import Path

import capstone
from elftools.elf.elffile import ELFFile

if len(sys.argv) != 3:
    print("usage: adrp_refs.py <libminecraftpe.so> <target VA hex>")
    sys.exit(2)
PATH = sys.argv[1]
target = int(sys.argv[2], 16)

data = Path(PATH).read_bytes()
md = capstone.Cs(capstone.CS_ARCH_ARM64, capstone.CS_MODE_LITTLE_ENDIAN)

# scan whole first exec segment (va==offset for loads)
SEGS = [(0x0, 0x14318000)]
n = SEGS[0][1] // 4
adrp_page = {}  # pc -> page
hits = []
prev_page = 0
prev_pc = 0
for i in range(n):
    off = i * 4
    w = struct.unpack_from("<I", data, off)[0]
    pc = off
    # ADRP: 1xx10000 -> bit31=1, bits28..24=10000
    if (w & 0x9F000000) == 0x90000000:
        immlo = (w >> 29) & 0x3
        immhi = (w >> 5) & 0x7FFFF
        imm = (immhi << 2) | immlo
        if imm & (1 << 20):
            imm -= 1 << 21
        page = ((pc & ~0xFFF) + (imm << 12)) & 0xFFFFFFFFFFFF
        prev_page = page
        prev_pc = pc
        continue
    # ADD imm12 (sf=1, 0010001, sh=0): mask 0xFF800000 == 0x91000000
    if (w & 0xFFC00000) == 0x91000000:
        imm12 = (w >> 10) & 0xFFF
        if prev_page + imm12 == target:
            hits.append((prev_pc, pc))
print(f"ADRP+ADD refs to {hex(target)}:")
for a, b in hits:
    print(f"  adrp@{hex(a)} add@{hex(b)}")
print("total:", len(hits))
