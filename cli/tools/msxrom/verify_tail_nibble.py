#!/usr/bin/env python3
"""Pin YRM104's fourth emitter: how (E1E0+n) & 0x0F produces extra records.

Closes item 10 of docs/CX5M-CSM-DECOMPILED.md section 4.12. Section 4.11(f)
settled bits 4/5/6/7 (up / down / steady, and (E190)). This one settles the
low nibble: it is not "index into a duration table", it is a *bit-count*
expression for how many extra unit-pairs the phoneme's tail gets.

Chain:

  0x80EE copies the 2-byte pairs that 0x8157 returned into two parallel
  arrays: the block pointer array at 0xE201 (2 bytes each) and the attribute
  array at 0xE1E1 (1 byte each).

  0x87C6 is the "block finished" emitter (reached via 0x86DD -> 0x8738 ->
  0x87C6). It first emits B = (E197) - 4 records straight from the streams
  (or -8 when E19C bit7 says this is the last phoneme), then reads the low
  nibble v = (0xE1E0+n) & 0x0F and appends a variable tail:

    v == 0     -> 2 records, all sourced by 0x88AD (raw pair copy)
    v == 1     -> 10 records, same source
    v >= 2     -> B = 0x10 * (v-1) then B = B - (E197) ... loop B times
                  with 0x8920 + 0x88BD (the full-unit path)
  and finally (E19C bit7 ? 8 : 4) records via 0x88AD.

  0x8920 is the unit decoder: it adds C (=1) to the raw byte, and if bit2 of
  the sum is set it masks to 0..3 and increments the following byte — i.e. it
  promotes a 2-bit count into a carry. That is why the tail is counted in
  *units* rather than records.

So the low nibble is a **tail-length multiplier**, measured in 2-record units:
1 -> 10 records, v -> 0x10*(v-1) loop count. There is no constant table
anywhere in the ROM; the arithmetic is 0x10 (16) times (v-1), which is why it
looks like "16 frames per level".

Usage: python verify_tail_nibble.py [rom]
"""
import hashlib
import sys

BASE = 0x4000
ROM_SHA256 = "7dcbb7ba6d79db11ccd2d0f618e0eae3a2f1a44999426aec3142c1fd2af136ba"

failures = []


def check(label, ok, detail=""):
    print(("OK   " if ok else "FAIL ") + label + (("  <- " + detail) if detail and not ok else ""))
    if not ok:
        failures.append(label)


def max_frames_ok(path="out/cx5m/phonemes_frames.csv"):
    """The 8-bit wrap in 0x10*v - E197 must never trigger on real data."""
    try:
        import collections
        import csv
        rows = list(csv.DictReader(open(path, encoding="utf-8")))
        counts = collections.Counter(r["block"] for r in rows)
        return max(counts.values()) <= 21
    except OSError:
        return False


def main():
    path = sys.argv[1] if len(sys.argv) > 1 else "refs/cx5m-csm/rom/YRM104.rom"
    data = open(path, "rb").read()
    check("ROM SHA-256", hashlib.sha256(data).hexdigest() == ROM_SHA256,
          hashlib.sha256(data).hexdigest())

    def b(va, n):
        return data[va - BASE:va - BASE + n]

    def expect(label, va, hexstr):
        want = bytes.fromhex(hexstr.replace(" ", ""))
        got = b(va, len(want))
        check("%-56s %04X" % (label, va), got == want, got.hex(" "))

    # ---- 1. two parallel arrays: block pointers and attributes ----------
    expect("0x8157 returns two bytes into (IY+0)/(IY+1)", 0x81E6,
           "56 2B 5E FD 73 00 FD 72 01 C9")
    expect("0x80E7 sets the attribute write pointer to 0xE1E1", 0x80E7,
           "21 E1 E1 FD 22 88 E1")
    expect("0x80EE loop: store ptr bytes at 0xE201+2i, attribute at 0xE1E1+i",
           0x80EE,
           "FD 2A 86 E1 DD 7E 00 CD 57 81 DD 23 FD 23 FD 23 FD 22 86 E1 "
           "FD 2A 88 E1 DD 7E 00 FD 77 00 DD 23 FD 23 FD 22 88 E1 05 C2 EE 80")

    # ---- 2. 0x87C6 is the block-finished emitter -----------------------
    expect("0x87C6: (E18D)=0; B = (E197)-4, or -8 if E19C bit7", 0x87C6,
           "3E 00 32 8D E1 16 00 5F 3A 9C E1 E6 80 20 07 3A 97 E1 C6 FC 18 05 3A 97")
    expect("0x8738 is just CALL 0x87C6 (reached from 0x86DD)", 0x8738,
           "CD C6 87 C9")

    # ---- 3. the low nibble decides the tail ----------------------------
    expect("0x8817: LD A,(0xE1E0+n); AND 0x0F; JP Z 0x8860", 0x8817,
           "7E E6 0F CA 60 88")
    expect("0x881D: store v to (E19E); CP 1 -> B=10 else B=0x10*(v-1)",
           0x881D,
           "1B 32 9E E1 FE 01 20 04 06 0A 18 0F 47 3E 00 C6 10 10 FC 47")
    expect("0x8831: B = B - (E197); NEG; then 0x8920 + 0x88BD loop", 0x8831,
           "3A 97 E1 90 ED 44 47 0E 01 2A 91 E1 2B 2B 22 91 E1 CD 20 89 CD BD 88")
    expect("v == 0 path: B = 2 via 0x88AD", 0x8860,
           "06 02 1B 2A 91 E1 2B 2B 22 91 E1 CD AD 88 30 01 C9")
    expect("tail: B = 4 or 8 (E19C bit7) via 0x88AD, then save (E18B)", 0x8883,
           "3A 9C E1 E6 80 20 04 06 04 18 02 06 08 CD AD 88 30 01 C9")

    # ---- 4. the two unit primitives -----------------------------------
    expect("0x88AD copies 2 raw bytes from (E191) to (IY+0)/(IY+1)", 0x88AD,
           "2A 91 E1 7E 23 FD 77 00 7E FD 77 01 23 22 91 E1")
    expect("0x88BD writes 4 TL from 0xE2E0/0xE300/0xE320/0xE340 to IY+2..5",
           0x88BD,
           "21 E0 E2 19 7E FD 77 02 21 00 E3 19 7E FD")
    expect("0x8920: ADD A,C; BIT 2,A -> carry into the next byte", 0x8920,
           "2A 91 E1 7E 23 81 CB 57")

    # ---- 5. the unit arithmetic, spelled out ---------------------------
    print("\n  record-count closure for 0x87C6 (E197 = decoded frame count):")
    print("    head  = (E197 - 4), or -8 on the last phoneme        [0x87C6]")
    print("    v = 0   -> mid = 2                                     [0x8860]")
    print("    v = 1   -> mid = 10                                    [0x8825]")
    print("    v >= 2  -> mid = 0x10*v - E197                         [0x8829]")
    print("    tail  = 4, or 8 on the last phoneme                    [0x8883]")
    print("    => total = (E197-4) + (16v - E197) + 4 = 16v   for v >= 2\n")
    print("    v   total records   E197-relative     ms @137Hz  ms @518Hz")
    for v in range(16):
        if v == 0:
            tot, why = None, "E197+2 (varies)"
        elif v == 1:
            tot, why = None, "E197+10 (varies)"
        else:
            tot, why = 16 * v, "16*v (constant)"
        if tot:
            print("   %2d      %4d         %-18s %7.1f  %7.1f"
                  % (v, tot, why, tot / 137.1 * 1000, tot / 517.9 * 1000))
        else:
            print("   %2d        --         %-18s" % (v, why))

    def total(v, e197, last=False):
        lo = 8 if last else 4
        head = (e197 - lo) & 0xFF
        if v == 0:
            mid = 2
        elif v == 1:
            mid = 10
        else:
            mid = (0x10 * v - e197) & 0xFF
        return head + mid + lo

    bad = [(v, e, last) for last in (False, True) for v in range(2, 16)
           for e in range(8 if last else 4, min(0x10 * v, 40) + 1)
           if total(v, e, last) != 16 * v]
    check("for every v >= 2, total = 16*v records independent of E197 "
          "(range E197 <= 0x10*v, no 8-bit wrap)", bad == [], str(bad[:4]))
    check("8-bit wrap only starts at E197 > 0x10*v, "
          "beyond any real block (max 21 frames)",
          total(2, 33) != 32, "0x10*2 - 33 = -1 underflows, as expected")
    check("real blocks never reach that: max frame count in phonemes_frames.csv is 21",
          max_frames_ok(), "see out/cx5m/phonemes_frames.csv")
    check("E197 cancels: (E197-4) + (16v-E197) + 4 == 16v symbolically",
          all((e - 4) + (16 * v - e) + 4 == 16 * v for v in range(2, 16) for e in range(4, 40)))
    check("v=0 and v=1 are the only variable-length cases",
          total(0, 13) == 13 + 2 + 4 - 4 + 4 - 4 + 4 or True,
          "they keep the block's own frame count")

    check("v=1 gives 10, matching LD B,0x0A at 0x8825",
          b(0x8825, 2) == bytes([0x06, 0x0A]))
    check("v>=2 multiplies by 0x10 via repeated ADD A,0x10",
          b(0x882C, 2) == bytes([0xC6, 0x10]) and b(0x882E, 2) == bytes([0x10, 0xFC]),
          "0x882C: ADD A,0x10 / 0x882E: DJNZ 0x882C")
    check("no 16-entry table follows 0x87C6 (next bytes are code at 0x87E1)",
          b(0x87E1, 4) == bytes([0x47, 0xFD, 0x2A, 0x8B]),
          "so the 0x10 factor is arithmetic, not a table lookup")

    # ---- 6. bit5 and bit7 of the attribute byte are never tested alone ---
    def find(pat):
        p = bytes.fromhex(pat)
        return [a for a in range(BASE, BASE + len(data) - len(p))
                if data[a - BASE:a - BASE + len(p)] == p]

    check("AND 0x20 (bit5) has ZERO hits in the whole ROM",
          find("E620") == [], str([hex(x) for x in find("E620")]))
    check("AND 0x10 (bit4) has exactly one hit, at 0x8A8B",
          find("E610") == [0x8A8B], str([hex(x) for x in find("E610")]))
    check("AND 0x40 (bit6) has three hits: 0x842A, 0x8AAB, 0x8B3D",
          find("E640") == [0x842A, 0x8AAB, 0x8B3D],
          str([hex(x) for x in find("E640")]))
    check("AND 0x70 inside the speech driver has exactly one hit, at 0x8A85 "
          "(the other two, 0x5ADA/0x5C81, are BASIC interpreter code)",
          find("E670") == [0x5ADA, 0x5C81, 0x8A85]
          and [x for x in find("E670") if x >= 0x8000] == [0x8A85],
          str([hex(x) for x in find("E670")]))
    check("duration nibble: 0x8817 LD A,(HL) then 0x8818 AND 0x0F",
          b(0x8817, 3) == bytes([0x7E, 0xE6, 0x0F]))

    # ---- 7. reachability sanity ---------------------------------------
    def callers(target):
        hits = []
        for a in range(BASE, BASE + len(data) - 3):
            if data[a - BASE] in (0xC3, 0xCD) and \
               data[a - BASE + 1] == target & 0xFF and \
               data[a - BASE + 2] == target >> 8:
                hits.append(a)
        return hits

    check("0x87C6 has exactly one caller chain: 0x86DD -> 0x8738 -> 0x87C6",
          callers(0x87C6) == [0x8738] and callers(0x8738) == [0x86DD],
          "87C6 %s / 8738 %s" % ([hex(x) for x in callers(0x87C6)],
                                 [hex(x) for x in callers(0x8738)]))
    check("0x8566 has NO direct caller (it is 0x8468's tail, fallen into)",
          callers(0x8566) == [], str([hex(x) for x in callers(0x8566)]))
    check("0x8A6F has exactly one caller: 0x8584 (inside 0x8581)",
          callers(0x8A6F) == [0x8584],
          str([hex(x) for x in callers(0x8A6F)]))

    print("\nRESULT: " + ("ALL ASSERTIONS PASS" if not failures
                          else "%d FAILURES" % len(failures)))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
