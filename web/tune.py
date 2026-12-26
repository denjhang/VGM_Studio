"""Prepare reversible OPLL candidates without touching the imported music or saved edits.

Run from the repository root with Python + NumPy. The local libvgm renderer and the
same C++ conversion path as the web client score every candidate on the complete song.
"""
from __future__ import annotations

import argparse
from collections import Counter, defaultdict
from concurrent.futures import ThreadPoolExecutor
import copy
from dataclasses import dataclass
import json
import math
import re
from pathlib import Path
import statistics
import tempfile
import wave

import numpy as np

import project as p

REFS = ("31", "33")
DRUMS = {"bd", "hh", "sd"}
LEVEL = 3.0103  # dB per step of YM2413 attenuation
CACHE = p.CACHE / "tuning"


def pcm(*args):
    with tempfile.TemporaryDirectory(dir=CACHE) as t:
        path = Path(t) / "preview.wav"
        if args[0] == "render":
            p.cli(*args, path, 0)
        else:
            voice = p.Path(t) / "opm.json"
            voice.write_bytes(p.pack(args[1]))
            p.cli("audition", voice, path, 57)
        with wave.open(str(path)) as f:
            assert f.getnchannels() == 2 and f.getframerate() == p.RATE and f.getsampwidth() == 2
            return np.frombuffer(f.readframes(f.getnframes()), dtype="<i2").astype("f") / 32768


def db(power):
    return 10 * math.log10(max(float(power), 1e-12))


def measure(path):
    """Track RMS, headroom and 100 ms energy contour including percussion."""
    h = p.digest(path.read_bytes() + b"libvgm-mix1")
    cache = CACHE / (h + ".json")
    if not cache.exists():
        x = pcm("render", path)
        size = 2 * (p.RATE // 10)
        energy = (x[:x.size // size * size].reshape(-1, size) ** 2).mean(axis=1)
        m = dict(rms=db(np.mean(x*x)), peak=float(np.max(np.abs(x))),
                 clipping=int(np.sum(np.abs(x) >= 32767/32768)), samples=x.size//2,
                 envelope=[db(a) for a in energy])
        p.atomic(cache, p.pack(m))
    return json.loads(cache.read_bytes())


def features(voice):
    """Compare timbres by synthesized attacks and sustains at the same key.
    Discard the name, but retain TL, including the modulators' modulation index.
    """
    v = dict(voice, name="")
    ident = p.digest(p.pack(v) + b"ym2151-A3-v1")
    cache = CACHE / (ident + ".tone")
    if not cache.exists():
        x = pcm("audition", v)[::2]
        bands = np.geomspace(70, 16000, 24)
        rows, levels = [], []
        for a, b in [(0, 1800), (1800, 5200), (8000, 12400)]:
            y = x[a:b]
            z = np.abs(np.fft.rfft(y * np.hanning(y.size))) ** 2
            bins = np.fft.rfftfreq(y.size, 1 / p.RATE)
            power = np.bincount(np.searchsorted(bands, bins), weights=z, minlength=len(bands) + 1)
            rows.extend(np.sqrt(power / max(1e-9, power.sum())).tolist())
            levels.append(db(np.mean(y*y)))
        rows.extend(np.clip((np.array(levels) - max(levels)) / 28, -1, 0).tolist())
        p.atomic(cache, p.pack(rows))
    return np.array(json.loads(cache.read_bytes()))


def view(sid):
    return p.view_for(p.build(sid, p.initial()))

@dataclass
class Part:
    sid: str
    slot: str
    source: dict
    target: dict
    origin: str
    tone: np.ndarray
    keys: Counter
    duration: float
    count: int
    activity: float

    @property
    def family(self):
        return self.source["name"].partition("-")[2].lower()

    @property
    def carrier(self):
        # YM2151 operator 4 is a carrier in every algorithm. For many 4-op
        # patches (notably the drums) the other carriers have the same multiple.
        return self.source["op"][3]["mult"] or 0.5

    @property
    def typical_key(self):
        return statistics.median(self.keys.elements()) + 12*math.log2(self.carrier)


def parts(sid, v):
    groups = defaultdict(list)
    for c in v["channels"][:8]:
        for n in c["notes"]:
            groups[n["slot"]].append(n)
    for slot, notes in groups.items():
        voice = v["voices"][slot]
        keys = Counter(25 + n["kc"] - (n["kc"] >> 2) for n in notes)
        durations = [max(1, n["end"]-n["start"]) for n in notes]
        yield Part(sid, slot, voice["source"], voice["target"], voice["origin"],
                   features(voice["source"]), keys, statistics.median(durations)/p.RATE,
                   len(notes), sum(durations))


def drum_role(part):
    # Require repeated fixed-key short gestures AND a percussion patch topology.
    # In this album, drums also occur on channels other than 5.
    if part.count < 12 or part.duration > .27 or len(part.keys) > 2:
        return None
    key, n = part.keys.most_common(1)[0]
    alg = part.source["alg"]
    mul = [op["mult"] for op in part.source["op"]]
    # A few kit parts alternate the same noise patch at two pitches.
    if (alg == 3 and max(mul) >= 12 and part.source["fb"] >= 6 and
            part.carrier >= 2 and part.slot[2] == "2"):
        return "hh"
    if n < .85*part.count:
        return None
    if alg == 5 and key <= 50 and max(mul) <= 1:
        return "bd"
    if alg in (0, 2, 3) and max(mul) >= 10 and part.carrier >= 2 and part.source["fb"] >= 5:
        return "hh"
    if alg == 5 and key <= 53 and max(mul) >= 5 and part.source["fb"] >= 5:
        return "sd"
    return None


def distance(src, ref, role):
    if (role is None and ref.family in DRUMS) or (role is not None and ref.family != role):
        return math.inf
    if role is None and "bass" in ref.family and src.typical_key > 66:
        return math.inf
    diff = np.linalg.norm(src.tone - ref.tone)
    a, b = src.source, ref.source
    # Equal algorithms/multipliers help a match, but different structures can
    # sound alike. Let attack, sustain and decay features outweigh a register.
    diff += .28*(a["alg"] != b["alg"]) + .03*abs(a["fb"] - b["fb"])
    for x,y in zip(a["op"],b["op"]):
        diff += .009*abs(x["mult"]-y["mult"])
        diff += .003*(abs(x["ar"]-y["ar"])+abs(x["dr"]-y["dr"]))
    diff += .18*min(2, abs(math.log2(src.carrier/ref.carrier)))
    diff += .12*min(2, abs(math.log2(max(src.duration,.005)/max(ref.duration,.005))))
    diff += .18*min(2, abs(src.typical_key-ref.typical_key)/18)
    diff += .12*(src.slot[2] != ref.slot[2])
    diff += .12*(ref.sid != "31")
    if src.slot[2] in "78" and ref.slot[2] == src.slot[2]:
        diff -= .12  # repeated doubling parts: preserve attack variation
    return diff


def choose(src, refs, kit):
    role = drum_role(src)
    choices = [(distance(src, r, role), r) for r in refs]
    score, closest = min(choices, key=lambda pair: pair[0])
    # Never transplant fixed pitch/bass drops onto an uncertain melodic part.
    if src.origin == "exact" and (role is not None or "-note:" not in src.target["name"]):
        return None, "exact", 0
    if role and (len(kit) < 2 or score > 2.5):
        return None, "uncertain", score
    if not role and (score > 2.65 or src.count < 3 or
                     (src.duration < .032 and closest.target["macros"][0]["val"][:1] == [0])):
        return None, "uncertain", score
    dst = copy.deepcopy(closest.target)
    suffix = re.sub(r"^ch\d+ins\d+-?", "", dst["name"])
    dst["name"] = src.slot + "-" + suffix
    if not role and src.duration < .07 and dst["macros"][0]["val"][:1] == [0]:
        dst["macros"][0]["val"][0] = 10
    if not role and dst["macros"][1]["val"] and src.typical_key < 51:
        # A hard-coded octave drop from a specific bass can underflow block 0.
        dst["macros"][1]["val"] = []
    return dst, closest.sid + "/" + closest.slot, score


def proposal(sid, v, refs, link):
    entries = list(parts(sid, v))
    kit = set(filter(None, map(drum_role, entries)))
    lane_roles = defaultdict(set)
    for entry in entries:
        if role := drum_role(entry):
            lane_roles[entry.slot[2]].add(role)
    edits, labels = {}, {}
    # Never apply a borrowed fixed-pitch mapping from a loose library hit when
    # the actual source part contains a melody.
    for s in entries:
        # Do not apply a fixed-frequency hit on a melody channel just because
        # a kit exists elsewhere in the song. Allow a dedicated one-patch lane.
        context = kit if sum(a.slot[2] == s.slot[2] for a in entries) == 1 else lane_roles[s.slot[2]]
        target, donor, score = choose(s, refs, context)
        if target is None and donor == "uncertain" and "-note:" in s.target["name"]:
            target = copy.deepcopy(s.target)
            target["name"] = s.slot + "-melodic"
            for m in target["macros"]:
                m["val"] = []
            donor = "removeFixedPitch"
        if target:
            edits[s.slot] = {"target": target}
        labels[s.slot] = dict(donor=donor, distance=round(score, 3), count=s.count)
        if (donor.endswith("ch5ins3") and drum_role(s) == "sd" and kit == DRUMS and
                score <= 1.7 and "ch9ins1" not in v["voices"] and "ch9ins1" not in edits):
            layer = copy.deepcopy(link)
            layer["name"] = layer["name"].replace("link:ch5ins3", "link:" + s.slot)
            edits["ch9ins1"] = {"target":layer}
    # Sort louder / more active parts first for sub-step matching of mix level.
    activity = []
    for i,c in enumerate(v["channels"]):
        weight = sum((n["end"]-n["start"])*2**(n["volume"]-15) for n in c["notes"])
        if weight:
            activity.append((weight, i))
    return edits, labels, [i for _,i in sorted(activity, reverse=True)]

def evaluate(state, sid, src, goal, v):
    base = p.build(sid, state)
    out = base / "target.vgm"
    generated = p.view_for(base)
    p.check(generated["timeBase"] == v["timeBase"], "time base changed")
    for before, after in zip(v["channels"][:8], generated["channels"]):
        p.check([n["start"] for n in before["notes"]] == [n["start"] for n in after["notes"]],
                "source onset changed")
    mix = measure(out)
    p.check(mix["samples"] == src["samples"] and mix["rms"] > -96, "render length or audibility")
    a = np.array(src["envelope"])
    b = np.array(mix["envelope"])
    active = a > src["rms"] - 18
    shape = float(np.median(np.abs(a[active]-src["rms"] - b[active]+mix["rms"]))) if active.any() else 0
    cost = abs(goal - mix["rms"]) + .12 * shape + 50*(mix["clipping"] > 0)
    return cost, mix, out


def tune(sid, refs, link, offset, force):
    path = p.candidate_file(sid)
    final = path.with_name("candidate.vgm")
    if not force and (path.exists() or final.exists()):
        return
    v = view(sid)
    src = measure(p.SONGS[sid])
    old = measure(p.build(sid,p.initial()) / "target.vgm")
    goal = src["rms"] + offset
    edits, labels, order = proposal(sid, v, refs, link)
    state = dict(p.initial(), voices=edits)
    cost, mix, best = evaluate(state, sid, src, goal, v)
    # The OPLL has discrete volume. Try small, bounded changes to busy channels
    # first. Re-render the complete mix, rejecting new clipping and worse fits.
    for _ in range(3):
        error = goal - mix["rms"]
        if abs(error) < .6 and not mix["clipping"]:
            break
        if mix["clipping"]:
            error = min(error, -LEVEL)
        shift = max(-4, min(3, round(error/LEVEL)))
        count = len(order)
        if not shift:
            shift = 1 if error > 0 else -1
            count = max(1, round(len(order)*abs(error)/LEVEL))
        if "ch9ins1" in edits and 8 not in order and count == len(order):
            order.append(8)
            count += 1
        trial = state["channelGain"].copy()
        for i in order[:count]:
            trial[i] = max(-8, min(5, trial[i] + shift))
        if trial == state["channelGain"]:
            break
        test = dict(state, channelGain=trial)
        value, audio, result = evaluate(test, sid, src, goal, v)
        if value >= cost and not (mix["clipping"] and audio["clipping"] < mix["clipping"]):
            break
        state, cost, mix, best = test, value, audio, result
    # A shared 3 dB change can overshoot the reference by well over a dB.
    # Try a single part, then a complementary group, instead of repeating the
    # previous step. Avoid a loudness win at the cost of clipping at attacks.
    if abs(goal - mix["rms"]) > .55 and len(order) > 1:
        step = 1 if goal > mix["rms"] else -1
        groups = [order[:1], order[1:3], order[3:]]
        if mix["peak"] > .88 and step > 0:
            groups.reverse()
        for group in groups:
            if not group or (goal-mix["rms"])*step <= .42:
                break
            trial = state["channelGain"].copy()
            for i in group:
                trial[i] = max(-8, min(5, trial[i]+step))
            test = dict(state, channelGain=trial)
            value, audio, result = evaluate(test, sid, src, goal, v)
            if value < cost and not audio["clipping"]:
                state, cost, mix, best = test, value, audio, result
    if abs(mix["rms"] - src["rms"]) > min(.6, abs(old["rms"] - src["rms"])):
        # Fine adjustment: a single quieter lane can move the mix by less than
        # the hardware's 3 dB volume step. Limit to one step per tested lane.
        original_gain = state["channelGain"]
        step = 1 if src["rms"] > mix["rms"] else -1
        for i in order:
            trial = original_gain.copy()
            trial[i] = max(-8, min(5, trial[i] + step))
            test = dict(state, channelGain=trial)
            value, audio, result = evaluate(test, sid, src, goal, v)
            if value < cost and not audio["clipping"]:
                state, cost, mix, best = test, value, audio, result
            if abs(mix["rms"] - src["rms"]) < min(.25, abs(old["rms"] - src["rms"])):
                break
    p.check(not mix["clipping"], f"{sid} candidate clipped")
    report = dict(sourceRms=round(src["rms"],3), baseRms=round(old["rms"],3),
                  candidateRms=round(mix["rms"],3), refDelta=round(offset,3),
                  peak=round(mix["peak"],5), samples=mix["samples"], clipping=mix["clipping"],
                  sourceSlots=len(labels), decisions=labels, referenceSongs=list(REFS),
                  vgmSha256=p.digest(best.read_bytes()))
    candidate = dict(source=p.source_id(sid), voices=edits, channelGain=state["channelGain"], report=report)
    p.atomic(final, best.read_bytes())
    p.save_gz(path, candidate)
    print(sid, len(edits) - int("ch9ins1" in edits), "/", len(labels), "RMS src/base/draft",
          round(src["rms"],2), round(old["rms"],2), round(mix["rms"],2), flush=True)


def verify(sid):
    """Replay the Studio's candidate action and compare actual bytes and PCM."""
    f = p.candidate_file(sid)
    c = p.read_gz(f)
    report = c["report"]
    state = p.apply(sid, p.initial(), [{"op": "candidate"}])
    vgm = p.build(sid, state) / "target.vgm"
    p.check(p.digest(vgm.read_bytes()) == report["vgmSha256"] ==
            p.digest(f.with_name("candidate.vgm").read_bytes()), f"{sid} VGM mismatch")
    src = measure(p.SONGS[sid])
    base = measure(p.build(sid, p.initial()) / "target.vgm")
    mix = measure(vgm)
    p.check(mix["samples"] == src["samples"] and not mix["clipping"], f"{sid} PCM mismatch")
    labels = Counter(d["donor"].partition("/")[0] for d in report["decisions"].values())
    matched = sum(d["count"] for d in report["decisions"].values()
                  if d["donor"].partition("/")[0] in REFS)
    return {"id": sid, "before": abs(src["rms"] - base["rms"]),
            "after": abs(src["rms"] - mix["rms"]), "peak": mix["peak"],
            "labels": labels, "linked": int("ch9ins1" in c["voices"]), "matched": matched,
            "notes": sum(d["count"] for d in report["decisions"].values())}


def summarize(results):
    p.check(results, "no candidates selected")
    for item in results:
        print(item["id"], f'{item["before"]:.3f} -> {item["after"]:.3f} dB')
    for key in ("before","after"):
        values = [row[key] for row in results]
        print(key, f'mean={statistics.mean(values):.3f}, median={statistics.median(values):.3f}, '
                   f'max={max(values):.3f}')
    print("improved", sum(r["after"] < r["before"] for r in results), "/", len(results),
          "peak", round(max(row["peak"] for row in results),5))
    print(sum((row["labels"] for row in results), Counter()))
    print({k:sum(r[k] for r in results) for k in ("matched","notes","linked")})


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("ids", nargs="*", help="e.g. 01 02 32 (default: all non-reference songs)")
    parser.add_argument("--force", action="store_true", help="replace generated candidates only")
    parser.add_argument("--jobs", type=int, default=4)
    parser.add_argument("--verify", action="store_true", help="replay saved candidates and print album metrics")
    args = parser.parse_args()
    CACHE.mkdir(parents=True, exist_ok=True)
    ids = [sid for sid in (args.ids or [k for k in p.SONGS if k.isdigit()]) if sid not in REFS]
    for sid in ids:
        p.check(sid in p.SONGS and p.basis(sid)[0] != "furPath", "cannot retune hand-edited .fur")
    if args.verify:
        with ThreadPoolExecutor(min(8, max(args.jobs,1))) as pool:
            summarize(list(pool.map(verify, ids)))
        return
    refs = [part for sid in REFS for part in parts(sid, view(sid))]
    link = view("31")["voices"]["ch9ins1"]["target"]
    baseline = measure(p.build("31", p.initial()) / "target.vgm")
    offset = baseline["rms"] - measure(p.SONGS["31"])["rms"]
    with ThreadPoolExecutor(min(8, max(args.jobs,1))) as pool:
        tasks = {k: pool.submit(tune, k, refs, link, offset, args.force) for k in ids}
        errors = []
        for k, task in tasks.items():
            try:
                task.result()
            except Exception as e:
                errors.append((k, str(e)))
    if errors:
        raise RuntimeError(errors)


if __name__ == "__main__":
    main()
