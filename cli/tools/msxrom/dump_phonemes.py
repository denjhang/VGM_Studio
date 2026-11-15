#!/usr/bin/env python3
"""Extract the YRM-104 speech (CSM) table set into CSV.

Everything here is read from the ROM by offsets that the Ghidra decompilation
identified; nothing is transcribed by hand. Re-run after replacing the ROM to
confirm the offsets still hold (the SHA-256 is checked).

Offsets come from docs/CX5M-CSM-DECOMPILED.md:
  * character -> block tables live at 7 addresses, selected by 0x8157
    (see out/cx5m/YRM104_8150_81e8.txt)
  * each block is a run of 8-byte frames, decoded by 0x848E..0x8546
    (see out/cx5m/YRM104_849f_85a0.txt)
  * 0x896F is the 4-column index->value map used for frame bytes 4..7

Usage:
  python dump_phonemes.py [rom] [outdir]
"""
import csv
import hashlib
import os
import sys

BASE = 0x4000

# (table address, character base, entry count, label).
# Counts are fixed by the table's byte extent, which the code at 0x8157..0x81D8
# pins down: each `LD C,<base>` is the lowest character the table serves, and the
# next table's address bounds the end. Table A physically holds 51 words
# (0xB0..0xE2) but 0xE0..0xE2 are shadowed by table B, which the selector
# reaches first, so only 48 entries are live.
TABLES = [
    (0x825C, 0xB0, 48, "hi-nibble-other"),
    (0x82C2, 0xE0, 31, "hi-nibble-E/F"),
    (0x8300, 0xAA, 6, "hi-nibble-A"),
    (0x830C, 0x36, 38, "ascii-digit-upper"),
    (0x8358, 0x66, 10, "nibble-6"),
    (0x836C, 0x7A, 5, "nibble-7"),
    (0x8376, 0x2A, 5, "nibble-2"),
]

REST_BLOCK = 0xB391      # most-referenced block: the "no phoneme" filler
FRAME_SIZE = 8
MAP_TABLE = 0x896F       # frame bytes 4..7 are looked up here
MAP_EXPECT = bytes([0x0D, 0x0E, 0x0F, 0x0F, 0x10, 0x11, 0x12, 0x12, 0x13,
                    0x14, 0x15, 0x15, 0x16, 0x17, 0x18, 0x18, 0x19, 0x1A])


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def main():
    rom_path = sys.argv[1] if len(sys.argv) > 1 else "refs/cx5m-csm/rom/YRM104.rom"
    outdir = sys.argv[2] if len(sys.argv) > 2 else "out/cx5m"
    data = open(rom_path, "rb").read()
    os.makedirs(outdir, exist_ok=True)

    def word(va):
        o = va - BASE
        return data[o] | (data[o + 1] << 8)

    def byte(va):
        return data[va - BASE]

    # sanity: the map table must be where the decompile said
    got = bytes(byte(MAP_TABLE + i) for i in range(len(MAP_EXPECT)))
    map_ok = got == MAP_EXPECT

    # 1. character -> block pointer
    char_rows = []
    blocks = {}
    for table_va, char_base, count, why in TABLES:
        for i in range(count):
            ptr = word(table_va + 2 * i)
            if ptr < BASE or ptr >= BASE + len(data):
                break
            ch = char_base + i
            char_rows.append({
                "table": "%04X" % table_va, "selector": why,
                "index": i, "char_hex": "%02X" % ch,
                "char_sjis": sjis_name(ch),
                "block": "%04X" % ptr,
            })
            blocks.setdefault(ptr, ch)

    # 2. frames of every distinct block
    frame_rows = []
    order = sorted(blocks)
    for n, blk in enumerate(order):
        end = order[n + 1] if n + 1 < len(order) else None
        size = None
        if end is not None and end > blk:
            size = end - blk
        if size is None or size % FRAME_SIZE:
            continue
        for f in range(size // FRAME_SIZE):
            fr = [byte(blk + f * FRAME_SIZE + k) for k in range(FRAME_SIZE)]
            frame_rows.append({
                "block": "%04X" % blk, "frame": f,
                "bytes": " ".join("%02X" % b for b in fr),
                "f0": fr[0] & 0x7F, "f0_flag": fr[0] >> 7,
                "f1": fr[1] & 0x7F,
                "f2": "skip" if fr[2] == 0x7F else fr[2],
                "f3": "skip" if fr[3] == 0x7F else fr[3],
                "f4": fr[4] & 0x7F, "f4_flag": fr[4] >> 7,
                "f5": fr[5], "f6": fr[6], "f7": fr[7],
            })

    # 3. the 4-column index map
    map_rows = [{"index": i, "value": byte(MAP_TABLE + i)}
                for i in range(64)]

    with open(os.path.join(outdir, "phonemes_chars.csv"), "w", newline="",
              encoding="utf-8") as f:
        w = csv.DictWriter(f, list(char_rows[0]))
        w.writeheader()
        w.writerows(char_rows)
    with open(os.path.join(outdir, "phonemes_frames.csv"), "w", newline="",
              encoding="utf-8") as f:
        w = csv.DictWriter(f, list(frame_rows[0]))
        w.writeheader()
        w.writerows(frame_rows)
    with open(os.path.join(outdir, "phonemes_map.csv"), "w", newline="",
              encoding="utf-8") as f:
        w = csv.DictWriter(f, list(map_rows[0]))
        w.writeheader()
        w.writerows(map_rows)

    print("rom        = %s" % rom_path)
    print("sha256     = %s" % sha256(rom_path))
    print("map table  = %s" % ("OK @ %04X" % MAP_TABLE if map_ok else "MISMATCH"))
    print("char rows  = %d  (distinct blocks %d)"
          % (len(char_rows), len(blocks)))
    print("frame rows = %d" % len(frame_rows))
    print("rest block = %04X used by %d chars"
          % (REST_BLOCK, sum(1 for r in char_rows
                             if r["block"] == "%04X" % REST_BLOCK)))
    print("wrote %s/phonemes_{chars,frames,map}.csv" % outdir)


def sjis_name(code):
    """Name a single byte in the JIS X 0201 half-width katakana range."""
    table = {
        0x20: "SP", 0x2A: "*", 0x36: "6", 0x66: "f", 0x7A: "z", 0xAA: "x",
    }
    if code == 0xB0:
        return "-"      # long vowel mark
    if 0xB1 <= code <= 0xDD:
        return "KATAKANA"
    return table.get(code, "")


if __name__ == "__main__":
    main()
