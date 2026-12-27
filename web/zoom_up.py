"""Label Zoom Up's YM2151 slots, then arrange a separate ROM-only YM2413 version."""
import argparse
import json
from functools import lru_cache
from urllib.request import Request, urlopen

from arsys import fm_signature, fui
import project as p

SID = "02"
SOURCE = "fa31d58c487fe41c1b4ca4cd343af93192b750d165530c630a0677bebb8ee1f8"
LEAD = ("Glass Lead", "Saw Brass", "Brass Fifth", "Electric Guitar", "Electric Guitar - Fast Release")
LABELS = {
    1: ("Plucked Keys", "Bell Hit"),
    2: ("Soft Mallet", "Muted Guitar", "Harpsichord", "Bell Hit"),
    3: ("Electric Bass", "Slap Bass", "Slap Bass - Pop", "Synth Bass"),
    4: ("Kick", "Hi-Hat", "Snare"),
    5: (*LEAD, "Electric Bass"),
    6: (*LEAD, "Hi-Hat", "Kick", "Snare"),
    7: (*LEAD, "Electric Bass"),
    8: ("Plucked Keys", "Bell Hit"),
}


def operations(view):
    names = {f"ch{ch}ins{i}": label for ch, sequence in LABELS.items()
             for i, label in enumerate(sequence, 1)}
    patches = {k: row["source"] for k, row in view["voices"].items() if "source" in row}
    p.check(p.source_id(SID) == SOURCE and names.keys() == patches.keys(), "Unexpected source or slots")
    # FM5/7 double the lead. FM6 repeats it later, then switches to kit parts.
    # Both brass routings use high feedback. The guitar pair uses serial FM.
    for i, alg in enumerate((3, 5, 4, 0, 0), 1):
        lead = patches[f"ch5ins{i}"]
        p.check(lead["alg"] == alg and lead["fb"] == 7, "Lead patch changed")
        for ch in (6, 7):
            p.check(fm_signature(lead) == fm_signature(patches[f"ch{ch}ins{i}"]),
                    "Lead and delay no longer match")
    return [dict(op="voice", slot=k, source={"name": name}) for k, name in names.items()]


def prepare():
    h = p.history(SID)
    state = p.current(h)
    p.check(h["cursor"] == 1 and len(h["items"]) == 2 and not h.get("proposal")
            and state == p.apply(SID, p.initial(), [{"op": "candidate"}]),
            "The automatic candidate has changed. No labels applied.")
    before = p.build(SID, state)
    ops = operations(p.view_for(before))
    after = p.build(SID, p.apply(SID, state, ops))
    p.check((before/"target.vgm").read_bytes() == (after/"target.vgm").read_bytes(),
            "Labeling changed the YM2413 output")
    return dict(revision=h["revision"], version=2, mode="commit", ops=ops,
                label="Zoom Up - Identify YM2151 brass, guitars, bass and drums by patch")


def first_pass(view):
    """Use only saved macro sequences and stock YM2413 presets."""
    ops = []

    @lru_cache(None)
    def library(name):
        return fui(p.ROOT/"instruments"/"YM2413"/(name+".fui"))

    def put(ch, i, patch, level=None, shift=0, title=None):
        slot = f"ch{ch}ins{i}"
        if isinstance(patch, int):
            # The bell hit is an unmodified ROM voice with no active macros.
            target = dict(view["voices"]["ch1ins2"]["target"], opllPreset=patch)
            p.check(not any(m["val"] for m in target["macros"]), "Expected a bare preset")
        else:
            target = dict(library(patch))
        if title:
            target["name"] = title
        if ch == 9:
            target["name"] = target["name"].replace("link:ch5ins3", "link:ch4ins3")
        p.check(1 <= target["opllPreset"] <= 15 and
                all(1 <= value <= 15 for value in target["macros"][3]["val"]),
                "Custom presets are disabled for this pass")
        ops.append(dict(op="voice", slot=slot, target=target))
        for note in view["channels"][ch-1]["notes"]:
            if note["slot"] != slot:
                continue
            edit = {}
            if level is not None:
                edit["volume"] = level if level >= 0 else max(1, note["volume"]+level)
            # Fixed kit tags otherwise hide the original seven-second crescendo.
            if slot == "ch4ins1":
                edit["volume"] = 15-round((note["tl"]-13)/4)
            elif slot == "ch4ins2":
                edit["volume"] = min(15, note["volume"]+1)
            elif slot == "ch4ins3":
                edit["volume"] = 13-round((note["tl"]-15)/4)
            if shift:
                edit["transpose"] = shift
            if edit:
                ops.append(dict(op="note", key=f"{ch}:{note['index']}", set=edit))

    for ch in (1, 8):
        put(ch, 1, "Electric Bass", title="Plucked Keys")
        put(ch, 2, 3, -2, title="Bell Hit")
    put(2, 1, "Saxophone - Synth Attack", -3, title="Soft Mallet")
    put(2, 2, 10, title="Muted Guitar")
    put(2, 3, 11, title="Harpsichord")
    put(2, 4, 3, 8, title="Bell Hit")
    put(3, 1, "Electric Guitar - Upright Bass to Synth", -1, title="Electric Bass")
    put(3, 2, "Slap Bass")
    put(3, 3, "Slap Bass - Short Decay", shift=-12)
    put(3, 4, "Electric Bass", shift=-12, title="Synth Bass")
    for ch in (4, 6):
        put(ch, 1 if ch == 4 else 7, "Kick", 15)
        put(ch, 2 if ch == 4 else 6, "Hi-Hat", 13)
        put(ch, 3 if ch == 4 else 8, "Snare - Accent", 13 if ch == 4 else 12)
    put(9, 1, "Snare - High Layer")
    # Compensate carrier multiples on the whole pitch curve. The original
    # 3x carrier needs a fifth below the converter's nearest octave (4x).
    for ch in (5, 6, 7):
        put(ch, 1, 10, 11, title="Glass Lead")
        put(ch, 2, 7, 11 if ch == 6 else 12, -12, "Saw Brass")
        put(ch, 3, "Tuba", 11 if ch == 6 else 12, -5, "Brass Fifth")
        put(ch, 4, "Electric Guitar - Upright Bass to Synth", -2)
        put(ch, 5, "Electric Guitar - Double Attack with Oboe", 11 if ch == 6 else 12, -5)
        if ch != 6:
            put(ch, 6, 15, 13, title="Electric Bass")
    gains = [-3, 2, 3, 0, 0, 1, 0, -3, -1]
    ops.extend(dict(op="gain", channel=i, steps=g) for i, g in enumerate(gains, 1))
    return ops


def arrangement():
    h = p.history(SID)
    base = p.apply(SID, p.initial(), [{"op": "candidate"}])
    labels = operations(p.view_for(p.build(SID, base)))
    tagged = p.apply(SID, base, labels)
    p.check(h["cursor"] == 2 and len(h["items"]) == 3 and not h.get("proposal")
            and p.current(h) == tagged, "Zoom Up v3 has changed. No arrangement applied.")
    return dict(revision=h["revision"], version=3, mode="commit",
                ops=first_pass(p.view_for(p.build(SID, tagged))),
                label="Zoom Up - ROM and library pass with brass, guitar and slap bass")


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--arrange", action="store_true", help="Build v4 from the labeled v3")
    payload = arrangement() if parser.parse_args().arrange else prepare()
    request = Request("http://127.0.0.1:8732/api/action?id=02", data=p.pack(payload),
                      headers={"Content-Type": "application/json"})
    with urlopen(request, timeout=90) as response:
        print(json.load(response))
