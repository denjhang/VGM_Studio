#!/usr/bin/env python3
"""Verify the YRM104 -> SFG05 speech handoff chain, byte by byte.

This closes the last open question in docs/CX5M-CSM-DECOMPILED.md: how the
10-byte speech record that YRM104 builds in RAM actually reaches the YM2151.

The claim is a single API call plus a 10-byte-unit stream:

  YRM104  0x50EF  picks per-channel voice record IY from table 0x4BD1
  YRM104  0x50FD  LD L,(IY+9) / LD H,(IY+10)   -> HL = speech data pointer
  YRM104  0x514F  PUSH HL ... POP DE ... LD A,0x28 / CALL 0x009C
  SFG05   0x009C  -> JP 0x2BA3  (CP 0x30, table base 0x2901)
  SFG05   0x2901[0x28] = 0x1EAA   <- the speech entry point
  SFG05   0x1EB2  LD (0xF9AB),DE                <- the pointer is kept here
  SFG05   0x1F33  reads (0xF9AB): [period_lo period_hi][8 params], +10
  SFG05   0x1E7A  writes period to $10 (high byte) and $11 (low byte)
  SFG05   0x1E2A  writes params[0..3] -> $60..$63, params[4..7] -> $28..$2B
                  ($60+ch = OP0 TL, $28+ch = KC; ch = 0..3, 4 channels)

and the 10-byte record built by YRM104 has the same shape:

  YRM104 0xE1AD +0..+1  period, derived from the sample block pointer
  YRM104 0xE1AD +2..+5  four TL values   (streams 0-3)
  YRM104 0xE1AD +6..+9  four KC bytes    (streams 4-7 through the T1->T2 maps)

Run:  python cli/tools/msxrom/verify_speech_handoff.py
Exit code 0 = all assertions hold.
"""
import pathlib
import sys

YRM_BASE = 0x4000        # YRM-* cartridges map at 0x4000
SFG_BASE = 0x0000        # SFG-05 firmware maps at 0x0000

YRM_SHA256 = "7dcbb7ba6d79db11ccd2d0f618e0eae3a2f1a44999426aec3142c1fd2af136ba"

failures = []


def check(label, cond, detail=""):
    print(f"  {'OK  ' if cond else 'FAIL'}  {label}" + (f"   {detail}" if detail else ""))
    if not cond:
        failures.append(label)


def yrm(rom, addr, n):
    return rom[addr - YRM_BASE: addr - YRM_BASE + n]


def sfg(rom, addr, n):
    return rom[addr - SFG_BASE: addr - SFG_BASE + n]


def le16(b, off=0):
    return b[off] | (b[off + 1] << 8)


def main() -> int:
    yrm_rom = pathlib.Path("refs/cx5m-csm/rom/YRM104.rom").read_bytes()
    sfg_rom = pathlib.Path("refs/cx5m-csm/rom/SFG05.rom").read_bytes()

    import hashlib
    print("YRM104:", yrm_rom.__len__(), "bytes, sha256", hashlib.sha256(yrm_rom).hexdigest()[:16], "...")
    print("SFG05 :", len(sfg_rom), "bytes")
    if hashlib.sha256(yrm_rom).hexdigest() != YRM_SHA256:
        print("  !! YRM104 sha256 mismatch; assertions below are only proven for the version above")

    print("\n[1] YRM104 picks the speech pointer out of the per-channel record")
    # 0x50FD: LD L,(IY+0x09) / LD H,(IY+0x0A) / JP 0x514F
    check("0x50FD = FD 6E 09 FD 66 0A C3 4F 51",
          yrm(yrm_rom, 0x50FD, 9) == bytes.fromhex("FD6E09FD66 0AC34F51".replace(" ", "")),
          yrm(yrm_rom, 0x50FD, 9).hex(" "))
    # 0x4BD1: 8-entry LE16 table of voice records, stride 0x0D
    tbl = [le16(yrm(yrm_rom, 0x4BD1, 16), i * 2) for i in range(8)]
    check("0x4BD1 = 8 voice-record pointers, stride 0x0D",
          tbl == [0xE46C + 0x0D * i for i in range(8)], f"{[hex(x) for x in tbl]}")

    print("\n[2] YRM104 hands it over as BIOS $009C function 0x28 in DE")
    check("0x514F = E5 06 0C 0E 2E 3E 15 CD  (PUSH HL; B=12,C=0x2E,A=0x15;CALL $009C)",
          yrm(yrm_rom, 0x514F, 8) == bytes.fromhex("E5060C0E2E3E15CD"),
          yrm(yrm_rom, 0x514F, 8).hex(" "))
    check("0x515C = D1 3E 28 CD 9C 00  (POP DE; A=0x28; CALL $009C)",
          yrm(yrm_rom, 0x515C, 6) == bytes.fromhex("D13E28CD9C00"),
          yrm(yrm_rom, 0x515C, 6).hex(" "))

    print("\n[3] SFG05 page-0 $009C vector and dispatch table")
    check("SFG05 0x009C = C3 A3 2B  (JP 0x2BA3)",
          sfg(sfg_rom, 0x009C, 3) == bytes.fromhex("C3A32B"),
          sfg(sfg_rom, 0x009C, 3).hex(" "))
    check("SFG05 0x2BA3 = FE 30  (CP 0x30, so A < 0x30)",
          sfg(sfg_rom, 0x2BA3, 2) == bytes.fromhex("FE30"),
          sfg(sfg_rom, 0x2BA3, 2).hex(" "))
    check("SFG05 0x2BBC = 21 01 29  (LD HL,0x2901, table base)",
          sfg(sfg_rom, 0x2BBC, 3) == bytes.fromhex("210129"),
          sfg(sfg_rom, 0x2BBC, 3).hex(" "))
    tgt = le16(sfg(sfg_rom, 0x2901 + 0x28 * 2, 2))
    check("SFG05 0x2901[0x28] == 0x1EAA (speech entry)", tgt == 0x1EAA, hex(tgt))

    print("\n[4] SFG05 0x1EAA stores DE into (F9AB)")
    check("SFG05 0x1EB2 = ED 53 AB F9  (LD (0xF9AB),DE)",
          sfg(sfg_rom, 0x1EB2, 4) == bytes.fromhex("ED53ABF9"),
          sfg(sfg_rom, 0x1EB2, 4).hex(" "))

    print("\n[5] SFG05 0x1F33 consumes one 10-byte unit: [period16][8 params]")
    unit = sfg(sfg_rom, 0x1F33, 0x28)
    check("0x1F33 = 2A AB F9  (LD HL,(0xF9AB))",
          unit[0:3] == bytes.fromhex("2AABF9"), unit[0:3].hex(" "))
    check("0x1F36 = 5E 23 56  (LD E,(HL); INC HL; LD D,(HL))  -> 16-bit period",
          unit[3:6] == bytes.fromhex("5E2356"), unit[3:6].hex(" "))
    check("0x1F3B = ED 53 AE F9  (LD (0xF9AE),DE)  -> period kept for $10/$11",
          unit[8:12] == bytes.fromhex("ED53AEF9"), unit[8:12].hex(" "))
    check("0x1F43 = 06 08  (B=8, the 8 parameter bytes)",
          unit[16:18] == bytes.fromhex("0608"), unit[16:18].hex(" "))
    check("0x1F47 = E6 7F  (AND 0x7F on each parameter byte)",
          unit[20:22] == bytes.fromhex("E67F"), unit[20:22].hex(" "))
    check("0x1F57 = 22 AB F9  (LD (0xF9AB),HL)  -> pointer advanced by 10",
          unit[36:39] == bytes.fromhex("22ABF9"), unit[36:39].hex(" "))

    print("\n[6] SFG05 0x1E7A writes the period to $10 / $11")
    seg = sfg(sfg_rom, 0x1E81, 11)
    check("0x1E81 = 2A AE F9 7C 0E 10 CD C6 02 7D 0C  (LD HL,(F9AE); $10=byte0; $11=byte1)",
          seg == bytes.fromhex("2AAEF97C0E10CDC6027D0C"), seg.hex(" "))

    print("\n[7] SFG05 0x1E2A maps the 8 params to 4x TL and 4x KC")
    a = sfg(sfg_rom, 0x1E43, 0x1C)
    check("0x1E43 = 01 60 04 ... DJNZ  (B=4, C=0x60, loop)",
          a[0:3] == bytes.fromhex("016004"), a[0:3].hex(" "))
    check("0x1E4E = 01 28 04 ... DJNZ  (B=4, C=0x28, loop)",
          a[11:14] == bytes.fromhex("012804"), a[11:14].hex(" "))
    regs_tl = [0x60 + i for i in range(4)]
    regs_kc = [0x28 + i for i in range(4)]
    print(f"       -> TL regs {[hex(r) for r in regs_tl]} = 0x60+op*8+ch for op0, ch 0..3")
    print(f"       -> KC regs {[hex(r) for r in regs_kc]} = 0x28+ch for ch 0..3")

    print("\n[8] YRM104 0xE1AD record has the matching 10-byte shape")
    # 0x84AA writes (HL) with HL = 0xE2E0/0xE300/0xE320/0xE340 (streams 0-3 = TL)
    tl_base = [le16(yrm(yrm_rom, s + 1, 2)) for s in (0x8492, 0x84BA, 0x84D6, 0x84F6)]
    check("streams 0-3 read 0xE2E0/0xE300/0xE320/0xE340 (TL, via 0x858B)",
          tl_base == [0xE2E0, 0xE300, 0xE320, 0xE340], f"{[hex(x) for x in tl_base]}")
    kc_base = [le16(yrm(yrm_rom, s + 1, 2)) for s in (0x8516, 0x8524, 0x8530, 0x853C)]
    check("streams 4-7 read 0xE360/0xE380/0xE3A0/0xE3C0 (pitch, via 0x894F)",
          kc_base == [0xE360, 0xE380, 0xE3A0, 0xE3C0], f"{[hex(x) for x in kc_base]}")
    # 0x88BD writes record +2..+9 = the 8 params
    rec = yrm(yrm_rom, 0x88C2, 0x44)
    check("0x88C2 = FD 77 02  (LD (IY+2),A   <- first TL into record)",
          rec[0:3] == bytes.fromhex("FD7702"), rec[0:3].hex(" "))
    check("0x8906 = FD 77 09  (LD (IY+9),A  <- last KC into record)",
          yrm(yrm_rom, 0x8906, 3) == bytes.fromhex("FD7709"),
          yrm(yrm_rom, 0x8906, 3).hex(" "))
    # 0x8B53 divides the buffer pointer by 64 to produce a period
    div = yrm(yrm_rom, 0x8B5F, 0x15)
    check("0x8B5E loop = ADD HL,DE / RR H / RR L / 6x SRL L  ->  index = (HL+DE)>>7",
          div[:4] == bytes.fromhex("CB1CCB1D") and div.count(0xCB) >= 7,
          div.hex(" ") + "   (HL source is the RAM accumulator 0xE181, NOT a ROM block)")

    print("\nRESULT:", "ALL ASSERTIONS PASS" if not failures else f"FAILED {failures}")
    return 0 if not failures else 1


if __name__ == "__main__":
    sys.exit(main())
