"""Render selected SF2 notes and verify the actual synthesizer layers."""
from pathlib import Path
import argparse
import hashlib
import json
import os
import subprocess
import tempfile
import wave
import numpy as np

import sf2_tables as sf

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
OUT = ROOT / "out/YM2413-ROM-PCM/source"
TSF = ROOT / "refs/0x808/deps/tsf.h"
RATE = 44100
ONSET = RATE // 10
TAIL_PAD = RATE // 20
BANKS = {"fluid": "Fluid R3 GM.sf2", "sgm": "SGM-V2.01.sf2"}
# Suffix, GM description, bank, program, key, velocity, held seconds
CASES = [
    ("piano", "Grand piano",          0,  0, 60, 108, 0.80),
    ("soft",  "Soft grand piano",     0,  0, 60,  52, 0.80),
    ("guitar","Clean electric guitar",0, 27, 64, 100, 2.35),
    ("bass",  "Fingered bass",        0, 33, 40, 104, 0.75),
    ("snare", "Acoustic snare",     128,  0, 38, 112, 0.12),
]
EXTRA_CASES = [
    ("epiano",  "Electric piano 1", 0,  4, 64, 108, 1.00),
    ("vibes",   "Vibraphone",       0, 11, 69, 100, 1.00),
    ("organ",   "Drawbar organ",    0, 16, 60, 100, 1.00),
    ("nylon",   "Nylon guitar",     0, 24, 57, 104, 1.00),
    ("violin",  "Violin",           0, 40, 69, 100, 1.10),
    ("cello",   "Cello",            0, 42, 48, 100, 1.10),
    ("strings", "String ensemble",  0, 48, 60, 104, 1.20),
    ("trumpet", "Trumpet",          0, 56, 65,  96, 0.90),
    ("sax",     "Alto sax",         0, 65, 62, 100, 1.00),
    ("flute",   "Flute",            0, 73, 72, 104, 1.00),
]
DRUM_CASES = [
    ("kick",      "Kick drum",       128, 0, 36, 108, 0.10),
    ("stick",     "Side stick",      128, 0, 37, 100, 0.08),
    ("clap",      "Hand clap",       128, 0, 39, 104, 0.10),
    ("closedhat", "Closed hi-hat",   128, 0, 42,  96, 0.08),
    ("openhat",   "Open hi-hat",     128, 0, 46,  96, 0.18),
    ("lowtom",    "Low tom",         128, 0, 45, 108, 0.12),
    ("hightom",   "High tom",        128, 0, 50, 108, 0.12),
    ("crash",     "Crash cymbal",    128, 0, 49, 100, 0.20),
    ("ride",      "Ride cymbal",     128, 0, 51, 100, 0.20),
]


def layers(t, bank, program, key, velocity):
    """Resolve globals, preset/instrument intersections, and individual sample IDs."""
    (index,) = [i for i, (_, p, b, *_) in enumerate(t["phdr"][:-1]) if (b,p) == (bank,program)]
    matches = []
    for inst, p in sf.zones(t, "p", index):
        for sample, z in sf.zones(t, "i", inst):
            def span(k):
                return [max(p[k][0], z[k][0]), min(p[k][1], z[k][1])]
            keys, vels = span("key"), span("vel")
            if keys[0] <= key <= keys[1] and vels[0] <= velocity <= vels[1]:
                name, start, end, _, _, rate, *_ = t["shdr"][sample]
                matches.append(dict(
                    keys=keys, velocities=vels, presetBag=p["bag"], instrumentBag=z["bag"],
                    instrument=sf.name(t["inst"][inst][0]), sampleId=sample,
                    sampleName=sf.name(name), sampleRate=rate, start=start, end=end))
    assert matches
    return sf.name(t["phdr"][index][0]), matches


def trace(zones, lines):
    for zone in zones:
        tag, *data = next(lines).split()
        assert tag == "zone"
        lo, hi, vl, vh, start, rate, a, b, mode, root, scale, semis, cents = map(int, data[:13])
        assert [lo, hi] == zone["keys"] and [vl, vh] == zone["velocities"]
        assert zone["start"] == start and zone["sampleRate"] == rate
        gain, *eg = map(float, data[13:])
        zone.update(loopMode=["none","continuous","until release"][mode],
                    loop=[a-start, b+1-start] if b > a else None, root=root, keyScale=scale,
                    transpose=semis, tuneCents=cents, noteGainDb=gain,
                    ampEnvelope=dict(zip(("delay","attack","hold","decay","sustainGain","release"),
                                         eg, strict=True)))
    for key, label in [("held","heldWraps"), ("total","totalWraps")]:
        tag, *counts = next(lines).split()
        assert tag == key
        for zone, count in zip(zones, counts, strict=True):
            zone[label] = int(count)


def render(library, path, program, tmp, manifest, cases=CASES):
    tables, digest, _ = sf.read(path)
    manifest["banks"][library] = dict(file=path.name, name=path.stem, sha256=digest)
    plan = "".join(f"{b} {p} {k} {v} {round(t*RATE)}\n" for _,_,b,p,k,v,t in cases)
    result = subprocess.run([program, path], cwd=tmp, text=True, input=plan,
                            check=True, stdout=subprocess.PIPE)
    lines = iter(result.stdout.splitlines())
    for i, (suffix, label, b, pc, k, v, duration) in enumerate(cases):
        rid = f"{library}-{suffix}"
        preset, zones = layers(tables, b, pc, k, v)
        trace(zones, lines)
        if suffix == "guitar":
            assert all(z["heldWraps"] > 0 for z in zones), f"No sustained loop in {rid}"
        x = np.fromfile(tmp / f"{i}.f32", dtype="<f4")
        assert np.all(np.isfinite(x))
        x = np.pad(x, (ONSET, TAIL_PAD))
        end = ONSET + round(duration*RATE)
        note = dict(id=rid, library=library, file=f"{rid}.wav", label=label, preset=preset,
                    bank=b, program=pc, key=k, velocity=v, onset=ONSET/RATE, duration=duration,
                    noteOnFrame=ONSET, noteOffFrame=end, release=(len(x)-end)/RATE,
                    total=len(x)/RATE, frames=len(x), zones=zones)
        yield note, x
    assert next(lines, None) is None


def export(note, x, gain):
    path = OUT / note["file"]
    samples = np.rint(x.astype(float)*gain*32768)
    assert np.max(np.abs(samples)) < 32768
    raw = samples.astype("<i2").tobytes()
    with wave.open(str(path), "wb") as wav:
        wav.setparams((1, 2, RATE, len(samples), "NONE", "not compressed"))
        wav.writeframes(raw)
    with wave.open(str(path), "rb") as wav:
        assert wav.getparams()[:4] == (1, 2, RATE, len(samples))
        assert wav.readframes(len(samples)) == raw
    y = samples/32768
    off = note["noteOffFrame"]
    assert not y[:ONSET].any() and y[ONSET:off].any() and y[off:].any() and not y[-TAIL_PAD:].any()
    rms = lambda a: float(np.sqrt(np.mean(a*a)))
    note.update(peak=float(np.max(np.abs(y))), rms=rms(y), tailRms=rms(y[off:]),
                lastNonzeroFrame=int(np.flatnonzero(y)[-1]),
                sha256=hashlib.sha256(path.read_bytes()).hexdigest())
    print(f"{note['id']:14} {note['total']:.3f}s  peak {note['peak']:.5f}  "
          f"RMS {note['rms']:.5f}  tail {note['tailRms']:.5f}  "
          f"wraps {[z['heldWraps'] for z in note['zones']]}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    group=parser.add_mutually_exclusive_group()
    group.add_argument("--extra", action="store_true",
                        help="Render additional notes to extra.json using the existing manifest gain")
    group.add_argument("--drums", action="store_true",
                       help="Render the kit additions to drums.json at the shared gain")
    parser.add_argument("--sf2", type=Path, default=Path(r"D:\working\SF2"))
    parser.add_argument("--cxx", type=Path, default=Path(r"D:\msys64\mingw64\bin\g++.exe"))
    args = parser.parse_args()
    cases = DRUM_CASES if args.drums else EXTRA_CASES if args.extra else CASES
    base_path = OUT / "manifest.json"
    if (args.extra or args.drums) and not base_path.is_file():
        parser.error("Render the base notes without --extra first to establish the shared gain")
    OUT.mkdir(exist_ok=True, parents=True)
    manifest = dict(sampleRate=RATE, channels=1, bits=16, renderer="TinySoundFont 0.9 dry mono",
                    tsfSha256=hashlib.sha256(TSF.read_bytes()).hexdigest(),
                    tailPadFrames=TAIL_PAD, banks={}, notes=[])
    with tempfile.TemporaryDirectory(dir=OUT) as d:
        tmp = Path(d)
        exe = tmp / "sources.exe"
        env = dict(os.environ, PATH=str(args.cxx.parent)+os.pathsep+os.environ["PATH"])
        subprocess.run([args.cxx, "-std=c++17", "-O2", "-static", "-I", TSF.parent,
                        HERE / "sources.cpp", "-o", exe], check=True, env=env)
        notes = [pair for key, filename in BANKS.items()
                 for pair in render(key, (args.sf2 / filename).resolve(), exe, tmp, manifest, cases)]
    # Preserve relative dynamics across both banks, with headroom only as needed.
    peak = max(float(np.max(np.abs(x))) for _, x in notes)
    if args.extra or args.drums:
        base = json.loads(base_path.read_text(encoding="utf-8"))
        if any(base[k] != manifest[k] for k in manifest if k != "notes"):
            parser.error("The SF2 banks or renderer differ from the base manifest")
        manifest["gain"] = base["gain"]
        if peak * manifest["gain"] > 32767 / 32768:
            parser.error("Additional notes would clip at the base gain")
    else:
        manifest["gain"] = min(1.0, 0.98/peak)
    for note, x in notes:
        export(note, x, manifest["gain"])
        manifest["notes"].append(note)
    destination = OUT / "drums.json" if args.drums else OUT / "extra.json" if args.extra else base_path
    destination.write_text(json.dumps(manifest, indent=2, allow_nan=False)+"\n", encoding="utf-8")


if __name__ == "__main__":
    main()
