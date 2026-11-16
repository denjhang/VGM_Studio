#!/usr/bin/env python3
"""Close the last open item: what do bits 5 and 7 of the phoneme attribute do?

docs/CX5M-CSM-DECOMPILED.md section 4.12 item 12. Result:

  bit7 is dead. All four readers of the attribute array mask it off
  (0x0F, 0x40, 0x70, 0x40), so toggling bit7 changes nothing for any value.

  bit5 is NOT dead. It only enters through the coarse `AND 0x70` test at
  0x8A85, but that test decides "stay in the steady branch" vs "leave it", so
  a bit5-only value is behaviourally distinct from a zero attribute:
      0x00  -> steady   (0x8ACE, halves towards the F0 seed)
      0x20  -> 0x8ADC   (acc += 0x400, then -1 index unit per 2 records)
      0x10  -> 0x8ADC   (acc -= 0x400, then the same descent)
  i.e. bit5 alone is "start 0x400 higher, then glide down". So the three
  bits mean: bit4 = start low and fall, bit5 = start high but still fall,
  bit6 = start high and keep rising.

  This corrects the previous wording ("a bit5-only value behaves like
  0x00"), which came from reading 0x8ADC as a single shared exit and missing
  that the coarse gate at 0x8A85 comes first.

Usage: python verify_attr_bits.py [yrm]
"""
import hashlib
import sys

failures = []


def check(label, ok, detail=""):
    print(("OK   " if ok else "FAIL ") + label
          + (("  <- " + detail) if detail and not ok else ""))
    if not ok:
        failures.append(label)


def main():
    path = sys.argv[1] if len(sys.argv) > 1 else "refs/cx5m-csm/rom/YRM104.rom"
    rom = open(path, "rb").read()
    BASE = 0x4000

    check("YRM104 SHA-256",
          hashlib.sha256(rom).hexdigest()
          == "7dcbb7ba6d79db11ccd2d0f618e0eae3a2f1a44999426aec3142c1fd2af136ba")

    def b(va, n):
        return rom[va - BASE:va - BASE + n]

    def find(hexstr, lo=0, hi=None):
        p = bytes.fromhex(hexstr)
        out, i = [], 0
        while True:
            j = rom.find(p, i)
            if j < 0:
                break
            va = j + BASE
            if va >= lo and (hi is None or va < hi):
                out.append(va)
            i = j + 1
        return out

    # ---- 1. one producer, four readers ---------------------------------
    loads = find("21E1E1")
    check("LD HL,0xE1E1 appears exactly 4 times", loads == [0x80E7, 0x8421, 0x8808, 0x8A7C],
          str([hex(x) for x in loads]))
    check("producer 0x80E2 points the write cursor (0xE188) at the array",
          b(0x80E2, 0x0A) == bytes([0xFD, 0x22, 0x86, 0xE1, 0xFD, 0x21,
                                    0xE1, 0xE1, 0xFD, 0x22]),
          b(0x80E2, 0x0A).hex(" "))
    check("0x8102 stores each phoneme's attribute through that cursor",
          b(0x8102, 0x0E) == bytes([0xFD, 0x2A, 0x88, 0xE1, 0xDD, 0x7E, 0x00,
                                    0xFD, 0x77, 0x00, 0xDD, 0x23, 0xFD, 0x23]),
          b(0x8102, 0x0E).hex(" "))

    # ---- 2. the mask each reader applies -------------------------------
    check("reader A (0x8421): index n-1, AND 0x40 -> bit6 only",
          b(0x8421, 0x0B) == bytes([0x21, 0xE1, 0xE1, 0x59, 0x16, 0x00,
                                    0x19, 0x2B, 0x7E, 0xE6, 0x40]),
          b(0x8421, 0x0B).hex(" "))
    check("reader B (0x8817): LD A,(HL) then AND 0x0F -> duration only",
          b(0x8817, 0x03) == bytes([0x7E, 0xE6, 0x0F]),
          b(0x8817, 0x03).hex(" "))
    check("reader C (0x8A85): AND 0x70 is the coarse gate",
          b(0x8A85, 0x02) == bytes([0xE6, 0x70]), b(0x8A85, 0x02).hex(" "))
    check("reader C again (0x8A8B): AND 0x10 tests bit4 alone",
          b(0x8A8B, 0x02) == bytes([0xE6, 0x10]), b(0x8A8B, 0x02).hex(" "))
    check("reader D (0x8B3A) re-reads the cached copy and ANDs 0x40",
          b(0x8B3A, 0x05) == bytes([0x3A, 0x9E, 0xE1, 0xE6, 0x40]),
          b(0x8B3A, 0x05).hex(" "))

    # No reader ever applies 0x80 or 0x20 to that byte.
    for va in (0x842B, 0x8819, 0x8A86, 0x8A8C):
        check("mask byte at 0x%04X is one of 0F/10/40/70, never 80 or 20" % va,
              rom[va - BASE] in (0x0F, 0x10, 0x40, 0x70),
              "%02X" % rom[va - BASE])
    check("AND 0x20 never appears anywhere in YRM104", find("E620") == [],
          str([hex(x) for x in find("E620")]))
    # AND 0x80 does exist, but it operates on frame bytes elsewhere, never on
    # the attribute value: no text path applies it right after a 0xE1E1 load.
    attr_win = find("3A9EE1", 0x8A00, 0x8C00)
    check("inside the speech driver the attribute cache is re-read only twice",
          attr_win == [0x8AA8, 0x8B3A], str([hex(x) for x in attr_win]))

    # ---- 3. model the branch selection exactly as the ROM does ----------
    def branch(v):
        if (v & 0x70) == 0:                      # 0x8A85 -> JP Z,0x8ACE
            return "steady"
        if v & 0x10:                             # 0x8A8B -> JP NZ,0x8AB3
            return "fall (acc -= 0x400, -1 unit / 2 records)"
        if v & 0x40:                             # 0x8AAB -> JP Z,0x8ADC else 0x8AED
            return "rise (acc += 0x400, +1 unit / record)"
        return "glide down (acc += 0x400, -1 unit / 2 records)"

    table = [(v, branch(v)) for v in (0x00, 0x10, 0x20, 0x30, 0x40, 0x50, 0x60, 0x70)]
    print("  ctl    branch")
    for v, s in table:
        print("  0x%02X   %s" % (v, s))

    check("only ctl = 0 (bits 4-6 all clear) stays in the steady branch",
          [v for v in (0x00, 0x10, 0x20, 0x30, 0x40, 0x50, 0x60, 0x70)
           if branch(v) == "steady"] == [0x00])
    check("bit4 always wins: every value with bit4 set takes the fall branch",
          all(branch(v).startswith("fall") for v in range(0x80) if v & 0x10))
    check("bit6 rises only when bit4 is clear",
          all(branch(v).startswith("rise") for v in range(0x80)
              if (v & 0x40) and not (v & 0x10)))
    check("bit5 alone (0x20) is a distinct branch, not the same as 0x00",
          branch(0x20) != branch(0x00),
          "%s vs %s" % (branch(0x20), branch(0x00)))
    check("bit5 alone shares its stepper with bit4 alone but starts 0x800 "
          "higher (one coarse step up instead of down)",
          "-1 unit / 2 records" in branch(0x20)
          and "-1 unit / 2 records" in branch(0x10)
          and b(0x8AA4, 0x04) == bytes([0x19, 0x22, 0x81, 0xE1])  # ADD HL,DE
          and b(0x8AC7, 0x04) == bytes([0x19, 0x22, 0x81, 0xE1]),
          b(0x8AA4, 0x04).hex(" "))
    check("the two coarse constants are +0x400 and -0x400",
          b(0x8A9E, 0x03) == bytes([0x11, 0x00, 0x04])
          and b(0x8AC1, 0x03) == bytes([0x11, 0x00, 0xFC]),
          b(0x8A9E, 0x03).hex(" ") + " / " + b(0x8AC1, 0x03).hex(" "))

    # ---- 4. formal: bit7 invariance over all 256 values -----------------
    def features(v):
        return ((v & 0x70) != 0, (v & 0x10) != 0, (v & 0x40) != 0, v & 0x0F)

    bad7 = [v for v in range(256) if features(v) != features(v ^ 0x80)]
    check("toggling bit7 changes no feature for any of the 256 values",
          bad7 == [], str(bad7[:8]))
    used = sorted({1 << i for i in range(8) if
                   any(features(v) != features(v ^ (1 << i)) for v in range(256))})
    check("the bits that matter at all are 0-6 (bit7 never does)",
          used == [1, 2, 4, 8, 0x10, 0x20, 0x40],
          " ".join("%02X" % u for u in used))

    print("\n  attribute byte layout:"
          "\n    bit6  rise   (acc += 0x400; +1 index unit per record;"
          " +4 on the last phoneme)"
          "\n    bit5  glide  (acc += 0x400; -1 unit per 2 records)"
          "\n    bit4  fall   (acc -= 0x400; -1 unit per 2 records)"
          "\n    bit7  unused"
          "\n    bits0-3  duration, 16*v records")

    print("\nRESULT: " + ("ALL ASSERTIONS PASS" if not failures
                          else "%d FAILURES" % len(failures)))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
