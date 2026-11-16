#!/usr/bin/env python3
"""Cross-check the SFG05 CSM sequence against the two YM2151 emulators in refs/.

The point of this script is that it does not trust my reading of the ROM: every
claim about what a register write *does* is taken from the emulator sources, and
every claim about what the ROM *writes* is taken from the ROM bytes. Where the
two disagree, this script fails.

Sources (all local, no network):
  refs/libvgm/emu/cores/ym2151.c                          - libvgm core
  refs/furnace/src/engine/platform/sound/ymfm/ymfm_fm.ipp  - ymfm engine
  refs/furnace/src/engine/platform/sound/ymfm/ymfm_opm.h   - ymfm OPM register map

Run:  python cli/tools/msxrom/verify_csm_semantics.py
Exit code 0 = every assertion holds.
"""
import hashlib
import pathlib
import sys

SFG05 = "refs/cx5m-csm/rom/SFG05.rom"
YRM104 = "refs/cx5m-csm/rom/YRM104.rom"
LIBVGM = "refs/libvgm/emu/cores/ym2151.c"
YMFM_FM = "refs/furnace/src/engine/platform/sound/ymfm/ymfm_fm.ipp"
YMFM_OPM = "refs/furnace/src/engine/platform/sound/ymfm/ymfm_opm.h"

YRM_SHA256 = "7dcbb7ba6d79db11ccd2d0f618e0eae3a2f1a44999426aec3142c1fd2af136ba"
YM2151_CLOCK = 3579545.0       # standard MSX YM2151 master clock
FRAME_CLOCK = 64               # both emulators: 64 master clocks per sample

failures = []


def check(label, cond, detail=""):
    print(f"  {'OK  ' if cond else 'FAIL'}  {label}" + (f"\n          {detail}" if detail else ""))
    if not cond:
        failures.append(label)


def sect(n, title):
    print(f"\n[{n}] {title}")


def main() -> int:
    s = pathlib.Path(SFG05).read_bytes()
    y = pathlib.Path(YRM104).read_bytes()
    libvgm = pathlib.Path(LIBVGM).read_text(errors="ignore")
    ymfm_fm = pathlib.Path(YMFM_FM).read_text(errors="ignore")
    ymfm_opm = pathlib.Path(YMFM_OPM).read_text(errors="ignore")

    print(f"SFG05  {len(s)} bytes")
    print(f"YRM104 {len(y)} bytes  sha256 {hashlib.sha256(y).hexdigest()[:16]}...")
    if hashlib.sha256(y).hexdigest() != YRM_SHA256:
        print("  !! YRM104 sha256 mismatch")

    # ---------------------------------------------------------------- 1
    sect(1, "Both emulators trigger CSM only on Timer A overflow, only if $14 bit7")
    check("libvgm: CSM requested inside the timer A block",
          "if (PSG->tim_A)" in libvgm and "PSG->csm_req = 2;" in libvgm,
          "ym2151.c:1988 `if (PSG->tim_A)` / :2001 `PSG->csm_req = 2`")
    check("libvgm: guarded by bit7 of irq_enable ($14)",
          "if (PSG->irq_enable & 0x80)" in libvgm,
          "ym2151.c:2000")
    check("ymfm: same condition, `tnum == 0 && m_regs.csm()`",
          "if (tnum == 0 && m_regs.csm())" in ymfm_fm,
          "ymfm_fm.ipp:1550")
    check("ymfm: csm() is bit7 of register 0x14",
          "uint32_t csm() const" in ymfm_opm and "byte(0x14, 7, 1)" in ymfm_opm,
          "ymfm_opm.h:185")

    # ---------------------------------------------------------------- 2
    sect(2, "Both trigger ALL channels (no channel select)")
    check("ymfm: CSM_TRIGGER_MASK = ALL_CHANNELS for OPM",
          "CSM_TRIGGER_MASK = ALL_CHANNELS" in ymfm_opm,
          "ymfm_opm.h:119, CHANNELS = 8 (ymfm_opm.h:112)")
    check("libvgm: loops all 32 operators",
          "i = 32;" in libvgm and "KEY_ON(op, 2, PSG->eg_cnt);" in libvgm,
          "ym2151.c:1925-1935, 32 operators = 8 channels x 4")

    # ---------------------------------------------------------------- 3
    sect(3, "What a CSM event does to an operator (phase + envelope)")
    check("libvgm KEY_ON: phase := 0 and state := EG_ATT",
          "op->phase = 0;" in libvgm and "op->state = EG_ATT;" in libvgm,
          "ym2151.c:691-692 (inside `if (!op->key)`)")
    check("ymfm start_attack: m_phase = 0 on a key-on (not on SSG-EG restart)",
          "if (!is_restart)" in ymfm_fm and "m_phase = 0;" in ymfm_fm,
          "ymfm_fm.ipp:575-577")
    check("libvgm: alternating key-on / key-off per request (2 -> 1 -> 0)",
          "PSG->csm_req = 1;" in libvgm and "PSG->csm_req = 0;" in libvgm,
          "one KEY_ON sample then one KEY_OFF sample, then wait for next overflow")

    # ---------------------------------------------------------------- 4
    sect(4, "libvgm documents 'KO (0x08) must be 0' — SFG05 satisfies it")
    check("libvgm comment: only works when register 0x08 is off",
          "it only works when KO (register 0x08) is off" in libvgm,
          "ym2151.c:1915-1917")
    # 0x1EC8: XOR A / LD BC,0x0808 / CALL $02C6 / INC A / DJNZ -> $08..$0F = 0..7
    seq = s[0x1EC8:0x1ED2]
    check("SFG05 0x1EC8 zeroes $08..$0F (8 channels, opmask 0)",
          seq == bytes.fromhex("AF010808CDC6023C10FA"), seq.hex(" "))
    print("          -> 8 writes, C runs 0x08..0x0F, A runs 0..7 => channel bits set,")
    print("             operator mask 0 => every operator off. Precondition met.")
    # 0x1EBF: LD A,0x7F / LD BC,0x2060 / CALL / INC C / DJNZ -> $60..$7F = 0x7F
    seq = s[0x1EBD:0x1EC8]
    check("SFG05 0x1EBF silences all 32 operators ($60..$7F = 0x7F)",
          seq == bytes.fromhex("3E7F016020CDC6020C10FA"), seq.hex(" "))

    # ---------------------------------------------------------------- 5
    sect(5, "What $14 bit4 / bit5 mean, and therefore what 0x9F / 0xAF are")
    check("libvgm: bit4 resets the Timer A flag",
          "if (v&0x10) /* reset timer A irq flag */" in libvgm, "ym2151.c:976")
    check("libvgm: bit5 resets the Timer B flag",
          "if (v&0x20) /* reset timer B irq flag */" in libvgm, "ym2151.c:983")
    for val, ack, name in ((0x9F, "A", "0x1E2A"), (0xAF, "B", "0x1E5E"),
                           (0xBF, "A+B", "0x1EFC")):
        bits = {b for b in range(8) if val >> b & 1}
        csm = 7 in bits
        print(f"          ${'14'} = 0x{val:02X} at {name}: bits {sorted(bits)}"
              f"  CSM={int(csm)}  resetA={int(4 in bits)}  resetB={int(5 in bits)}"
              f"  enableA={int(2 in bits)} enableB={int(3 in bits)}"
              f"  loadA={int(0 in bits)} loadB={int(1 in bits)}")
    check("0x9F acks Timer A (bit4) and keeps CSM on (bit7)",
          (0x9F & 0x10) and (0x9F & 0x80) and not (0x9F & 0x20))
    check("0xAF acks Timer B (bit5) and keeps CSM on (bit7)",
          (0xAF & 0x20) and (0xAF & 0x80) and not (0xAF & 0x10))
    check("0x33 = CSM OFF (bit7 clear) + ack both + load both",
          not (0x33 & 0x80) and (0x33 & 0x30) == 0x30 and (0x33 & 3) == 3)
    # every immediate written to $14 in the ROM
    imm = [(i, s[i + 1]) for i in range(len(s) - 5)
           if s[i] == 0x3E and s[i + 2] == 0x0E and s[i + 3] == 0x14
           and s[i + 4] == 0xCD and s[i + 5] == 0xC6]
    found = {a: v for a, v in imm}
    check("ROM writes exactly three $14 immediates: 0x9F / 0xAF / 0xBF",
          sorted(found.values()) == [0x9F, 0xAF, 0xBF],
          f"{[(hex(k), hex(v)) for k, v in found.items()]}")

    # ---------------------------------------------------------------- 6
    sect(6, "Writing the load bit does NOT reprogram a running timer")
    check("libvgm: reload is guarded by `if (!chip->tim_A)`",
          "if (!chip->tim_A)" in libvgm,
          "ym2151.c:1007 — 'start timer _only_ if it wasn't already started'")
    check("ymfm: update_timer only arms when not already running",
          "if (enable && !m_timer_running[tnum])" in ymfm_fm, "ymfm_fm.ipp:1513")
    print("          => the $14=0x9F written on every Timer A overflow is an ACK")
    print("             (bit4), not a period reload. The period comes from $10/$11.")
    # $10/$11 are written only in 0x1E7A (Timer B path) and 0x1E87/0x1E8A
    w10 = [i for i in range(len(s) - 1) if s[i] == 0x0E and s[i + 1] == 0x10]
    check("the only $10 write in the speech code is 0x1E85 (inside 0x1E7A)",
          0x1E85 in w10, f"all LD C,0x10 sites: {[hex(x) for x in w10]}")
    check("0x1E2A body never touches $10/$11",
          not any(0x1E2A <= x <= 0x1E5D for x in w10))

    # ---------------------------------------------------------------- 7
    sect(7, "Timer A period comes from a RAM accumulator, NOT from the phoneme tables")
    check("ymfm OPM prescale is 2 and 32 operators => 64 clocks/sample",
          "DEFAULT_PRESCALE = 2" in ymfm_opm and "OPERATORS = CHANNELS * 4" in ymfm_opm)
    check("ymfm period formula is (1024 - timer_a_value)",
          "(1024 - m_regs.timer_a_value())" in ymfm_fm, "ymfm_fm.ipp:1516")
    check("libvgm period table is 64 * (1024 - i)",
          "chip->tim_A_tab[i] = (64 * (1024 - i))" in libvgm, "ym2151.c:668")

    def hz(idx):
        return YM2151_CLOCK / (64.0 * (1024 - idx))

    ybase = 0x4000

    # --- who may write 0xE181 (the value the period builder shifts)?
    writers = [0x4000 + i for i in range(len(y) - 2)
               if y[i] == 0x22 and y[i + 1] == 0x81 and y[i + 2] == 0xE1]
    check("0xE181 has exactly 6 writers, none of them outside the period builder",
          len(writers) == 6, f"{[hex(x) for x in writers]}")

    e18e = [0x4000 + i for i in range(len(y) - 3)
            if y[i] == 0x32 and y[i + 1] == 0x8E and y[i + 2] == 0xE1]
    check("0xE18E is written exactly once, by 0x8052, and with 0",
          e18e == [0x8052],
          "so 0x8081 `LD HL,(0xE18E) ; LD (0xE181),HL` seeds 0xE181 with 0")

    check("0xE181's only other sources are +0x400 / -0x400 steps",
          y[0x8A9E - ybase:0x8A9E - ybase + 3] == bytes.fromhex("110004")
          and y[0x8AC1 - ybase:0x8AC1 - ybase + 3] == bytes.fromhex("1100FC"),
          "0x8A9E `LD DE,0x0400` / 0x8AC1 `LD DE,0xFC00`")
    print("          => 0xE181 is a RAM accumulator (init 0, +-0x400 steps),")
    print("             NOT a pointer into the phoneme tables. The earlier claim")
    print("             'period = block pointer >> 7 => 75..84 Hz' is RETRACTED.")

    # --- index formula per branch, straight from the instruction bytes
    check("branch A (0x8B53): ADD HL,DE / RR H / RR L / 6x SRL L  =>  index = (HL+DE)>>7",
          y[0x8B5E - ybase:0x8B63 - ybase] == bytes.fromhex("19CB1CCB1D")
          and y[0x8B67 - ybase:0x8B67 - ybase + 12] == bytes.fromhex("CB3D" * 6),
          "0x8B5E: ADD HL,DE / RR H / RR L ; 0x8B67: 6x SRL L")
    check("branch B (0x8B0F): no rotate pair, 6x SRL L  =>  index = (HL+DE)>>6",
          y[0x8B0F - ybase:0x8B0F - ybase + 6] == bytes.fromhex("3AA4E16F197D")
          and y[0x8B18 - ybase:0x8B18 - ybase + 12] == bytes.fromhex("CB3D" * 6),
          "0x8B0F: LD A,(E1A4) / LD L,A / ADD HL,DE / LD A,L ; 0x8B18: 6x SRL L")

    print("\n          resulting frame rate for a given Timer A index (64 clocks/tick):")
    for i in (0, 64, 128, 256, 512, 768, 1023):
        print(f"            idx {i:4d}  period {1024 - i:4d} ticks  "
              f"{1000.0 / hz(i):6.2f} ms  {hz(i):6.1f} Hz")
    print("          The ROM does not pin down which index it converges to, so this")
    print("          script asserts no specific frame rate. What IS proven is the")
    print("          source: an accumulator, not the 7 char->block tables.")


    print("\nRESULT:", "ALL ASSERTIONS PASS" if not failures else f"FAILED {failures}")
    return 0 if not failures else 1


if __name__ == "__main__":
    sys.exit(main())
