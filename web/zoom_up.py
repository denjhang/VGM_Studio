"""Identify the original YM2151 slots in Zoom Up without changing the conversion."""
import json
from urllib.request import Request, urlopen

from arsys import fm_signature
import project as p

SID = "02"
SOURCE = "fa31d58c487fe41c1b4ca4cd343af93192b750d165530c630a0677bebb8ee1f8"
LEAD = ("Glass Lead", "Saw Brass", "Brass Fifth", "Electric Guitar", "Electric Guitar - Fast Release")
LABELS = {
    1: ("Plucked Keys", "Bell Hit"),
    2: ("Soft Mallet", "Muted Guitar", "Shamisen", "Bell Hit"),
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


if __name__ == "__main__":
    request = Request("http://127.0.0.1:8732/api/action?id=02", data=p.pack(prepare()),
                      headers={"Content-Type": "application/json"})
    with urlopen(request, timeout=90) as response:
        print(json.load(response))
