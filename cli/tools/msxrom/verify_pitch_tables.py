#!/usr/bin/env python3
"""Verify the two 128-byte pitch tables in YRM104.rom.

Both tables are indexed by a 7-bit frame byte (0..127). They form ONE composite
map:   frame byte --0x896F--> index --0x89EF--> YM2151 KC

Claims checked here (each one is a closed-form formula, no hand-waving):

  T1  at 0x896F, used by 0x894F:   T1[i] = 0x0D + floor((3*i + 2) / 4)
      range 0x0D..0x6C, monotonic non-decreasing.

  T2  at 0x89EF, used by 0x895F:   T2[0] = 0x0E
                                   T2[i] = (oct << 4) | NOTE[(i-1) % 12]
                                   oct   = clamp((i-1)//12 - 1, 0, 7)
      i.e. a KC ladder. Every one of the 128 outputs is a legal KC byte:
      note nibble in {0,1,2,4,5,6,8,9,A,C,D,E} and octave <= 7.

  Composite: semitone(frame) = floor((3*frame + 2) / 4), 0..95
      4 frame units = 3 semitones exactly; full 0..127 spans 95 semitones.

Run:  python cli/tools/msxrom/verify_pitch_tables.py [rom]
Exit code 0 = all assertions hold.
"""
import hashlib
import pathlib
import sys

BASE = 0x4000           # YRM-* cartridges map at 0x4000
T1_ADDR = 0x896F
T2_ADDR = 0x89EF
SIZE = 128
ROM_SHA256 = "7dcbb7ba6d79db11ccd2d0f618e0eae3a2f1a44999426aec3142c1fd2af136ba"

# KC low nibble for the 12 semitones of one octave (see docs/CHIP-YM2151.md §2.2)
NOTE = [0x00, 0x01, 0x02, 0x04, 0x05, 0x06, 0x08, 0x09, 0x0A, 0x0C, 0x0D, 0x0E]


def read(rom: bytes, addr: int, size: int) -> list:
    off = addr - BASE
    assert 0 <= off and off + size <= len(rom), f"address 0x{addr:X} outside ROM"
    return list(rom[off:off + size])


def t1_model(i: int) -> int:
    return 0x0D + (3 * i + 2) // 4


def t2_model(i: int) -> int:
    if i == 0:
        return 0x0E
    octv = (i - 1) // 12 - 1
    octv = max(0, min(7, octv))
    return (octv << 4) | NOTE[(i - 1) % 12]


def semitone(frame: int) -> int:
    return (3 * frame + 2) // 4


def main() -> int:
    path = pathlib.Path(sys.argv[1] if len(sys.argv) > 1
                        else "refs/cx5m-csm/rom/YRM104.rom")
    rom = path.read_bytes()

    digest = hashlib.sha256(rom).hexdigest()
    print(f"ROM   : {path}")
    print(f"SHA256: {digest}")
    if digest != ROM_SHA256:
        print(f"  !! MISMATCH, expected {ROM_SHA256}")
        print("  The tables below are only proven for the version above.")

    t1 = read(rom, T1_ADDR, SIZE)
    t2 = read(rom, T2_ADDR, SIZE)

    failures = []

    bad = [(i, t1[i], t1_model(i)) for i in range(SIZE) if t1[i] != t1_model(i)]
    print(f"\nT1 0x{T1_ADDR:04X}: 0x0D + floor((3i+2)/4)  ->  "
          f"{'OK' if not bad else 'FAIL ' + str(bad[:5])}")
    failures += bad

    mono = all(t1[i] <= t1[i + 1] for i in range(SIZE - 1))
    print(f"     monotonic={mono}  range=0x{t1[0]:02X}..0x{t1[-1]:02X}")
    if not mono:
        failures.append("T1 monotonic")

    bad2 = [(i, t2[i], t2_model(i)) for i in range(SIZE) if t2[i] != t2_model(i)]
    print(f"T2 0x{T2_ADDR:04X}: KC ladder                ->  "
          f"{'OK' if not bad2 else 'FAIL ' + str(bad2[:5])}")
    failures += bad2

    legal = [i for i, v in enumerate(t2)
             if (v & 0x0F) not in NOTE or (v >> 4) > 7]
    print(f"     all outputs are legal KC bytes: {not legal}"
          + ("" if not legal else f"  offenders={legal[:5]}"))
    if legal:
        failures.append("T2 illegal KC")

    print("\ncomposite: frame -> T1 -> T2 -> KC  (semitone = floor((3v+2)/4))")
    for v in (0, 1, 4, 8, 16, 32, 48, 64, 80, 96, 112, 120, 126, 127):
        idx = t1[v]
        kc = t2[idx]
        print(f"  v={v:3d}  idx=0x{idx:02X}({idx:3d})  KC=0x{kc:02X}"
              f"  oct{kc >> 4} note{kc & 0x0F:02X}  semi={semitone(v):3d}")

    span = semitone(127) - semitone(0)
    print(f"\nspan: {span} semitones over 127 frame units "
          f"(4 units = 3 semitones)")
    if span != 95:
        failures.append("span")

    print("\nRESULT:", "ALL ASSERTIONS PASS" if not failures else f"FAILED {failures}")
    return 0 if not failures else 1


if __name__ == "__main__":
    sys.exit(main())
