"""Audit the Zoom Up arrangement. Run python web/zoom_audit.py 9 10 11."""
import argparse
from concurrent.futures import ThreadPoolExecutor
from functools import lru_cache
import json
from pathlib import Path
import tempfile
import wave

import numpy as np

import logview
import project as p
from zoom_up import SID, SOURCE

DRUMS = {"ch4ins1", "ch4ins2", "ch4ins3", "ch6ins6", "ch6ins7", "ch6ins8", "ch9ins1"}
# Score each harmony against the corresponding lead's register pitch.
INTERVALS = {"ch6ins5": 19, "ch7ins5": 12, "ch7ins6": 12}
RATE = p.RATE


def brass_offsets(view):
    # The harmony changed from a fifth to an octave. Read the arrangement
    # itself so comparison reports also work across that change.
    offsets = {}
    for number in (2, 3):
        for ch in (5, 6, 7):
            slot = f"ch{ch}ins{number}"
            shifts = {n["transpose"] for n in view["channels"][ch-1]["notes"] if n["slot"] == slot}
            p.check(len(shifts) == 1, f"Expected a single brass transposition for {slot}")
            shift = shifts.pop()
            if ch == 5:
                lead = shift
            else:
                offsets[slot] = shift - lead
    return offsets


def render(path, channel):
    with tempfile.TemporaryDirectory(dir=p.CACHE) as tmp:
        wav = Path(tmp)/"lane.wav"
        p.cli("render", path, wav, 511 ^ (1 << channel))
        with wave.open(str(wav)) as w:
            p.check(w.getframerate() == RATE and w.getsampwidth() == w.getnchannels() == 2)
            samples = np.frombuffer(w.readframes(w.getnframes()), "<i2")
            return samples.reshape(-1, 2).mean(axis=1, dtype=np.float32)/32768


def pitches(path):
    logview.STORE.mkdir(exist_ok=True, parents=True)
    logview.ensure_engine()
    with tempfile.TemporaryDirectory(dir=p.CACHE) as tmp:
        out = Path(tmp)/"trace.json"
        p.run(logview.ENGINE, path.relative_to(p.ROOT), out.relative_to(p.ROOT))
        trace = json.loads(out.read_bytes())
    p.check(not trace["truncated"] and len(trace["chips"]) == 1)
    clock = trace["chips"][0]["clock"]
    regs = [0]*9
    high = [0]*9
    curves = [{0: 0.0} for _ in range(9)]
    for t, _, _, r, a, _ in trace["events"]:
        if 16 <= r <= 24:
            n = r-16
            regs[n] = a
        elif 32 <= r <= 40:
            n = r-32
            high[n] = a
        else:
            continue
        fnum = regs[n]+256*(high[n] & 1)
        hz = fnum * 2**((high[n] >> 1) & 7) * clock / (72*524288)
        curves[n][t] = hz if high[n] & 16 else 0
    return [(np.array(list(c)), np.array(list(c.values()))) for c in curves]


def spectrum(x):
    y = x.astype(float) - x.mean()
    f = np.fft.rfftfreq(len(x), 1/RATE)
    power = abs(np.fft.rfft(y*np.hanning(len(x))))**2
    power[0] = 0
    return f, power / max(1e-24, power.sum()), 10*np.log10(1e-12+(y*y).mean())


def tonal(x, hz):
    """Level relative to the strongest spectral peak, with a finite-bin tolerance."""
    f, power, level = spectrum(x)
    if level < -70:
        return None
    def relative(ratio):
        center = hz*ratio
        band = abs(f-center) <= max(f[1]*0.8, center*0.035)
        return 10*np.log10(max(1e-6, power[band].max(initial=0)/max(1e-24, power.max())))
    return [relative(r) for r in (1, 1.5, 2, 3)] + [level, float(f @ power)]


def windows(notes, curve, interval):
    times, values = curve
    for note in notes:
        i, end = note["start"], note["end"]
        while i < end:
            hz = values[np.searchsorted(times, i, side="right")-1] / 2**(interval/12)
            if hz < 25:
                break
            size = max(1470, int(np.ceil(5*RATE/hz)))
            j = min(end, i+size)
            if j-i < 882 or (j-i)*hz < RATE*4.5:
                break
            changes = values[np.searchsorted(times, i, side="right"):np.searchsorted(times, j)]
            if not len(changes) or np.all(abs(changes/(hz*2**(interval/12))-1) < .04):
                yield i, j, hz
            i = j


def percussion(x):
    rows = []
    for block in x.reshape(5, 882):
        f, power, level = spectrum(block)
        rows.append([level, f @ power])
    return np.array(rows)


def audit(version, stem=render):
    p.check(version >= 8, "Requires the v8 lead arrangement or later")
    h = p.history(SID)
    info, state = p.select_version(SID, h, version)
    p.check(p.source_id(SID) == SOURCE and not info["archive"] and state["tempo"] == 1)
    base = p.build(SID, state)
    path = base/"target.vgm"
    view = p.view_for(base)
    offsets = INTERVALS | brass_offsets(view)
    curves = pitches(path)
    with ThreadPoolExecutor(4) as pool:
        source = list(pool.map(lambda i: stem(p.SONGS[SID], i), range(8)))
        target = list(pool.map(lambda i: stem(path, i), range(9)))
    results = {}
    for i, channel in enumerate(view["channels"]):
        for slot in sorted(set(n["slot"] for n in channel["notes"])):
            notes = [n for n in channel["notes"] if n["slot"] == slot]
            voice = view["voices"][slot]["target"]
            name = voice["name"].split("-note:")[0].split("-link:")[0]
            rows = []
            if slot in DRUMS:
                for n in notes:
                    a = n["start"]
                    if min(n["end"], len(target[i]))-a < 4410:
                        continue
                    x = target[i][a:a+4410]
                    if slot == "ch4ins3":
                        x = x + target[8][a:a+4410]
                    ref = source[i][a:a+4410] if i < 8 else None
                    if ref is None or len(ref) == 4410:
                        rows.append((percussion(ref) if ref is not None else
                                     np.full((5, 2), np.nan), percussion(x)))
            else:
                for a, b, hz in windows(notes, curves[i], offsets.get(slot, 0)):
                    ref = tonal(source[i][a:b], hz) if i < len(source) else np.full(6, np.nan)
                    pair = [ref, tonal(target[i][a:b], hz)]
                    if all(r is not None for r in pair):
                        rows.append(pair)
            p.check(len(rows) > 0, f"No usable windows for {slot}")
            key = slot if slot.startswith(f"ch{i+1}ins") else f"ch{i+1} · FM{slot[2:]}"
            results[key] = dict(slot=slot, name=name, count=len(notes), windows=len(rows), offset=offsets.get(slot, 0),
                                 at=notes[0]["start"]/RATE, median=np.median(rows, axis=0))
    p.check({row["slot"] for row in results.values()} == view["voices"].keys(), "Missing slot")
    return results


def report(versions):
    lines = [
        "# Zoom Up harmonic audit",
        "",
        "Each row covers one instrument slot in its actual channel. The YM2151 "
        "reference uses the same time windows as the YM2413 export. Independent "
        "FM9 notes have no source lane. A second FM label identifies their shared instrument. All levels "
        "are measured from libvgm solo renders averaged to mono.",
        "",
        "For pitched sounds, H1, the fifth, H2 and H3 are peak levels in dB "
        "relative to the strongest spectral bin at 1, 1.5, 2 and 3 times the "
        "reference pitch. The reference is the YM2413 register frequency with "
        "the listed transposition removed. It can differ from the perceived pitch. "
        "A strong H3 on the echo or a weak H1 on an octave double is intentional.",
        "",
        "Values are medians of paired Hann windows with at least 4.5 cycles "
        "and 20 ms of audio. Bends over 4% within a window and levels below "
        "−70 dBFS are excluded. The search tolerance is 3.5% or 0.8 FFT bins, "
        "whichever is greater. Relative levels have a floor of −60 dB.",
        "",
        "For drums, each cell lists five consecutive 20 ms windows from onset. "
        "Only hits with at least 100 ms available are counted. FM4 snare includes "
        "its FM9 body. FM9 is also shown alone, without a YM2151 counterpart.",
    ]
    @lru_cache(maxsize=8)
    def reference(channel):
        return render(p.SONGS[SID], channel)

    def stem(path, channel):
        return reference(channel) if path == p.SONGS[SID] else render(path, channel)

    for version in versions:
        slots = audit(version, stem)
        lines.extend([
            "", f"## v{version}", "",
            "### Melodic slots", "",
            "| Slot | Instrument | Offset (st) | First (s) | Notes | Windows | "
            "YM2151 H1 / fifth / H2 / H3 | YM2413 H1 / fifth / H2 / H3 | RMS dBFS A / B |",
            "|---|---|---:|---:|---:|---:|---|---|---|",
        ])
        drums = []
        for key, row in slots.items():
            label = "FM" + key[2:].replace("ins", ".")
            first = f"| {label} | {row['name'].replace('|', '/')} |"
            count = f" {row['at']:.2f} | {row['count']} | {row['windows']} |"
            a, b = row["median"]
            if row["slot"] in DRUMS:
                drums.append(first + count +
                             f" {series(a[:, 0])} | {series(b[:, 0])} |"
                             f" {series(a[:, 1], 0)} | {series(b[:, 1], 0)} |")
            else:
                lines.append(first + f" {row['offset']:+d} |" + count +
                             f" {series(a[:4])} | {series(b[:4])} | {series(a[4:5])} / {b[4]:.1f} |")
        lines.extend([
            "", "### Drum slots", "",
            "| Slot | Instrument | First (s) | Notes | Hits | YM2151 RMS dBFS | "
            "YM2413 RMS dBFS | YM2151 centroid Hz | YM2413 centroid Hz |",
            "|---|---|---:|---:|---:|---|---|---|---|", *drums,
        ])
    return "\n".join(lines) + "\n"


def series(values, digits=1):
    if np.isnan(values).all():
        return "—"
    return " / ".join(f"{x:.{digits}f}" for x in values)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("versions", type=int, nargs="+")
    versions = parser.parse_args().versions
    suffix = "-".join(f"v{n}" for n in versions)
    output = p.SAVE / SID / f"Zoom-Up-Harmonics-{suffix}.md"
    p.atomic(output, report(versions).encode("utf-8"))
    print(output)
