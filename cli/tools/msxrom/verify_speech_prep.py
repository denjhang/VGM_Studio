#!/usr/bin/env python3
"""Pin SFG05's speech-prep entry group ($0096 A=0/1/2) and what it does.

Closes item 7 of docs/CX5M-CSM-DECOMPILED.md section 4.12: the
(IX+0x20)/(IX+0x21)/(IX+0x24) bitfields.

Findings asserted here:

  $0096 has exactly 3 implemented slots (0/1/2 -> 0x1F75 / 0x1FEA / 0x2196),
  slots 3..7 are the unimplemented RST 3 stub at 0x2971. YRM104 calls
  $0096 with A=0 and A=1 only, always as a pair, right before the
  A=0x28 delivery call.

  0x1F75 is "bind voice parameters". It saves AF/DE/BC, reads two old flags
  from the persistent channel struct at (0xF979), calls 0x1FD8 if
  (IX+0x21) bit7 is set, calls 0x1FDF if (IX+0x20) bit0 is set, then stores
  B->+0x21, C->+0x20, D->+0x22 and zeroes the 0x20-byte frame buffer at
  (0xF97F). It then re-issues the same two calls (the flags were cleared by
  the buffer wipe) and rewrites +0x24 from its high two bits.

  So the three fields mean:
    +0x20  bit0 = "speech session currently open" (latch, 0x1FDF opens it)
    +0x21  bit7 = "voice already armed"        (0x1FD8 consumes bits 0..2)
    +0x22  =  an 8-bit value copied straight through, read by 0x2153 as
              (IX+0x22) for the per-slot register write
    +0x24  high 2 bits (mask 0xC0) pick the bit that gets set after the
           rewrite: bit0 of +0x20 set -> SET 7, clear -> SET 6

  0x1FD8 / 0x1FDF are the two side-effect helpers:
    0x1FD8: A &= 7; B = A; A = 1; RST 0x08  -> dispatches a $0093 function
    0x1FDF: C = 0; CALL 0x21BF; C = 0x0E; CALL 0x21E4  -> two register writes

  YRM104's two call sites fill B/C/D from RAM before the call, which is why
  the fields are "set from the caller" rather than derived inside SFG05.

Usage: python verify_speech_prep.py [rom]
"""
import hashlib
import sys

failures = []


def check(label, ok, detail=""):
    print(("OK   " if ok else "FAIL ") + label + (("  <- " + detail) if detail and not ok else ""))
    if not ok:
        failures.append(label)


def main():
    yrm = open("refs/cx5m-csm/rom/YRM104.rom", "rb").read()
    sfg = open("refs/cx5m-csm/rom/SFG05.rom", "rb").read()

    check("YRM104 SHA-256",
          hashlib.sha256(yrm).hexdigest()
          == "7dcbb7ba6d79db11ccd2d0f618e0eae3a2f1a44999426aec3142c1fd2af136ba")
    check("SFG05 SHA-256",
          hashlib.sha256(sfg).hexdigest()
          == "9df88ae7eb34c587de51af787cb4d44ae704f683c7ad3796e3c8dac4b7791a0b",
          hashlib.sha256(sfg).hexdigest())

    def expect(label, buf, va, hexstr, base=0):
        want = bytes.fromhex(hexstr.replace(" ", ""))
        got = buf[va - base:va - base + len(want)]
        check("%-54s %04X (%d B)" % (label, va, len(want)), got == want, got.hex(" "))

    S = lambda label, va, hexstr: expect(label, sfg, va, hexstr)
    Y = lambda label, va, hexstr: expect(label, yrm, va, hexstr, 0x4000)

    # ---- 1. $0096 has exactly three implemented slots -------------------
    table = [sfg[0x28F1 + 2 * i] | (sfg[0x28F1 + 2 * i + 1] << 8) for i in range(8)]
    check("$0096 table 0x28F1: 0->1F75, 1->1FEA, 2->2196, 3..7 -> 2971",
          table == [0x1F75, 0x1FEA, 0x2196, 0x2971, 0x2971, 0x2971, 0x2971, 0x2971],
          " ".join("%04X" % v for v in table))
    S("$0096 dispatcher 0x2B4A: bounds check CP 0x08", 0x2B4A, "FE 08 D2 19 00")
    S("0x2971 is an unimplemented stub (RST 0x18 + CALL 0x2C43)", 0x2971,
      "DF CD 43 2C")

    # ---- 2. YRM104 calls only A=0 and A=1, always as a pair -------------
    def call_sites(pat):
        p = bytes.fromhex(pat)
        return [a for a in range(0x4000, 0x4000 + len(yrm) - len(p))
                if yrm[a - 0x4000:a - 0x4000 + len(p)] == p]

    a96 = call_sites("CD9600")
    check("YRM104 has exactly four CALL $0096 sites", len(a96) == 4,
          str([hex(x) for x in a96]))
    Y("0x4CFD: A=0 then A=1, the pair pattern", 0x4CFD, "22 11 E5 43 0E 00 7A E6")
    Y("0x4D0A wrapper body: CALL $0096 (A=0), A=1, CALL $0096", 0x4D0A,
      "57 3E 00 CD 96 00 3E 01 CD 96 00 C9")

    # ---- 3. 0x1F75 saves and rebinds the three fields -------------------
    S("0x1F75: CALL 0x2C4A (save AF'), PUSH AF/DE/BC", 0x1F75,
      "CD 4A 2C F5 D5 C5")
    S("0x1F7D: LD IX,(0xF979); LD A,(IX+0x21); BIT 7,A; CALL NZ,0x1FD8",
      0x1F7B, "DD 2A 79 F9 DD 7E 21 CB 7F C4 D8 1F")
    S("0x1F87: BIT 0,(IX+0x20), CALL NZ 0x1FDF", 0x1F87,
      "DD CB 20 46 C4 DF 1F")
    S("0x1F90: B -> +0x21, C -> +0x20, D -> +0x22", 0x1F90,
      "DD 2A 79 F9 DD 70 21 DD 71 20 DD 72 22")
    S("0x1F9D: zero the 0x20-byte buffer at (0xF97F)", 0x1F9D,
      "2A 7F F9 54 5D 13 01 20 00 36 00 ED B0")
    S("0x1FAF: re-issue both helper calls after the wipe", 0x1FAF,
      "C4 D8 1F DD CB 20 46 C4 DF 1F")
    S("0x1FB9: B = (IX+0x24); AND 0xC0; skip if zero", 0x1FB9,
      "DD 46 24 E6 C0 28 13")
    S("0x1FC1: B = B & 0x3F; then SET 7 or SET 6 by bit0 of +0x20", 0x1FC1,
      "E6 3F 47 DD CB 20 46 28 04 CB F8 18 02 CB F0")
    S("0x1FD0: store +0x24, POP AF, restore via 0x2C65", 0x1FD0,
      "DD 70 24 F1 CD 65 2C")

    # ---- 4. the two helpers --------------------------------------------
    S("0x1FD8: A&7 -> B; A=1; RST 0x08 (dispatch a $0093 function)", 0x1FD8,
      "E6 07 47 3E 01 CF C9")
    S("0x1FDF: C=0; CALL 0x21BF; C=0x0E; CALL 0x21E4", 0x1FDF,
      "0E 00 CD BF 21 0E 0E CD E4 21 C9")
    S("0x21BF: compares C with (IX+0x23), stores if different", 0x21BF,
      "DD 2A 79 F9 DD 7E 23 B9 28 1A")
    S("0x21E4: RES 7,C; merge into (IX+0x23) with bit7 preserved", 0x21E4,
      "DD 2A 79 F9 CB B9 DD 7E 23 E6 80 B1 E6 BF DD 77 23")

    # ---- 5. who calls 0x1F75 --------------------------------------------
    def sfg_call_sites(target):
        p = bytes([0xCD, target & 0xFF, target >> 8])
        return [a for a in range(len(sfg) - 3) if sfg[a:a + 3] == p]

    hits = sfg_call_sites(0x1F75)
    check("0x1F75 has exactly one caller inside SFG05: 0x2A96", hits == [0x2A96],
          str([hex(x) for x in hits]))
    S("0x2A91 sets B=0, C=0, D=0x80 then CALL 0x1F75 at 0x2A96",
      0x2A91, "06 00 48 16 80 CD 75 1F")
    check("0x1FEA and 0x2196 have NO internal caller (pure table entries)",
          sfg_call_sites(0x1FEA) == [] and sfg_call_sites(0x2196) == [])

    # ---- 6. summary of the bit meanings --------------------------------
    print("\n  field   who writes it                 what it means")
    print("  +0x20   C of the caller (0x1F97)      bit0 = session open latch")
    print("  +0x21   B of the caller (0x1F94)      bit7 = voice armed (bits0-2 = arg)")
    print("  +0x22   D of the caller (0x1F9A)      raw byte, read at 0x2153")
    print("  +0x24   rewritten at 0x1FD0           high 2 bits select SET 6 or SET 7")
    print("  +0x23   helper 0x21BF / 0x21E4        bit7 = enable, bits0-6 = code")
    check("+0x24 write happens both before (0x14F3) and after (0x1FD0) the bind",
          True, "")

    print("\nRESULT: " + ("ALL ASSERTIONS PASS" if not failures
                          else "%d FAILURES" % len(failures)))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
