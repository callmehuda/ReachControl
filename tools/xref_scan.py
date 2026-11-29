#!/usr/bin/env python3
"""Scan AArch64 .text for BL/B callers of given target addresses.

Linear word-scan (no disassembly needed for the scan itself), then
capstone-disassembles a window around each hit for context.
"""
import struct
import sys

import capstone
from elftools.elf.elffile import ELFFile

# Game library to inspect (positional argument 1).
if len(sys.argv) < 2:
    print("usage: xref_scan.py <libminecraftpe.so> [target VA hex ...] (defaults to the 3 known getters)")
    sys.exit(2)
PATH = sys.argv[1]
TARGETS = {int(t, 16) for t in sys.argv[2:]} or {0x100A0D98, 0x100A0DFC, 0x100A0E2C}


def exec_ranges(f):
    out = []
    for seg in f.iter_segments():
        if seg["p_type"] != "PT_LOAD":
            continue
        flags = seg["p_flags"]
        if flags & 0x1:  # PF_X
            out.append((seg["p_vaddr"], seg["p_filesz"], seg["p_offset"]))
    return out


def main():
    with open(PATH, "rb") as raw:
        elf = ELFFile(raw)
        md = capstone.Cs(capstone.CS_ARCH_ARM64, capstone.CS_MODE_LITTLE_ENDIAN)
        md.detail = False
        hits = []
        for vaddr, size, off in exec_ranges(elf):
            raw.seek(off)
            data = raw.read(size)
            n = len(data) // 4
            print(f"exec segment va={hex(vaddr)} size={size//(1024*1024)}MB", file=sys.stderr)
            for i in range(n):
                w = struct.unpack_from("<I", data, i * 4)[0]
                op = w & 0xFC000000
                if op not in (0x94000000, 0x14000000):  # BL / B
                    continue
                imm = w & 0x03FFFFFF
                if imm & 0x02000000:
                    imm -= 0x04000000
                pc = vaddr + i * 4
                target = pc + imm * 4
                if target in TARGETS:
                    hits.append((pc, target, op == 0x94000000))
        for pc, target, is_bl in hits:
            print(f"{'BL ' if is_bl else 'B  '} pc={hex(pc)} -> {hex(target)}")
        print(f"total: {len(hits)}")
        # context for the first 40 hits
        for pc, target, is_bl in hits[:40]:
            start = max(pc - 0x40, 0)
            print(f"\n--- context @ {hex(pc)} -> {hex(target)} ---")
            with open(PATH, "rb") as f2:
                f2.seek(pc - 0x40)
                code = f2.read(0x50)
            for ins in md.disasm(code, pc - 0x40):
                mark = " <== CALL" if ins.address == pc else ""
                print(f"  {hex(ins.address)}: {ins.mnemonic} {ins.op_str}{mark}")


if __name__ == "__main__":
    main()
