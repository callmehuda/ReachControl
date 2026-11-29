#!/usr/bin/env python3
"""Package build/libReachControl.so as a LeviLauncher .levipack.

Creates ReachControl.levipack (zip) containing manifest.json, the native
library and the icon, then verifies the archive round-trips.
"""
import json
import struct
import sys
import zipfile
import zlib
from pathlib import Path

here = Path(__file__).resolve().parent
lib = here.parent / "build" / "libReachControl.so"
out = Path(sys.argv[1]) if len(sys.argv) > 1 else here.parent / "build" / "ReachControl.levipack"

manifest = {
    "type": "preload-native",
    "name": "Reach Control",
    "author": "callmehuda",
    "description": "Native port of the Reach Control Fabric mod: reach blocks and "
                   "hit mobs from any distance you like. Mod Menu settings: two "
                   "whole-number sliders (0 - 64 extra blocks), applied live. "
                   "Minecraft Bedrock 1.26.62.1; LeviLauncher with Preloader.",
    "version": "1.0.0",
    "entry": "libReachControl.so",
    "icon": "icon.png",
    "minecraft_versions": ["1.26.62*"],
}


def make_icon(size=128) -> bytes:
    """Simple target-style icon (concentric reach rings on a dark disc)."""
    rows = []
    cx = cy = (size - 1) / 2.0
    cross = size * 0.30
    for y in range(size):
        row = bytearray()
        for x in range(size):
            dx, dy = x - cx, y - cy
            r = (dx * dx + dy * dy) ** 0.5
            if abs(dx) <= 1.5 or abs(dy) <= 1.5:  # crosshair lines
                rgba = (230, 57, 70, 255)
            elif abs(r - size * 0.42) <= 1.5 or abs(r - size * 0.24) <= 1.5:
                rgba = (241, 250, 238, 255)  # rings
            elif r <= size * 0.055:
                rgba = (230, 57, 70, 255)  # center dot
            else:
                t = max(0.0, 1.0 - r / (size * 0.55))
                rgba = (int(29 + 24 * t), int(53 + 32 * t), int(87 + 40 * t), 255)
            row.extend(rgba)
        rows.append(bytes(row))
    raw = b"".join(b"\x00" + r for r in rows)

    def chunk(tag, data):
        c = tag + data
        return struct.pack(">I", len(data)) + c + struct.pack(">I", zlib.crc32(c) & 0xFFFFFFFF)

    ihdr = struct.pack(">IIBBBBB", size, size, 8, 6, 0, 0, 0)
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr)
            + chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b""))


def main():
    icon = make_icon()
    out.parent.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
        z.writestr("manifest.json", json.dumps(manifest, indent=2) + "\n")
        z.write(lib, "libReachControl.so")
        z.writestr("icon.png", icon)
    with zipfile.ZipFile(out) as z:
        names = sorted(z.namelist())
        assert names == sorted(["icon.png", "libReachControl.so", "manifest.json"]), names
        assert json.loads(z.read("manifest.json")) == manifest
        assert z.getinfo("libReachControl.so").file_size == lib.stat().st_size
    # keep a copy of the icon next to the build for the repo assets / release
    (here.parent / "build" / "icon.png").write_bytes(icon)
    print(out, out.stat().st_size)


if __name__ == "__main__":
    main()
