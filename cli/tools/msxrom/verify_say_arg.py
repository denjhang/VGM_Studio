#!/usr/bin/env python3
"""Pin CALL SAY's first argument (item 4) and the remaining reachable surface.

Two questions answered here:

  (A) Is CALL SAY's first argument a channel selector?
      Answer: it selects a *voice-slot pair*, not a YM2151 channel. The value
      is range-checked 1..8 at 0x69BF, then decremented so 0..7 is stored, and
      0x4BBF turns that 0..7 into a pointer via `RLCA / AND 0xFE / LD HL,0x4BD1
      / CALL 0x42CE` -- i.e. an 8-entry word table with stride 2 bytes. The
      resulting record is the "voice description block" consumed by 0x50EF,
      and 0x50EF never writes a YM2151 channel register from it. The value
      never reaches $28..$2F; it only reaches the *record*.
      Also E564 is a separate 8-bit field that 0x50DA splits into a high
      nibble (0x20 / 0x30 = two classes) and a low nibble (slot), and 0x4BBF
      range-checks CP 0x08 on it -- the same 0..7 domain.

  (B) How much of the two ROMs does the CSM path actually touch?
      Call-graph reachability from the SAY entry + the delivery entry, using
      only the function boundaries Ghidra actually recovered.

Usage: python verify_say_arg.py
"""
import bisect
import collections
import sys

failures = []


def check(label, ok, detail=""):
    print(("OK   " if ok else "FAIL ") + label + (("  <- " + detail) if detail and not ok else ""))
    if not ok:
        failures.append(label)


def starts(path):
    out = []
    for line in open(path, encoding="utf-8", errors="replace"):
        parts = line.split()
        if parts and len(parts[0]) == 6:
            try:
                out.append(int(parts[0], 16))
            except ValueError:
                pass
    return sorted(set(out))


def build_graph(rom, base, fstarts):
    def enclosing(va):
        i = bisect.bisect_right(fstarts, va) - 1
        return fstarts[i] if i >= 0 else None

    edges = collections.defaultdict(set)
    for i in range(len(rom) - 3):
        if rom[i] in (0xCD, 0xC3, 0xC2, 0xCA, 0xD2, 0xDA, 0xC4, 0xCC, 0xD4, 0xDC):
            t = rom[i + 1] | (rom[i + 2] << 8)
            src, dst = enclosing(i + base), enclosing(t)
            if src is not None and dst is not None and src != dst:
                edges[src].add(dst)
    return edges


def reachable(edges, roots):
    seen, stack = set(), list(roots)
    while stack:
        f = stack.pop()
        if f in seen:
            continue
        seen.add(f)
        stack.extend(edges.get(f, ()))
    return seen


def main():
    y = open("refs/cx5m-csm/rom/YRM104.rom", "rb").read()
    s = open("refs/cx5m-csm/rom/SFG05.rom", "rb").read()

    def Y(label, va, hexstr):
        want = bytes.fromhex(hexstr.replace(" ", ""))
        got = y[va - 0x4000:va - 0x4000 + len(want)]
        check("%-56s %04X" % (label, va), got == want, got.hex(" "))

    def S(label, va, hexstr):
        want = bytes.fromhex(hexstr.replace(" ", ""))
        got = s[va:va + len(want)]
        check("%-56s %04X" % (label, va), got == want, got.hex(" "))

    # ---- (A) the argument's journey -------------------------------------
    Y("tok_SAY 0x69A5: IX = 0xE008 (the SAY control block)", 0x69A5,
      "DD 21 08 E0")
    Y("0x69B7: CP ',' / JR Z skip; then 0x7E43 parses the number", 0x69B7,
      "FE 2C 0E 00 28 0C CD 43 7E")
    Y("0x69BF: CP 9 / JR NC reject -> only 1..8 accepted", 0x69BD,
      "CD 43 7E B7 28 27 FE 09 30 29")
    Y("0x69C7: DEC A; C = A; store (IX+0)=C  (so RAM holds 0..7)", 0x69C7,
      "3D 4F DD 71 00 DD 36 01 00")
    Y("0x4BBF: CP 8 / JP NC reject; RLCA; AND 0xFE; base 0x4BD1", 0x4BBF,
      "FE 08 D2 8C 44 07 E6 FE 21 D1 4B CD CE 42")
    Y("0x4BCF: POP HL / PUSH DE / POP IY -- returns the record pointer", 0x4BCD,
      "D5 FD E1 C9")
    Y("0x4BD1 is 8 consecutive LE16 record pointers, stride 0x0D",
      0x4BD1, "6C E4 79 E4 86 E4 93 E4 A0 E4 AD E4 BA E4 C7 E4")
    Y("0x4BE4: BIT 6,(IY+0) -- rejects records with the in-use bit", 0x4BE4,
      "CD BF 4B FD CB 00 76 C0")

    # YRM104 never touches the YM2151 directly: it goes through the BIOS vector.
    # The only place YRM104 names 0x28 is as the *BIOS function number*.
    Y("0x514F: LD A,0x28 / CALL $009C -- 0x28 is a BIOS function id, not a port",
      0x514F, "E5 06 0C 0E 2E 3E 15 CD 9C 00 CD 6E 51 D1 3E 28 CD 9C 00")
    S("SFG05 writes $60..$63 then $28..$2B in 0x1E2A", 0x1E43,
      "01 60 04 7E 23 CD C6 02 0C 10 F8")

    # ---- E564 is a second, separate selector ---------------------------
    Y("0x50DA: A=(E564); C=A; AND 0xF0 -> high nibble dispatch 0x20/0x30",
      0x50DA, "3A 64 E5 4F E6 F0 28 0D FE 20 CA 06 51 FE 30 CA 26 51")
    Y("0x4C50: (E564) = (E4E9); (E566) = (E4FA) -- copied from a record",
      0x4C50, "3A E9 E4 32 64 E5 2A FA E4 22 66 E5 C9")
    Y("0x535D: (E564) = (EC13) & 3 -- a 2-bit domain elsewhere",
      0x535D, "3A 13 EC E6 03 32 64 E5")

    # ---- (B) coverage ---------------------------------------------------
    ys = starts("out/cx5m/YRM104_full/_index.txt")
    ss = starts("out/cx5m/SFG05_full/_index.txt")
    ye = build_graph(y, 0x4000, ys)
    se = build_graph(s, 0, ss)
    yr = reachable(ye, [0x69A5, 0x50EF, 0x8023, 0x4CFD, 0x518C, 0x4C6D])
    sr = reachable(se, [0x1EAA])

    print("\n  YRM104 CSM path: %d of %d functions (%.1f%%)"
          % (len(yr), len(ys), 100.0 * len(yr) / len(ys)))
    print("    " + ", ".join("%04X" % x for x in sorted(yr)))
    print("  SFG05  CSM path: %d of %d functions (%.1f%%)"
          % (len(sr), len(ss), 100.0 * len(sr) / len(ss)))
    print("    " + ", ".join("%04X" % x for x in sorted(sr)))

    check("YRM104 CSM path is small (<3% of the ROM's functions)",
          len(yr) < 0.03 * len(ys), "%d/%d" % (len(yr), len(ys)))
    check("SFG05 CSM path is small (<3%% of the ROM's functions)",
          len(sr) < 0.03 * len(ss), "%d/%d" % (len(sr), len(ss)))
    check("the whole YM2151 register-writing primitives are inside the SFG05 path",
          {0x02C6, 0x02E4, 0x1E2A, 0x1E5E, 0x1EAA}.issubset(sr),
          str(sorted("%04X" % x for x in {0x02C6, 0x02E4, 0x1E2A, 0x1E5E, 0x1EAA} - sr)))

    print("\nRESULT: " + ("ALL ASSERTIONS PASS" if not failures
                          else "%d FAILURES" % len(failures)))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
