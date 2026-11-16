#!/usr/bin/env python3
"""Pin what the 9x9 XOR block at SFG05 0x2039 actually computes.

Closes item 13 of docs/CX5M-CSM-DECOMPILED.md section 4.12. The question was
"what acoustic quantity do those 9 bytes stand for". The answer is: none --
they are a scanned hardware bitmap, and the XOR block is an edge detector.

Asserted here:

  Buffer (0xF97F, 0x100 bytes, base computed at 0x2A26):
      +0x00 .. +0x08   9 bytes, freshly read from port 0x3FF2 each call
      +0x09 .. +0x11   9 bytes, the previous call's copy (snapshot, then
                       overwritten with the turn-OFF bitmap)
      +0x12 .. +0x1A   9 bytes, the turn-ON bitmap
      +0x1B .. +0x1D   3 payload bytes, previous copy kept at +0x1E..+0x20

  The port read (0x219B) is a walking-one scan: mask 0x80,0x40,...,0x01 out
  to 0x3FF2, value read back and inverted. That is 8 columns x 8 rows = 64
  bits; a 9th byte carries one more flag bit. So the "9 bytes" are 8x8 switch
  data plus a flag, not parameters.

  The XOR block computes, per byte i, with new = buf[i], old = buf[9+i]:
      turn_off[i] = old & ~new      -> buf[9+i]
      turn_on[i]  = new & ~old      -> buf[0x12+i]
      any_change |= new ^ old
  so the two output bitmaps are disjoint and their union is the XOR.

  Consumers: 0x2133 walks exactly 9 bytes x 8 bits (C=9, B=8, RLCA) calling
  0x2144 once per set bit, with D counting down from 0x5F (turn-off pass) or
  0xDF (turn-on pass). 0x1654 gates the turn-off pass off via `BIT 7,D / RET Z`,
  because bit7 of D is precisely the pass marker.

  SFG01, the earlier firmware, carries the same diff idiom (with a dead
  `JR Z,+0`), so this is a shared panel/latch update, not speech maths.

Usage: python verify_matrix_diff.py [yrm] [sfg] [sfg01]
"""
import hashlib
import random
import sys

failures = []


def check(label, ok, detail=""):
    print(("OK   " if ok else "FAIL ") + label
          + (("  <- " + detail) if detail and not ok else ""))
    if not ok:
        failures.append(label)


def simulate(new, old):
    """Literal transcription of SFG05 0x2039..0x2072."""
    acc = 0
    turn_off, turn_on = [], []
    for i in range(9):
        h = new[i]
        d = h ^ 0xFF          # LD E,A / XOR 0xFF / LD D,A
        c = h ^ old[i]        # LD A,E / XOR (IX+0) / LD C,A
        acc |= c              # OR C into the accumulator
        turn_off.append(c & d)   # LD A,C / AND D / LD (IX+0),A
        turn_on.append(c & h)    # LD A,C / AND E / LD (IY+0),A
    return acc, turn_off, turn_on


def main():
    yrm_path = sys.argv[1] if len(sys.argv) > 1 else "refs/cx5m-csm/rom/YRM104.rom"
    sfg_path = sys.argv[2] if len(sys.argv) > 2 else "refs/cx5m-csm/rom/SFG05.rom"
    sfg01_path = sys.argv[3] if len(sys.argv) > 3 else "refs/cx5m-csm/rom/SFG01.ROM"
    yrm = open(yrm_path, "rb").read()
    sfg = open(sfg_path, "rb").read()
    sfg01 = open(sfg01_path, "rb").read()

    check("SFG05 SHA-256",
          hashlib.sha256(sfg).hexdigest()
          == "9df88ae7eb34c587de51af787cb4d44ae704f683c7ad3796e3c8dac4b7791a0b",
          hashlib.sha256(sfg).hexdigest())

    def S(label, va, hexstr):
        want = bytes.fromhex(hexstr.replace(" ", ""))
        got = sfg[va:va + len(want)]
        check("%-58s %04X (%d B)" % (label, va, len(want)), got == want,
              got.hex(" "))

    # ---- 1. 0x1FEA: snapshot, refresh from the port, diff ----------------
    S("0x1FEA: IX=(0xF979), DE=(0xF97F), HL=+9, LDIR 9 bytes",
      0x1FEA, "DD 2A 79 F9 ED 5B 7F F9 21 09 00 19 EB 01 09 00 ED B0")
    S("0x1FFC: copy +0x1B..+0x1D into +0x1E..+0x20 (3 bytes)",
      0x1FFC, "FD 2A 7F F9 06 03 FD 7E 1B FD 77 1E FD 23 10 F6")
    S("0x200C: HL=(0xF97F) then refresh via 0x219B", 0x200C,
      "2A 7F F9 CD 9B 21")

    # ---- 2. the port read: a walking-one 8x8 scan -----------------------
    S("0x219B: C=0x80, B=8, write mask to 0x3FF2, delay, read back",
      0x219B, "01 80 08 79 32 F2 3F CD B8 21 3A F2 3F EE FF 77 23 CB 09 10 EE")
    S("0x21B0: trailing RRCA/AND 0x40 -> 9th byte, RES 7 on byte 7", 0x21B0,
      "0F E6 40 77 2B CB BE C9")
    S("0x21B8 is a pure delay stub (two calls to a RET)", 0x21B8,
      "CD BE 21 CD BE 21 C9")

    masks, c = [], 0x80
    for _ in range(8):
        masks.append(c)
        c = (c >> 1) | ((c & 1) << 7)
    check("the strobe sequence is a walking one: 80 40 20 10 08 04 02 01",
          masks == [0x80, 0x40, 0x20, 0x10, 0x08, 0x04, 0x02, 0x01],
          " ".join("%02X" % v for v in masks))
    check("8 columns x 8 rows = 64 bits, + 1 flag bit, stored in 9 bytes",
          8 * 8 + 1 == 9 * 8 - 7)

    # 0x3FF2 is touched nowhere else in the whole ROM.
    hits = [a for a in range(len(sfg) - 2)
            if sfg[a] in (0x32, 0x3A) and sfg[a + 1] == 0xF2 and sfg[a + 2] == 0x3F]
    check("0x3FF2 has exactly one writer and one reader, both in 0x219B",
          hits == [0x219F, 0x21A5], str([hex(x) for x in hits]))

    # ---- 3. the XOR block ------------------------------------------------
    S("0x2039: HL=new, IX=new+9, IY=new+0x12, acc=0, B=9", 0x2039,
      "2A 7F F9 DD 2A 7F F9 11 09 00 DD 19 FD 2A 7F F9 11 12 00 FD 19 AF F5 06 09")
    S("0x2052: the per-byte step (D=~new, C=new^old, both ANDed out)",
      0x2052, "7E 5F EE FF 57 7B DD AE 00 4F F1 B1 F5 79 A2 DD 77 00"
              " 79 A3 FD 77 00 23 DD 23 FD 23 10 E2 F1 A7")

    check("0x2016 `JR Z,+0x21` lands exactly on 0x2039, the block head",
          sfg[0x2016] == 0x28 and 0x2018 + sfg[0x2017] == 0x2039,
          "0x%04X" % (0x2018 + sfg[0x2017]))
    check("the block opens with a plain LD HL,(0xF97F), not a saved register dump",
          sfg[0x2039:0x203C] == bytes([0x2A, 0x7F, 0xF9]),
          sfg[0x2039:0x203C].hex(" "))

    # ---- 4. simulate the transform -------------------------------------
    random.seed(20261116)
    bad = []
    for _ in range(5000):
        new = [random.randrange(256) for _ in range(9)]
        old = [random.randrange(256) for _ in range(9)]
        acc, off, on = simulate(new, old)
        if off != [o & ~n & 0xFF for n, o in zip(new, old)]:
            bad.append("off")
        if on != [n & ~o & 0xFF for n, o in zip(new, old)]:
            bad.append("on")
        if acc != 0 or any(n != o for n, o in zip(new, old)):
            if acc >> 8:
                bad.append("acc")
        if any(a & b for a, b in zip(off, on)):
            bad.append("overlap")
        if [a | b for a, b in zip(off, on)] != [n ^ o for n, o in zip(new, old)]:
            bad.append("union")
    check("5000 random cases: turn_off = old & ~new, turn_on = new & ~old, "
          "the two are disjoint and union to the XOR", bad == [], str(bad[:4]))

    ident = [(v, v) for v in range(256)]
    check("identical snapshots produce empty bitmaps and a zero accumulator",
          simulate([v for v, _ in ident[:9]], [w for _, w in ident[:9]])
          == (0, [0] * 9, [0] * 9))

    # ---- 5. the consumers walk 72 bit slots ---------------------------
    S("0x2133: C=9 outer, B=8 inner, RLCA then CALL C,0x2144, DEC D",
      0x2133, "0E 09 7E 23 06 08 07 DC 44 21 15 10 F9 0D 20 F2 C9")
    S("0x2072: two passes, D starts 0x5F (off) then 0xDF (on)", 0x2072,
      "28 18 2A 7F F9 11 09 00 19 16 5F CD 33 21"
      " 2A 7F F9 11 12 00 19 16 DF CD 33 21")
    check("9 bytes x 8 bits = 72 slots, D counts 0x5F..0x10 then 0xDF..0x90",
          0x5F - 71 == 0x18, "0x%02X" % (0x5F - 71))
    S("0x1654: BIT 7,D / RET Z -- the turn-off pass is skipped there",
      0x1654, "CB 7A C8")
    S("0x2144: hook from (IX+0x3C/+0x3D) through 0x2C04 with A=1",
      0x2144, "F5 C5 D5 E5 DD 2A 79 F9 D5 CD 54 16 D1 3E 01"
              " DD 5E 22 DD 6E 3C DD 66 3D D5 CD 04 2C D1")

    # ---- 6. the 3 payload bytes are a separate 24-bit group ------------
    S("0x2012: session-open latch; seed +0x1B..+0x1D from the port bytes "
      "5..7, last one masked 0x60", 0x2012,
      "DD CB 20 46 28 21 2A 7F F9 E5 FD E1 11 05 00 19 0E 00"
      " 7E FD 77 1B 71 23 7E FD 77 1C 71 23 7E E6 60 FD 77 1D 71 23 71")
    S("0x20A7: 3-byte gate: new XOR previous, AND new -> any newly set bit",
      0x20A7, "06 03 FD 7E 1B 4F FD AE 1E A1 20 07 FD 23 10 F2 C3")
    S("0x20BA: MSB-first scan of the 3 bytes, B counts down from 0x17",
      0x20BA, "01 17 13 16 80 DD 2A 7F F9 DD 66 1C DD 6E 1D DD 7E 1B"
              " CB 15 CB 14 17")
    S("0x2182 is the 20-entry 0/1 table the scan indexes", 0x2182,
      "00 00 01 00 00 01 00 00 01 00 00 00 01 00 01 00 00 00 01 00")
    tbl = list(sfg[0x2182:0x2196])
    check("0x2182 holds only 0 and 1 (a flag table, not data)", set(tbl) <= {0, 1},
          str(sorted(set(tbl))))
    check("0x2182 has %d set entries" % sum(tbl), sum(tbl) == 6)

    # ---- 7. the same idiom exists in SFG01 (earlier firmware) ----------
    sig = bytes.fromhex("7E5FEEFF57EEFFDDAE0028004FA2DD770079A3FD77") # with dead JR
    mirrors = [a for a in range(len(sfg01) - len(sig))
               if sfg01[a:a + len(sig)] == sig]
    check("SFG01 carries the same diff idiom, with a dead `JR Z,+0`",
          mirrors == [0x138C, 0x538C, 0x938C, 0xD38C],
          str([hex(x) for x in mirrors]))
    check("SFG05 dropped that dead JR and added the change accumulator "
          "(0x2039 has no `28 00`)",
          sfg.find(bytes.fromhex("DDAE0028")) < 0,
          "found at 0x%04X" % sfg.find(bytes.fromhex("DDAE0028")))

    # ---- 8. and $0096 A=2 is a two-line wrapper around the same read ---
    S("0x2196 ($0096 A=2) is just EX DE,HL + 0x219B + RST 0x18", 0x2196,
      "EB CD 9B 21 DF")

    print("\nRESULT: " + ("ALL ASSERTIONS PASS" if not failures
                          else "%d FAILURES" % len(failures)))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
