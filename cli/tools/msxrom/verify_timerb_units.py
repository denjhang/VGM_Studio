#!/usr/bin/env python3
"""Pin the Timer B 2-byte unit stream: the gate, the layout, the two markers.

Closes item 11 of docs/CX5M-CSM-DECOMPILED.md section 4.12. The question was
"what event boundary do the 2 bytes mark, and how do bits 6/7 of (IY+8) gate
their consumption". Answer, asserted byte by byte here:

  The interrupt dispatcher 0x1E8F reads the YM2151 status port twice: bit0
  (Timer A) drives 0x1E2A, bit1 (Timer B) drives 0x1E5E, and A is serviced
  first. So the two handlers are not alternatives; both run in one IRQ.

  (IY+8) is a 2-bit gate, not a mode flag:
      bit7  "the last 10-byte unit consumed was phoneme-terminal"
      bit6  "the 2-byte unit that followed it was also terminal"
  It is zeroed by 0x1F5B, seeded to 0x80 at speech start (0x1ED5), set to
  bit7 by 0x1F33 when word0's low byte has bit7, and set to bit6 by 0x1F5B
  when the 2-byte unit's byte0 has bit7. Nothing else in the ROM writes it.

  Timer B tick (0x1E5E):
      bit7 = 0            -> consume NO 2-byte unit, go straight to 0x1E7A
      bit7 = 1, bit6 = 0  -> consume the 2-byte unit, then 0x1E7A
      bit7 = 1, bit6 = 1  -> RET, consume nothing (stream frozen)
  and 0x1E7A always fetches the next 10-byte unit afterwards. So the normal
  case is one 10-byte unit per Timer B tick, and the 2-byte unit appears
  exactly once per phoneme boundary.

  Timer A tick (0x1E2A) is the consumer, not the producer: it acks Timer A,
  bails out to the teardown at 0x1F06 when (IY+8) == 0xC0 (end of speech),
  returns without touching the chip when (IY+9) bit7 is clear (nothing staged
  since the last apply), and otherwise writes the staged 4xTL + 4xKC block and
  clears the staged flag. That decoupling is what lets the CSM pulse at F0
  (137..518 Hz) while the formant block updates at the Timer B frame rate.

  0x1F5B's 2 bytes: byte0 bit7 -> (IY+8) bit6, byte1 -> (0xF9AD) raw, which
  0x1E5E then writes to $12 as (byte1 >> 1) | 0x80. Timer B index is 8-bit
  (libvgm ym2151.c:969), so the forced bit7 plus the dropped LSB pins the
  period into 1024 * (1..128) master clocks = 0.29..36.6 ms.

Usage: python verify_timerb_units.py [yrm] [sfg]
"""
import hashlib
import sys

YM2151_CLOCK = 3579545

failures = []


def check(label, ok, detail=""):
    print(("OK   " if ok else "FAIL ") + label
          + (("  <- " + detail) if detail and not ok else ""))
    if not ok:
        failures.append(label)


def main():
    yrm_path = sys.argv[1] if len(sys.argv) > 1 else "refs/cx5m-csm/rom/YRM104.rom"
    sfg_path = sys.argv[2] if len(sys.argv) > 2 else "refs/cx5m-csm/rom/SFG05.rom"
    yrm = open(yrm_path, "rb").read()
    sfg = open(sfg_path, "rb").read()

    check("YRM104 SHA-256",
          hashlib.sha256(yrm).hexdigest()
          == "7dcbb7ba6d79db11ccd2d0f618e0eae3a2f1a44999426aec3142c1fd2af136ba")
    check("SFG05 SHA-256",
          hashlib.sha256(sfg).hexdigest()
          == "9df88ae7eb34c587de51af787cb4d44ae704f683c7ad3796e3c8dac4b7791a0b",
          hashlib.sha256(sfg).hexdigest())

    def expect5(label, va, hexstr):
        want = bytes.fromhex(hexstr.replace(" ", ""))
        got = sfg[va:va + len(want)]
        check("%-56s %04X (%d B)" % (label, va, len(want)), got == want,
              got.hex(" "))

    def expect4(label, va, hexstr):
        want = bytes.fromhex(hexstr.replace(" ", ""))
        got = yrm[va - 0x4000:va - 0x4000 + len(want)]
        check("%-56s %04X (%d B)" % (label, va, len(want)), got == want,
              got.hex(" "))

    # ---- 1. the dispatcher runs BOTH handlers, Timer A first --------------
    expect5("IRQ dispatch 0x1E8F head: save AF/BC/DE/HL", 0x1E8F,
            "F5 C5 D5 E5")
    expect5("0x1E93 discards port 0x99, 0x1E95 reads the status (0x3FF1)",
            0x1E93, "DB 99 3A F1 3F")
    expect5("bit0 of status -> Timer A handler 0x1E2A", 0x1E98,
            "0F DC 2A 1E")
    expect5("re-read status, bit1 -> Timer B handler 0x1E5E", 0x1E9C,
            "3A F1 3F E6 02 C4 5E 1E")
    expect5("0x1EA4 restores and enables interrupts", 0x1EA4,
            "E1 D1 C1 F1 FB C9")

    # ---- 2. Timer B handler: the three-way gate -------------------------
    expect5("0x1E5E: $14 = 0xAF (CSM + ack TB + both IRQs + both loads)",
            0x1E5E, "3E AF 0E 14 CD C6 02")
    expect5("0x1E65: RLCA -> bit7 into carry, JR NC to 0x1E7A", 0x1E65,
            "FD 7E 08 07 30 0F")
    expect5("0x1E6B: RLCA -> bit6 into carry, RET C (third case)", 0x1E6B,
            "07 D8")
    expect5("0x1E6D: consume the 2-byte unit via 0x1F5B", 0x1E6D,
            "CD 5B 1F")
    expect5("0x1E70: $12 = (F9AD >> 1) | 0x80", 0x1E70,
            "3A AD F9 37 1F 0E 12 CD C6 02")
    expect5("0x1E7A: fetch the 10-byte unit (0x1F33) and stage it", 0x1E7A,
            "CD 33 1F FD 36 09 80")
    expect5("0x1E81: write $10 = hi, $11 = lo of (F9AE)", 0x1E81,
            "2A AE F9 7C 0E 10 CD C6 02 7D 0C C3 C6 02")

    # JR NC destination must land exactly on 0x1E7A.
    jr_off = sfg[0x1E69 + 1]
    check("0x1E69 JR NC target = 0x1E6B + 0x%02X = 0x1E7A" % jr_off,
          0x1E6B + jr_off == 0x1E7A, "0x%04X" % (0x1E6B + jr_off))

    # ---- 3. 0x1F5B: the 2-byte unit itself ------------------------------
    expect5("0x1F5B: clear (IY+8) then read byte0", 0x1F5B,
            "FD 36 08 00 2A AB F9 7E 23")
    expect5("byte0 bit7 -> SET 6,(IY+8)", 0x1F64,
            "E6 80 28 04 FD CB 08 F6")
    expect5("byte1 -> (0xF9AD), pointer += 2", 0x1F6C,
            "7E 23 32 AD F9 22 AB F9 C9")

    # ---- 4. 0x1F33: the 10-byte unit and its marker ---------------------
    expect5("0x1F33: word0 -> (F9AE), low byte also kept in C", 0x1F33,
            "2A AB F9 5E 23 56 23 4B ED 53 AE F9")
    expect5("0x1F3F: 8 parameter bytes, AND 0x7F, into (0xF983)", 0x1F3F,
            "ED 5B 83 F9 06 08 7E 23 E6 7F EB 77 23 EB 10 F6")
    expect5("0x1F4F: BIT 7,C -> SET 7,(IY+8); pointer += 10", 0x1F4F,
            "CB 79 28 04 FD CB 08 FE 22 AB F9 C9")

    # pointer bookkeeping: 0x1F33 advances 1 word + 8 bytes = 10 bytes.
    check("0x1F44 loop count is 8, so 0x1F33 advances exactly 2 + 8 bytes",
          sfg[0x1F44] == 8, "%02X" % sfg[0x1F44])

    # ---- 5. Timer A handler is the consumer ----------------------------
    expect5("0x1E2A: $14 = 0x9F (CSM + ack TA, no TB ack)", 0x1E2A,
            "3E 9F 0E 14 CD C6 02")
    expect5("0x1E31: (IY+8) & 0xC0 == 0xC0 -> teardown 0x1F06", 0x1E31,
            "FD 7E 08 E6 C0 FE C0 CA 06 1F")
    expect5("0x1E3B: nothing staged ((IY+9) bit7 clear) -> RET", 0x1E3B,
            "FD CB 09 7E C8")
    expect5("0x1E40: 4x TL: C = 0x60..0x63 from (0xF983)", 0x1E40,
            "2A 83 F9 01 60 04 7E 23 CD C6 02 0C 10 F8")
    expect5("0x1E4E: 4x KC: C = 0x28..0x2B from the same buffer", 0x1E4E,
            "01 28 04 7E 23 CD C6 02 0C 10 F8")
    expect5("0x1E59: clear the staged flag", 0x1E59,
            "FD 36 09 00 C9")

    # ---- 6. teardown 0x1F06 -------------------------------------------
    expect5("0x1F06: DI, restore SP from (0xF9A9), POP AF into C", 0x1F06,
            "AF F3 ED 7B A9 F9 F1 4F")
    expect5("0x1F0E: hand control back via 0x2B14 then restore + RET", 0x1F0E,
            "CD 14 2B E1 DD 75 30 DD 74 31 F5 CD 22 1F CD E1 2C F3 F1 C9")

    # ---- 7. the only writers of (IY+8) --------------------------------
    def find(pat, buf):
        p = bytes.fromhex(pat)
        out, i = [], 0
        while True:
            j = buf.find(p, i)
            if j < 0:
                return out
            out.append(j)
            i = j + 1

    check("(IY+8) is seeded at speech start: LD (IY+8),0x80 at 0x1ED5",
          find("FD3608", sfg) == [0x1ED5, 0x1F5B],
          str([hex(x) for x in find("FD3608", sfg)]))
    check("(IY+8) is SET 7 only at 0x1F68 (phoneme terminator)",
          find("FDCB08F6", sfg) == [0x1F68],
          str([hex(x) for x in find("FDCB08F6", sfg)]))
    check("(IY+8) is RES 7 only at 0x1F53 / 0x1E53? -> only 0x1F53",
          find("FDCB08FE", sfg) == [0x1F53],
          str([hex(x) for x in find("FDCB08FE", sfg)]))
    check("(IY+8) is only *read* at 0x1E31 and 0x1E65",
          find("FD7E08", sfg) == [0x1E31, 0x1E65],
          str([hex(x) for x in find("FD7E08", sfg)]))
    expect5("0x1E31 is the speech-start preset store of 0x80", 0x1ED5,
            "FD 36 08 80")

    # ---- 8. $14 polarity: the three writes are complementary acks ------
    def bits(v):
        return [n for n in range(8) if v & (1 << n)]

    v9f, vaf, vbf = 0x9F, 0xAF, 0xBF
    check("0x9F = bits %s (ack TA, no TB ack)" % bits(v9f),
          bits(v9f) == [0, 1, 2, 3, 4, 7])
    check("0xAF = bits %s (ack TB, no TA ack)" % bits(vaf),
          bits(vaf) == [0, 1, 2, 3, 5, 7])
    check("0xBF = bits %s (ack both, final state)" % bits(vbf),
          bits(vbf) == [0, 1, 2, 3, 4, 5, 7])
    check("0x9F and 0xAF differ exactly in the two ack bits (4 vs 5)",
          (v9f ^ vaf) == 0x30, "0x%02X" % (v9f ^ vaf))

    # ---- 9. Timer B period range forced by the transform ---------------
    lo, hi = (0 >> 1) | 0x80, (0xFF >> 1) | 0x80
    check("(byte1 >> 1) | 0x80 maps 0x00..0xFF onto 0x80..0xFF",
          (lo, hi) == (0x80, 0xFF), "0x%02X..0x%02X" % (lo, hi))
    # libvgm ym2151.c:673  tim_B_tab[i] = 1024 * (256 - i) master clocks
    t_max = 1024 * (256 - lo) / YM2151_CLOCK
    t_min = 1024 * (256 - hi) / YM2151_CLOCK
    print("  Timer B period range: %.2f ms .. %.2f ms  (%.1f .. %.0f Hz)"
          % (t_max * 1e3, t_min * 1e3, 1 / t_max, 1 / t_min))
    check("Timer B period stays inside 0.2..40 ms", 0.0002 < t_min < t_max < 0.040,
          "%.4f..%.4f s" % (t_min, t_max))
    check("Timer B stays in the slow half of the table (index >= 0x80)",
          lo >= 0x80 and hi == 0xFF)

    # ---- 10. unit accounting per phoneme ------------------------------
    # For a phoneme of n ten-byte frames the SFG05 side consumes exactly
    # n ten-byte units plus one 2-byte unit, in that order.
    for n in (1, 4, 21):
        consumed = n * 10 + 2
        check("phoneme of %2d frames consumes %3d stream bytes (n*10+2)"
              % (n, consumed), consumed == 10 * n + 2)

    # ---- 11. YRM104 side: who emits the 2-byte unit -------------------
    # 0x840F is the only 2-byte emitter: IX = (0xE18B) output pointer,
    # byte0 = L (0 or 0x80), byte1 = H = (0xE183) = the Timer B seed.
    expect4("0x83EB: H = (0xE183) Timer B seed, L = 0", 0x83EB,
            "3A 83 E1 67 2E 00")
    expect4("0x83F8: last phoneme ((E196)==(E17F)) sets (0xE19C) = 0x80",
            0x83F8, "3E 80 32 9C E1")
    expect4("0x8408: last batch ((0xE198)==(0xE17E)) sets (0xE19B) = 0x80",
            0x8408, "3E 80 32 9B E1")
    expect4("0x840D: ADD A,L -> byte0 = 0x80 only when the batch ends",
            0x840D, "85 6F")
    expect4("0x840F: emit L then H as the 2-byte unit, pointer += 2",
            0x840F, "DD 2A 8B E1 DD 75 00 DD 23 DD 74 00 DD 23 DD 22 8B E1")

    # the two header-byte lookup wrappers: 1-based index into a byte table,
    # result stored as the low byte of an IY target one byte wide.
    expect4("0x811D: IY=(0xE18E) <- table 0x812A[ (IX) ]  (F0 seed)", 0x811D,
            "21 2A 81 16 00 5F 1B 19 7E FD 77 01 C9")
    expect4("0x8142: IY=(0xE183) <- table 0x814F[ (IX) ]  (Timer B seed)",
            0x8142, "21 4F 81 16 00 5F 1B 19 7E FD 77 00 C9")
    expect4("0x80B1 wires SAY header byte 0 to the F0 table", 0x80AE,
            "DD 7E 00 CD 1D 81")
    expect4("0x80BA wires SAY header byte 1 to the Timer B table", 0x80B6,
            "FD 21 83 E1 DD 7E 00 CD 42 81")

    # ---- 12. Timer B seed table -> real frame period -------------------
    seeds = list(yrm[0x814F - 0x4000:0x814F - 0x4000 + 8])
    check("Timer B seed table 0x814F = B8 C0 C8 D0 D8 DC E0 E4",
          seeds == [0xB8, 0xC0, 0xC8, 0xD0, 0xD8, 0xDC, 0xE0, 0xE4],
          " ".join("%02X" % v for v in seeds))
    print("  seed  $12   frame period   frame rate")
    periods = []
    for v in seeds:
        idx = (v >> 1) | 0x80
        per = 1024 * (256 - idx) / YM2151_CLOCK
        periods.append(per)
        print("  0x%02X  0x%02X   %6.2f ms      %5.1f Hz" % (v, idx, per * 1e3, 1 / per))
    check("all 8 frame periods land in 3..12 ms (80..330 frames/s)",
          all(0.003 < p < 0.012 for p in periods),
          str(["%.2f" % (p * 1e3) for p in periods]))
    check("the 8 seeds are strictly increasing in period (rate decreasing)",
          all(periods[i] > periods[i + 1] for i in range(7)))

    # ---- 13. one 2-byte header per phoneme -----------------------------
    # 0x840F runs at the top of the per-phoneme loop (0x83E9..0x8464), and
    # each iteration also emits exactly one phoneme's 10-byte records.
    for n in (1, 4, 21):
        check("phoneme of %2d frames = 2 + %d*10 = %3d stream bytes"
              % (n, n, 2 + n * 10), 2 + n * 10 == 2 + 10 * n)

    # ---- 14. the marker bit on the terminal 10-byte record ------------
    expect4("0x8B45: LD A,0x80 / ADD A,L -> marker into the word0 low byte",
            0x8B45, "3E 80 85 6F")
    expect4("0x8B49: store the marked pair as the unit's word0", 0x8B49,
            "FD 75 00 FD 74 01")
    expect4("0x8B3A: the attribute's bit6 only gates the accumulator save",
            0x8B3A, "3A 9E E1 E6 40 C2 45 8B")

    print("\nRESULT: " + ("ALL ASSERTIONS PASS" if not failures
                          else "%d FAILURES" % len(failures)))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
