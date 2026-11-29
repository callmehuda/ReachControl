#!/usr/bin/env python3
"""Disassemble a VA range from the game binary."""
import sys

import capstone
from elftools.elf.elffile import ELFFile

if len(sys.argv) < 3:
    print("usage: disasm.py <libminecraftpe.so> <start VA hex> [count] [step]")
    sys.exit(2)
PATH = sys.argv[1]
start = int(sys.argv[2], 16)
count = int(sys.argv[3]) if len(sys.argv) > 3 else 120
step = int(sys.argv[4]) if len(sys.argv) > 4 else 4

with open(PATH, "rb") as raw:
    elf = ELFFile(raw)
    seg = next(s for s in elf.iter_segments()
               if s["p_type"] == "PT_LOAD" and s["p_vaddr"] <= start < s["p_vaddr"] + s["p_filesz"])
    off = start - seg["p_vaddr"] + seg["p_offset"]
    raw.seek(off)
    code = raw.read(count * step)
md = capstone.Cs(capstone.CS_ARCH_ARM64, capstone.CS_MODE_LITTLE_ENDIAN)
for ins in md.disasm(code, start):
    print(f"{hex(ins.address)}: {ins.mnemonic:<8s} {ins.op_str}")
