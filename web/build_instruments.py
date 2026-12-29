"""Rebuild the editable FM library from the hand-authored Spindizzy II references."""
from collections import defaultdict, Counter
from concurrent.futures import ThreadPoolExecutor
import json
from pathlib import Path
import re
import tempfile

import arsys
import project as p
from arsys import fui

ROOT = p.ROOT / "instruments"
CHIPS = {13: "YM2413", 33: "YM2151"}
ROM = ["Custom", "Violin", "Guitar", "Piano", "Flute", "Clarinet", "Oboe", "Trumpet",
       "Organ", "Horn", "Synth", "Harpsichord", "Vibraphone", "Synth Bass", "Upright Bass", "Electric Guitar"]
TAG = re.compile(r"-(noteoff|note|vol|link)[:_](.*?)(?=-(?:noteoff|note|vol|link)[:_]|$)")
POINTS = {"31": "Grass Maze", "33": "Oily Way"}

# Pinned, auditioned releases only. A song's latest working version may be a trial.
# Each source identifies the exported FUI, original slot and silent pre-roll policy.
NOISE = {
    "out/03-Paradise/YM2413-v173/White Noise SD.fui": ("ch6ins2", False),
    "out/05-CLUSTER/YM2413/White Noise Hat - v7.fui": ("ch2ins2", False),
    "out/08-Quadrant-2/YM2413-v221/WN Mid.fui": ("ch2ins1", True),
    "out/08-Quadrant-2/YM2413-v221/WN Low.fui": ("ch2ins2", True),
    "out/08-Quadrant-2/YM2413-v221/WN Tick.fui": ("ch2ins3", True),
    "out/08-Quadrant-2/YM2413-v221/WN Snap.fui": ("ch2ins4", True),
    "out/09-Ramp-Run/YM2413-v8/Closed Hat.fui": ("ch2ins2", True),
    "out/09-Ramp-Run/YM2413-v8/Open Hat.fui": ("ch2ins4", False),
}


def noise_inputs():
    for path in NOISE:
        yield path, fui(p.ROOT / path)


def inputs():
    # Skip version snapshots and automatic per-slot ROM guesses.
    dirs = [p.ALBUM / p.SONGS[sid].stem for sid in POINTS]
    folders = [dirs[1]/"ins", dirs[0]/"fui"/"from_fur", dirs[1]/"ins"/"from_fur"]
    files = [f for folder in folders for f in sorted(folder.glob("*.fui"))]
    if len(list(folders[0].glob("*.fui"))) != 85:
        raise ValueError("Expected the complete 85-file audition set")
    for sid in POINTS:
        view = p.view_for(p.build(sid, p.initial()))
        for key, pair in view["voices"].items():
            for side in ("source", "target"):
                if side in pair:
                    yield f"{sid}/{key}/{side}", pair[side]
    with ThreadPoolExecutor(4) as pool:
        for f, v in zip(files, pool.map(fui, files)):
            yield f.relative_to(p.ALBUM).as_posix(), v
    # Recreate v4 without depending on the mutable local undo history.
    state = p.apply("01", p.initial(), arsys.operations()+arsys.custom_brass())
    for key, pair in p.view_for(p.build("01", state))["voices"].items():
        for side in ("source", "target"):
            yield f"01/v4/{key}/{side}", pair[side]
    yield from noise_inputs()


def signature(v):
    # An immediate Wave can override the ROM preset. Keep the initial carrier
    # ratio because the converter uses it to compute the octave before macros.
    active = [(j, i, m) for j, seq in enumerate([v["macros"], *v["opMacros"]])
              for i, m in enumerate(seq) if m["val"]]
    tags = dict(TAG.findall(v["name"]))
    wave = v["macros"][3]
    preset = v["opllPreset"]
    if v["type"] == 13 and preset and 0 not in wave["val"]:
        first = preset
        if wave["val"] and wave["delay"] == 0 and wave["type"] == 0:
            first = {6: 2, 13: 0.5}.get(preset, 1)
        params = (first, v["alg"], v["block"])
    else:
        params = {k: val for k, val in v.items() if k not in ("name", "macros", "opMacros")}
    return json.dumps([v["type"], params, active, tags], sort_keys=True)


def groups(items):
    unique = defaultdict(list)
    for path, v in items:
        unique[signature(v)].append((path, v))
    return list(unique.values())

# Role labels for the verified reference arrangements, in channel/slot order.
LABELS = {
    "31": [
        ("Pad", "Light Square Pad"), ("Celesta", "Vibraphone"),
        ("Trumpet", "Trumpet"), ("Vibraphone", "Clean Vibraphone"),
        ("Trumpet", "Trumpet"), ("Shamisen", "Clean Guitar"),
        ("Shamisen - Bright", "Guitar"), ("Acid Bass", "Synth Bass"),
        ("Shamisen - Soft", "Clean Guitar - Piano Attack"),
        ("Kick", "Kick"), ("Hi-Hat", "Hi-Hat"), ("Snare", "Snare - Accent"),
        ("Pad - Bright", "Pad - Piano Attack"), ("Acid Bass - Soft", "Synth Bass - Soft"),
        ("Shamisen - Echo", "Clean Guitar"), ("Square Pad", "Square Pad"),
        ("Vibraphone - Soft", "Light Vibraphone"), ("Square Pad", "Sine Pad"),
        ("Vibraphone - Soft", "Dark Vibraphone"), (None, "Snare - High Layer"),
    ],
    "33": [
        ("Detuned Square Pad", "Light Square Pad"), ("Square Pad", "Light Square Pad"),
        ("Electric Guitar", "Electric Guitar - Harpsichord to Flute"),
        ("Electric Guitar - Fast Release", "Electric Guitar - Fast Release"),
        ("Slap Bass", "Slap Bass"), ("Slap Bass - Pop", "Slap Bass - Pop"),
        ("Slap Bass - Alternate", "Slap Bass - Short Decay"), ("Electric Bass", "Electric Bass"),
        ("Kick", "Kick"), ("Hi-Hat", "Hi-Hat"), ("Snare", "Snare"),
        ("Electric Guitar", "Electric Guitar - Harpsichord to Synth"),
        ("Square Pad - Vibrato", "Square Pad - Detuned Low"),
        ("Square Pad - Soft", "Square Pad - Detuned Synth Bass"),
        ("Square Pad - Vibrato", "Light Square Pad - Soft"),
        ("Square Pad - Soft", "Sine Pad - Detuned High"), (None, "Snare - Short High Layer"),
    ],
}
EXPORT = {
    "ch3ins1": "Electric Guitar - Layered Attack",
    "ch3ins2": "Electric Guitar - Layered Fast Release",
    "ch4ins1": "Slap Bass - Long Decay",
    "ch4ins2": "Slap Bass - Soft Pop",
    "ch6ins1": "Electric Guitar - Harpsichord to Flute",
    "ch7ins2": "Square Pad - Synth Bass Attack",
}
FAMILY = {
    "saxphone": "Saxophone", "trum": "Trumpet", "vib": "Vibraphone",
    "dark vib": "Dark Vibraphone", "light vib": "Light Vibraphone",
    "epiano": "Electric Piano", "guitar dark": "Dark Guitar",
    "whistle vib": "Whistle - Vibrato", "vib-tuba": "Tuba - Vibrato",
    "pad sq": "Square Pad", "pad sq dark": "Dark Square Pad",
    "pad sq light": "Light Square Pad", "nokia 3310 dark": "Nokia 3310 - Dark",
    "nokia 3310 light": "Nokia 3310 - Light", "chiba": "Shakuhachi",
}


def audition_name(stem, v):
    wave = v["macros"][3]["val"]
    if stem in ("slap bass", "slap bass2"):
        return "Slap Bass - Harpsichord Attack" if stem == "slap bass" else "Slap Bass - Long Decay"
    if stem.startswith("eguitar"):
        shade = "Light " if stem.endswith("-light") else "Dark " if stem.endswith("-dark") else ""
        if len(wave) == 3:
            return "Electric Guitar - Double Attack with " + ROM[wave[1]]
        return shade + "Electric Guitar - " + " to ".join(ROM[n] for n in wave)
    family = re.sub(r"[\s-]+\d+-\d+$", "", stem).strip()
    name = FAMILY.get(family, family.title())
    if family in ("saxphone", "noise", "chiba", "pad sq", "pad sq dark", "pad sq light",
                  "light pad", "nokia 3310", "organ", "pipe", "saw brass", "violin"):
        name += " - " + ROM[wave[0]] + " Attack"
    return name


def catalog(items):
    slots = {s: [f"ch{i}ins{j}" for i, count in enumerate(counts, 1) for j in range(1, count+1)]
             for s, counts in {"31": [2,2,3,2,4,2,2,2,1], "33": [2,0,2,4,3,1,2,2,1]}.items()}
    labels = {s: dict(zip(slots[s], LABELS[s], strict=True)) for s in POINTS}
    def label(path, v):
        if path in NOISE:
            return TAG.split(v["name"], maxsplit=1)[0]
        if path.startswith("01/v4/"):
            return v["name"].split("-", 1)[1].replace(" · ", " - ")
        if path.split("/")[0] in POINTS:
            sid, key, side = path.split("/")
            return labels[sid][key][int(side == "target")]
        if "/from_fur/" in path:
            key = Path(path).stem.split("-")[0]
            if path.startswith("33 ") and key in EXPORT:
                return EXPORT[key]
            if path.startswith("33 "):
                return {"ch5ins3": "Snare - Accent", "ch7ins1": "Square Pad",
                        "ch8ins1": "Light Square Pad", "ch8ins2": "Sine Pad",
                        "ch9ins1": "Snare - High Layer"}.get(key, labels["33"][key][1])
            return labels[path[:2]][key][1]
        return audition_name(Path(path).stem, v)

    records = []
    for group in groups(items):
        path, v = group[0]
        name = label(path, v)
        if v["type"] == 13 and v["opllPreset"] == 0:
            name = "Custom - " + name.split(" - ")[0]
        chip = CHIPS[v["type"]]
        aliases = sorted({label(f, x) for f, x in group} - {name})
        data = dict(chip=chip, name=name, aliases=aliases,
                    sources=[dict(path=f, original=x["name"] or Path(f).stem) for f, x in group])
        if chip == "YM2413":
            data.update(preset=v["opllPreset"], wave=v["macros"][3]["val"],
                        custom=v["opllPreset"] == 0 or 0 in v["macros"][3]["val"])
            for source in data["sources"]:
                if source["path"] in NOISE:
                    slot, prime = NOISE[source["path"]]
                    source.update(slot=slot)
                    data.update(primeSilentTick=prime, volume=v["macros"][0]["val"],
                                arpeggio=v["macros"][1]["val"])
                    aliases.append("White Noise " + name.removeprefix("WN ").removeprefix("White Noise "))
            data["aliases"] = sorted(set(aliases) - {name})
        records.append((data, v))
    counts = Counter((r["chip"], r["name"]) for r, _ in records)
    for data, v in records:
        if counts[data["chip"], data["name"]] > 1:
            data["name"] += " - " + POINTS[data["sources"][0]["path"][:2]]
        data["file"] = data["chip"] + "/" + data["name"] + ".fui"
    return sorted(records, key=lambda pair: pair[0]["file"])


def encode(pair):
    data, v = pair
    suffix = "".join("-"+k+":"+value for k, value in TAG.findall(v["name"]))
    voice = dict(v, name=data["name"]+suffix)
    with tempfile.TemporaryDirectory(dir=p.CACHE) as tmp:
        code, out = Path(tmp)/"voice.json", Path(tmp)/"voice.fui"
        code.write_bytes(p.pack(voice))
        p.cli("encode", code, out)
        check = fui(out)
        if check["name"] != voice["name"] or signature(check) != signature(v):
            raise ValueError("FUI round trip changed "+data["file"])
        return out.read_bytes()


def build(items):
    records = catalog(items)
    files = [r["file"].casefold() for r, _ in records]
    if len(files) != len(set(files)):
        raise ValueError("Duplicate filename")
    with ThreadPoolExecutor(4) as pool:
        blobs = list(pool.map(encode, records))
    # Validate the entire bank before replacing any generated files.
    for (entry, _), blob in zip(records, blobs):
        path = ROOT/entry["file"]
        path.parent.mkdir(exist_ok=True, parents=True)
        p.atomic(path, blob)
    index = json.dumps([r for r, _ in records], ensure_ascii=False, indent=2)
    p.atomic(ROOT/"index.json", (index+"\n").encode())
    print(len(items), "sources", dict(Counter(r["chip"] for r, _ in records)))


if __name__ == "__main__":
    build(list(inputs()))
