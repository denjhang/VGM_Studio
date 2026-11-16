#!/usr/bin/env python3
"""Pin YRM104's CSM period accumulator (0xE181) and its rate-change policy.

Closes item 9 of docs/CX5M-CSM-DECOMPILED.md section 4.12: what decides when
the accumulator moves, by how much, and how many records share one step.

Chain being verified:

  0x83EB walks the phoneme index n = 1..(E17F); for each n, 0x8468 clears
  (E197) and decodes the block's 8-byte frames into 8 parameter streams indexed
  by (E197). Tail at 0x8566: (E197) += 3, or += 7 on the last phoneme, then
  0x8A6F emits exactly (E197) 10-byte records: word0 = Timer A period, bytes
  2..9 = 4x TL + 4x KC, and the final record's low byte carries bit7.

  0x8A6F reads the per-phoneme control byte at (0xE1E0 + n) into (E19E):
    (ctl & 0x70) == 0  steady: no accumulator motion; 0x8B53 halves acc toward
                       the seed and fills every record from that (0x8ACE)
    bit4 set           acc -= 0x400, then glide back up 1 unit per 2 records
    bit4 clear, 5|6    acc += 0x400, then bit6 picks the glide:
                         bit6 set -> +1 unit per record (+4 on the last phoneme)
                         bit6 clear -> -1 unit per 2 records

  (E190) is how many records share one fine step: 1 or 2.
  (E18E) is the utterance seed: high byte from table 0x812A indexed by SAY
  header byte 0, low byte 0.

  SFG05 consumes the word: 0x1F33 saves it to (0xF9AE); 0x1E7A writes
  $10 = high byte, $11 = low byte (only 2 bits are the timer index's low bits).

Callback into the chip: index = acc >> 6 (10 bits), period = (1024 - index)
ticks, 1 tick = 64 master clocks (libvgm tim_A_tab; ymfm 32 ops x prescale 2).

Usage: python verify_rate_accumulator.py [rom]
"""
import hashlib
import sys

BASE = 0x4000
ROM_SHA256 = "7dcbb7ba6d79db11ccd2d0f618e0eae3a2f1a44999426aec3142c1fd2af136ba"
YM2151_CLOCK = 3579545  # CX5M / SFG-05 master clock

failures = []


def check(label, ok, detail=""):
    print(("OK   " if ok else "FAIL ") + label + (("  <- " + detail) if detail and not ok else ""))
    if not ok:
        failures.append(label)


def main():
    path = sys.argv[1] if len(sys.argv) > 1 else "refs/cx5m-csm/rom/YRM104.rom"
    data = open(path, "rb").read()
    digest = hashlib.sha256(data).hexdigest()
    check("ROM SHA-256", digest == ROM_SHA256, digest)

    def b(va, n):
        return data[va - BASE:va - BASE + n]

    def expect(label, va, hexstr):
        want = bytes.fromhex(hexstr.replace(" ", ""))
        got = b(va, len(want))
        check("%-54s %04X (%d B)" % (label, va, len(want)), got == want, got.hex(" "))

    # ---- 1. 0x8A6F entry: which control byte, stored where ----------------
    expect("save HL to E1A5", 0x8A6F, "22 A5 E1")
    expect("C = (E197)  decoded frames of this block", 0x8A72, "3A 97 E1 4F")
    expect("E = (E196)  phoneme index 1..N", 0x8A76, "3A 96 E1 5F 16 00")
    expect("HL = 0xE1E1; DEC HL; ADD HL,DE  -> E1E0 + n", 0x8A7C, "21 E1 E1 2B 19")
    expect("A = (HL); (E19E) = A  control byte", 0x8A81, "7E 32 9E E1")
    expect("AND 0x70 / JP Z 0x8ACE  steady path", 0x8A85, "E6 70 CA CE 8A")
    expect("AND 0x10 / JP NZ 0x8AB3  decelerate", 0x8A8B, "E6 10 C2 B3 8A")

    # ---- 2. coarse branch: reseed, then +-0x400 --------------------------
    expect("if n==1: (E181) = (E18E)  reseed", 0x8A90,
           "3A 96 E1 FE 01 C2 9E 8A 2A 8E E1 22 81 E1")
    expect("DE = +0x0400; (E181) += DE", 0x8A9E, "11 00 04 2A 81 E1 19 22 81 E1")
    expect("bit6 clear -> 0x8ADC, else 0x8AED", 0x8AA8, "3A 9E E1 E6 40 CA DC 8A C3 ED")
    expect("bit4: reseed, DE = -0x0400, add, JP 0x8ADC", 0x8AB3,
           "3A 96 E1 FE 01 C2 C1 8A 2A 8E E1 22 81 E1")
    expect("  ...same path, the actual step", 0x8AC1, "11 00 FC 2A 81 E1 19 22 81 E1 C3 DC")
    expect("steady: CALL 0x8B53 then JP 0x8B3A", 0x8ACE, "3A 96 E1 FE 01 C2 DC 8A CD 53 8B C3")
    expect("0x8ADC: (E190)=2, DE=-0x40, IY=0xE1AD, JR 0x8B0F", 0x8ADC,
           "2A 81 E1 3E 02 32 90 E1 11 C0 FF FD 21 AD E1 18")
    expect("0x8AED: DE=0x0100 on the last phoneme, else 0x0040", 0x8AED,
           "3A 7F E1 47 3A 96 E1 B8 20 05 11 00 01 18 03 11 40 00")
    expect("0x8AFF: (E190)=1, IY=0xE1AD, JR 0x8B13", 0x8AFF,
           "3E 01 32 90 E1 FD 21 AD E1 18")

    # ---- 3. glide path: (E190) records share one step -------------------
    expect("glide head: L=(E1A4); ADD HL,DE; (E1A4)=L", 0x8B0F, "3A A4 E1 6F 19 7D 32 A4 E1")
    expect("6x SRL L  -> index low 2 bits from low byte", 0x8B18,
           "CB 3D CB 3D CB 3D CB 3D CB 3D CB 3D")
    expect("B=(E190); write one record per DEC C; DJNZ", 0x8B24,
           "3A 90 E1 47 0D CA 3A 8B FD 75 00 FD 74 01 FD 23 FD 23 10")
    expect("writeback guarded by AND 0x40, terminator +0x80", 0x8B3A,
           "3A 9E E1 E6 40 C2 45 8B 22 81 E1 3E 80 85 6F FD 75 00 FD 74 01")

    # ---- 4. steady path: halve toward the seed, no (E190) ---------------
    expect("steady head: DE=(E18E), HL=(E181)", 0x8B53, "ED 5B 8E E1 FD 21 AD E1 2A 81 E1")
    expect("ADD HL,DE; RR H; RR L  -> (carry:HL) >>= 1", 0x8B5E, "19 CB 1C CB 1D")
    expect("store halved low byte to E1A4, reload it next round", 0x8B63,
           "7D 32 A4 E1 CB 3D CB 3D CB 3D CB 3D CB 3D CB 3D")
    expect("loop tail: reload E1A4 into L, JP 0x8B5E", 0x8B81, "3A A4 E1 6F C3 5E 8B")

    # ---- 5. record count bookkeeping: +3 / +7 ---------------------------
    expect("(E197) cleared at block start", 0x846C, "3E 00 32 97 E1")
    expect("(E197)++ per 8-byte frame", 0x8550, "3A 97 E1 3C 32 97 E1")
    expect("tail: (E197) += 3  (not the last phoneme)", 0x8575, "3A 97 E1 C6 03 18 05")
    expect("tail: (E197) += 7, store, CALL 0x8A6F, CALL 0x85A2", 0x857C,
           "3A 97 E1 C6 07 32 97 E1 CD 6F 8A CD A2 85 C9")
    expect("0x83E9 walks n=1..(E17F), E19C=0x80 at the last", 0x83E9,
           "0E 01 3A 83 E1 67 2E 00 3A 7F E1 B9 C2 0F 84")
    expect("0x8557 loop guard: reset-block prefix over, switch to phoneme", 0x8557,
           "78 E6 07 28 0A 05 78 FE 00 C2 8E 84 C3 88 84")
    expect("0x8566 tail: E19C bit7 picks +7, else +3", 0x856E,
           "3A 9C E1 E6 80 20 07 3A 97 E1 C6 03 18 05 3A 97 E1 C6 07")

    # ---- 6. seeds: table lookup is 1-based, indexed by the SAY header -----
    expect("0x811D: HL=0x812A; E=header byte; DEC E; LD (IY+1),A", 0x811D,
           "21 2A 81 16 00 5F 1B 19 7E FD 77 01 C9")
    expect("0x8142: HL=0x814F; DEC E; LD (IY+0),A", 0x8142,
           "21 4F 81 16 00 5F 1B 19 7E")
    expect("(E18E) low byte cleared, (E18F) is the table byte", 0x8050,
           "3E 00 32 8E E1 32 8F E1")
    expect("0x80A6: seed (E18E) from 0x811D, then (E183) from 0x8142", 0x80A6,
           "DD 2A 78 E1 FD 21 8E E1 DD 7E 00 CD 1D 81")
    expect("0x80A6 reads the 4-byte SAY header from (E178)+0..3", 0x80C2,
           "FD 21 85 E1 DD 7E 00 FD 77 00 DD 23 FD 21 7F E1 DD 7E 00 FD")

    tA = list(b(0x812A, 24))    # index = 0x812A + (header byte 0) - 1, bytes 1..24
    tB = list(b(0x814F, 8))     # index = 0x814F + (header byte 1) - 1, bytes 1..8
    check("Timer A table 0x812A..0x8141 (24, ascending)",
          tA == [0x9A, 0xA0, 0xA5, 0xAA, 0xAF, 0xB3, 0xB8, 0xBC, 0xC0, 0xC3, 0xC7, 0xCA,
                 0xCD, 0xD0, 0xD2, 0xD5, 0xD7, 0xDA, 0xDC, 0xDE, 0xE0, 0xE1, 0xE3, 0xE5],
          " ".join("%02X" % v for v in tA))
    check("Timer A table is strictly ascending", all(tA[i] < tA[i + 1] for i in range(23)))
    check("Timer B table 0x814F..0x8156 (8) = B8 C0 C8 D0 D8 DC E0 E4",
          tB == [0xB8, 0xC0, 0xC8, 0xD0, 0xD8, 0xDC, 0xE0, 0xE4],
          " ".join("%02X" % v for v in tB))
    check("Timer B table is all multiples of 4 (0xB8..0xE4)",
          all(v % 4 == 0 for v in tB))

    # ---- 7. SFG05 side: word -> $10/$11 --------------------------------
    # SFG-05 is mapped at 0x0000, so the file offset IS the address.
    sfg = open(path.replace("YRM104", "SFG05"), "rb").read()

    def expect5(label, va, hexstr):
        want = bytes.fromhex(hexstr.replace(" ", ""))
        got = sfg[va:va + len(want)]
        check("%-54s %04X (%d B)" % (label, va, len(want)), got == want, got.hex(" "))

    expect5("0x1F33: DE = word[0..1]; C = low byte; (F9AE) = DE", 0x1F36,
            "5E 23 56 23 4B ED 53 AE F9")
    expect5("0x1E7A: (F9AE) -> $10 = H, then $11 = L", 0x1E81,
            "2A AE F9 7C 0E 10 CD C6 02 7D 0C C3 C6 02")
    expect5("0x1F4F: low-byte bit7 -> SET 7,(IY+8)  end of block", 0x1F4F,
            "CB 79 28 04 FD CB 08 FE")

    # ---- 8. derived physics -------------------------------------------
    print("\n  index = acc >> 6 (10 bits);  $10 = index >> 2, $11 = index & 3")
    print("  period = (1024 - index) x 64 master clocks "
          "(libvgm tim_A_tab, ymfm 32 ops x prescale 2)\n")
    print("  SAY byte0 -> seed  index  ticks   Timer A rate")
    rates = []
    for n, v in enumerate(tA, 1):
        acc = v << 8
        idx = acc >> 6
        ticks = 1024 - idx
        f = YM2151_CLOCK / (ticks * 64)
        rates.append(f)
        print("     %2d       %02X    %4d   %4d   %8.2f Hz" % (n, v, idx, ticks, f))

    check("Timer A rate rises monotonically over the whole 24-level table",
          all(rates[i] < rates[i + 1] for i in range(len(rates) - 1)))
    check("Timer A rate spans roughly 137..518 Hz (voice-pitch range)",
          abs(rates[0] - 137) < 1 and abs(rates[-1] - 518) < 1,
          "%.1f .. %.1f" % (rates[0], rates[-1]))

    print("\n  fine step: 0x40 = 1 index unit = %.2f Hz at the low end, "
          "%.2f Hz at the high end"
          % (YM2151_CLOCK / ((1024 - (tA[0] << 2) - 1) * 64)
             - YM2151_CLOCK / ((1024 - (tA[0] << 2)) * 64),
             YM2151_CLOCK / ((1024 - (tA[-1] << 2) - 1) * 64)
             - YM2151_CLOCK / ((1024 - (tA[-1] << 2)) * 64)))
    steps = [((tA[i + 1] - tA[i]) << 2) for i in range(len(tA) - 1)]
    print("  coarse step: 0x400 = 16 index units; one table step is %d..%d units"
          % (min(steps), max(steps)))
    print("  hold: (E190)=2 -> two records share a fine step; (E190)=1 -> one")
    print("  terminator: the last record's low byte gets +0x80 (SFG05 masks it)")

    print("\nRESULT: " + ("ALL ASSERTIONS PASS" if not failures
                          else "%d FAILURES" % len(failures)))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
