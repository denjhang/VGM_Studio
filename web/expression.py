"""A musical view over immutable YM2151 register blocks. All time units are samples."""
from math import floor
from statistics import median


def _vibrato(points, length, rate):
    # Look for a run of repeatable extrema. Alternating between two discrete
    # pitches (a trill) alone is not sufficient evidence for a pitch LFO.
    turns = [i for i in range(1, len(points)-1)
             if (points[i][1]-points[i-1][1])*(points[i+1][1]-points[i][1]) < 0]
    if len(turns) < 4:
        return None
    intervals = []
    for a, b in zip(turns, turns[1:]):
        dt = points[b][0] - points[a][0]
        width = abs(points[b][1] - points[a][1])
        if rate/32 <= dt <= rate/4 and 7 <= width <= 220 and b > a+1:
            intervals.append((a, b, dt, width))
        else:
            intervals.append(None)
    best = None
    run = []
    for pair in intervals + [None]:
        if run and (not pair or not (.55 <= pair[2]/run[0][2] <= 1.65 and
                                      .60 <= pair[3]/run[0][3] <= 1.60)):
            if len(run) >= 3 and (not best or len(run) > len(best)):
                best = run
            run = []
        if pair:
            run.append(pair)
    if not best:
        return None
    half = median(p[2] for p in best)
    period = median(a[2]+b[2] for a, b in zip(best, best[1:]))
    hz = rate / period
    if not 2.5 <= hz <= 13:
        return None
    depth = median(p[3] for p in best) / 2
    centers = [(points[a][1]+points[b][1])/2 for a, b, _, _ in best]
    center = median(centers)
    if max(abs(x-center) for x in centers) > max(5, depth*.45):
        return None
    first, last = best[0][0], best[-1][1]
    lo = max(0, points[first][0]-1.25*half)
    hi = points[last][0]+1.25*half
    while first > 0 and points[first-1][0] >= lo and abs(points[first-1][1]-center) <= depth*1.35:
        first -= 1
    while last+1 < len(points) and points[last+1][0] <= hi and abs(points[last+1][1]-center) <= depth*1.35:
        last += 1
    if points[last][0]-points[first][0] < 1.85*period:
        return None
    end = length if length <= points[last][0]+half*.65 else points[last][0]
    return dict(type="vibrato", start=points[first][0], end=end, rateHz=round(hz, 3),
                depthCents=round(depth, 2), centerCents=round(center, 2))


def _motion(points, length, rate):
    if len(points) < 2:
        return []
    start, base = points[0]
    end, target = points[-1]
    delta = target - base
    peak = max((p-base for _, p in points), key=abs)
    distance = sum(abs(b[1]-a[1]) for a, b in zip(points, points[1:]))
    # A slide has a connected ramp to a new, held pitch. A returning or
    # unresolved sweep is a bend. Keep uncertain fine changes as pitch data.
    steps = [abs(b[1]-a[1]) for a, b in zip(points, points[1:])]
    if min(steps) >= 75 and len(set(p for _, p in points)) <= 2:
        kind = "pitch"
    elif (len(points) >= 4 and abs(delta) >= 75 and abs(delta) >= .9*distance and
            length-end >= rate*.035 and end-points[1][0] >= rate*.012):
        kind = "slide"
    elif len(points) >= 3 and abs(peak) >= 14:
        kind = "bend"
    else:
        kind = "pitch"
    return [dict(type=kind, start=points[1][0], end=end, deltaCents=round(
        peak if kind == "bend" else delta, 2), targetCents=round(target, 2))]


def classify(points, length, rate=44100):
    """Input is a deglitched, change-only curve in cents, including its initial value."""
    vibrato = _vibrato(points, length, rate)
    if not vibrato:
        return _motion(points, length, rate)
    before = [p for p in points if p[0] < vibrato["start"]]
    after = [p for p in points if p[0] > vibrato["end"]]
    if after:
        after.insert(0, (vibrato["end"], vibrato["centerCents"]))
    return _motion(before, vibrato["start"], rate) + [vibrato] + _motion(after, length, rate)


def _pitch(kc, kf):
    return 25 + kc - (kc >> 2) + kf/64


def _split_steps(first, group, blocks, rate):
    """Stable, abrupt legato changes are new pitches with no new attack."""
    points = group["points"]
    length = group["length"]
    boundaries = {blocks[i]["startSample"]-blocks[first]["startSample"]: i
                  for i in range(first+1, first+group["count"])}
    begin = offset = 0
    head = first
    for j in range(1, len(points)):
        t, p = points[j]
        if abs(p-points[j-1][1]) < .80 or t-points[j-1][0] < rate*.060:
            continue
        if (points[j+1][0] if j+1 < len(points) else length)-t < rate*.060:
            continue
        # A coalesced KF write can lead the actual KC boundary by a few samples.
        at = next((k for k in range(t, t+65) if k in boundaries), None)
        if at is None:
            continue
        index = boundaries[at]
        yield head, dict(count=index-head, length=at-offset, attack=head==first,
                         points=[[max(0, x-offset), y] for x, y in points[begin:j]])
        head, begin, offset = index, j, at
    yield head, dict(count=group["count"]-(head-first), length=length-offset, attack=head==first,
                     points=[[max(0, x-offset), y] for x, y in points[begin:]])


def _read(channel, rate, total=None):
    """Follow key edges across splitter boundaries and restore pre-key register state."""
    ch = channel["index"]
    kc = kf = 0
    gate = False
    orphans = iter(channel.get("orphans", []))
    orphan = next(orphans, None)
    groups = {}
    for i, block in enumerate(channel["notes"]):
        t = block["startSample"]
        while orphan and orphan["atSample"] <= t:
            for r in orphan["regs"]:
                if r["reg"] == 0x28+ch:
                    kc = r["val"] & 127
                elif r["reg"] == 0x30+ch:
                    kf = r["val"] >> 2
            orphan = next(orphans, None)
        if not gate or t != prev_end:
            start = t
            points = [[0, _pitch(kc, kf)]]
            group = groups[i] = dict(count=0, points=points)
            burst = t
        group["count"] += 1
        prev_end = block["endSample"]
        group["length"] = prev_end-start
        for seg in block["segments"]:
            at = seg["atSample"]
            for r in seg["regs"]:
                reg, val = r["reg"], r["val"]
                if reg == 8 and val & 7 == ch:
                    gate = bool(val & 0x78)
                elif reg == 0x28+ch or reg == 0x30+ch:
                    if reg == 0x28+ch:
                        kc = val & 127
                    else:
                        kf = val >> 2
                    # KC and KF are two parts of one frequency. CPU writes can
                    # straddle a splitter boundary; group only a bounded burst.
                    if at-burst <= 64:
                        points[-1][1] = _pitch(kc, kf)
                    else:
                        points.append([at-start, _pitch(kc, kf)])
                        burst = at
    # Some loops end while the key is held. The splitter leaves the final
    # block at zero length even when there are later KF writes inside it.
    if gate and total is not None:
        group["length"] = total-start
    groups = {index: part for first, group in groups.items()
              for index, part in _split_steps(first, group, channel["notes"], rate)}
    if gate and total is not None:
        groups[max(groups)]["heldUntil"] = total
    for group in groups.values():
        points = group.pop("points")
        pitch = group["pitch"] = floor(points[0][1]+.5)
        curve = [[t, (p-pitch)*100] for j, (t, p) in enumerate(points)
                 if not j or p != points[j-1][1]]
        if curve[0][1]:
            group["fineCents"] = round(curve[0][1], 2)
        if len(curve) > 1:
            group["curve"] = curve
            group["effects"] = classify(curve, group["length"], rate)
    return groups


def analyze(doc):
    time = doc["timeBase"]
    return [_read(c, time["sampleRate"], time["totalSamples"]) for c in doc["channels"]]


def _note(parts, group):
    head, last = parts[0], parts[-1]
    note = dict(head, pitch=group["pitch"]+head["transpose"], attack=group["attack"],
                end=last["end"], baseEnd=last["baseEnd"])
    if len(parts) > 1:
        note["parts"] = [n["index"] for n in parts]
        if "volume" in head:
            levels = [[0, head["volume"]]]
            for part in parts[1:]:
                if part["volume"] != levels[-1][1] and part["baseStart"] < last["baseEnd"]:
                    levels.append([part["baseStart"] - head["baseStart"], part["volume"]])
            if len(levels) > 1:
                note["volumeCurve"] = levels
    if "fineCents" in group:
        note["fineCents"] = group["fineCents"]
    if "curve" in group and group["length"]:
        ratio = (last["baseEnd"]-head["baseStart"]) / group["length"]
        if ratio > 0:
            note["curve"] = [[round(t*ratio), p] for t, p in group["curve"]]
            note["effects"] = [dict(fx, start=round(fx["start"]*ratio), end=round(fx["end"]*ratio),
                                    **({"rateHz": round(fx["rateHz"]/ratio, 3)} if "rateHz" in fx else {}))
                               for fx in group["effects"]]
    return note


def musical_view(view, groups):
    """Keep the compiler's block table untouched, including old per-block edits."""
    lanes = []
    for ch, lane in enumerate(view["channels"]):
        source = lane["notes"]
        notes = []
        i = 0
        while i < len(source):
            head = source[i]
            origin = head.get("sourceChannel", ch+1)-1
            index = head.get("sourceIndex", head["index"])
            group = groups[origin].get(index) if origin < len(groups) else None
            if group:
                parts = source[i:i+group["count"]]
                if len(parts) == group["count"] and all(
                    b.get("sourceChannel", ch+1)-1 == origin and
                    b.get("sourceIndex", b["index"]) == index+j and a["baseEnd"] == b["baseStart"] and
                    b["transpose"] == head["transpose"] and b["slot"] == head["slot"]
                    for j, (a, b) in enumerate(zip(parts, parts[1:]), 1)
                ):
                    last = parts[-1]
                    if ("heldUntil" in group and last["baseStart"] == last["baseEnd"]
                            and i+len(parts) == len(source)):
                        parts[-1] = dict(last, baseEnd=group["heldUntil"], end=view["timeBase"]["totalSamples"])
                    notes.append(_note(parts, group))
                    i += len(parts)
                    continue
            # A legacy edit may have removed/separated one continuation. Do
            # not merge across that gap, a new instrument, or an inserted note.
            notes.append(head)
            i += 1
        lanes.append(dict(lane, notes=notes))
    return dict(view, channels=lanes)
