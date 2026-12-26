"""Rebuild the Arsys Logo brass arrangement from the paired Furnace instruments."""
import json
from pathlib import Path
import tempfile

import project as p

SID = "01"
ROLES = {
    "ch1ins1": ("Mellow Brass", "Lead"),
    "ch2ins1": ("Mellow Brass", "Echo"),
    "ch3ins1": ("Low Brass", "Arpeggio"),
    "ch3ins2": ("Mellow Brass", "Coda"),
    "ch4ins1": ("Trumpet", "Octave"),
    "ch5ins1": ("Trumpet", "Harmony"),
    "ch6ins1": ("Low Brass", "Bass"),
    "ch7ins1": ("Trumpet", "Left Echo"),
    "ch8ins1": ("Trumpet", "Right Echo"),
}
# Steps of ~3 dB. Keep echoes quieter and leave headroom for the doubled lead.
GAIN = [2, 2, 0, -4, -4, -2, -4, -4, 0]


def fui(path):
    with tempfile.TemporaryDirectory(dir=p.CACHE) as tmp:
        out = Path(tmp)/"voice.json"
        p.cli("decode", path, out)
        voice = json.loads(out.read_bytes())
        voice.pop("originalFuiBase64", None)
        return voice


def fm_signature(v):
    return (v["alg"], v["fb"], v["fms"], v["ams"],
            tuple(tuple(op[k] for k in ("mult","dt","dt2","ar","dr","d2r","sl","rr","rs"))
                  for op in v["op"]))


def operations():
    ref = p.ALBUM / p.SONGS["31"].stem / "fui"
    library = p.view_for(p.build("31",p.initial()))["voices"]
    targets = {}
    for key, name in (("ch2ins1", "trumpet"), ("ch3ins1", "trum")):
        opm = fui(ref/(key+"_ym2151.fui"))
        opll = fui(ref/"from_fur"/(key+"-"+name+".fui"))
        p.check(fm_signature(opm)==fm_signature(library[key]["source"])
                and library[key]["source"]["name"].endswith("-trum"))
        p.check(opll["type"]==13 and opll["opllPreset"]==7 and
                not any(m["val"] for m in opll["macros"]))
        targets[key] = opll
    source = p.view_for(p.build(SID,p.initial()))["voices"]
    p.check(set(source)==set(ROLES))
    ops = []
    for key,(family,role) in ROLES.items():
        voice = source[key]["source"]
        original = fui(p.ALBUM/p.SONGS[SID].stem/"fui"/(key+"_ym2151.fui"))
        p.check(fm_signature(voice)==fm_signature(original), "Source patch does not match FUI file")
        # All four source patches have high feedback and equal operator
        # multiples. They differ in routing, register, detuning and envelopes.
        p.check(voice["alg"] in (4,5) and voice["fb"]==7 and
                len({op["mult"] for op in voice["op"]})==1)
        donor = targets["ch2ins1" if voice["alg"]==4 else "ch3ins1"]
        ops.append(dict(op="voice",slot=key,source=dict(name=f"{key}-{family} · {role}"),
                        target=dict(donor,name=f"{key}-Trumpet · {role}")))
    ops.extend(dict(op="gain",channel=i,steps=g) for i,g in enumerate(GAIN,1))
    return ops


def apply():
    h = p.history(SID)
    current = p.current(h)
    p.check(h["cursor"]==1 and len(h["items"])==2 and not h.get("proposal")
            and current==p.apply(SID,p.initial(),[{"op":"candidate"}]),
            "The automatic candidate has been edited. No changes made.")
    return p.action(SID, dict(revision=h["revision"],version=2,ops=operations(),
                              label="Arsys Logo · Brass labels and trumpet FUI arrangement"))


if __name__ == "__main__":
    print(apply())
