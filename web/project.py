"""Local VGM Studio projects. Source bytes are immutable. All edits are sample based."""
from __future__ import annotations

import copy
import gzip
import contextlib
import hashlib
import json
import io
import os
import re
import subprocess
import tempfile
import threading
import time
import uuid
import zipfile
from functools import lru_cache
from math import floor
from pathlib import Path

import expression
import edit_history
import song_bank
from tempo import detect_tempo

ROOT = Path(__file__).resolve().parents[1]
BIN = ROOT / "cli/build"
LIB = ROOT / "docs/instrument-library.json"
CACHE = ROOT / ".work/studio"
SAVE = ROOT / "out/studio"
ALBUM = ROOT / "out/Spindizzy_II"
SONGS = {f.name[:2]: f for f in sorted((ROOT / "vgm").glob("Spindizzy_II_*/*.vgm"))}
for path in SAVE.glob("u*/source.vgm"):
    if re.fullmatch("u[0-9a-f]{16}", path.parent.name):
        SONGS[path.parent.name] = path
LOCK = {song: threading.RLock() for song in SONGS}
RATE = 44100
ENV = dict(os.environ, PATH=os.pathsep.join((str(BIN), r"D:\msys64\mingw64\bin", os.environ["PATH"])))
HOST = ROOT / "furnace-host/build/furnace-preview.exe"
SCHEMA = "vgm-studio/project-1"
REFERENCES = {"31": 18, "33": 11}
# Published project-1 arrangements used an attack-only single-step ARP.
# Preserve their tuning until the corresponding instrument's ARP is edited.
LEGACY_ARP_PROJECTS = {"01", "02", *REFERENCES}


def check(ok, msg="Invalid parameter"):
    if not ok:
        raise ValueError(msg)


def integer(x, low, high):
    check(type(x) is int and low <= x <= high, f"Expected {low} ~ {high} integer")
    return x


def pack(obj):
    return json.dumps(obj, ensure_ascii=False, separators=(",", ":"), allow_nan=False).encode()


def digest(data):
    return hashlib.sha256(data).hexdigest()


def atomic(path, data):
    path.parent.mkdir(parents=True, exist_ok=True)
    tmp = path.with_suffix("." + uuid.uuid4().hex + ".tmp")
    tmp.write_bytes(data)
    tmp.replace(path)


def run(*args):
    p = subprocess.run([str(a) for a in args], cwd=ROOT, env=ENV, capture_output=True,
                       timeout=120, creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
    if p.returncode:
        raise ValueError((p.stderr or p.stdout).decode("utf8", "replace")[-600:]
                         or f"Engine returned {p.returncode}")


def cli(*args):
    run(BIN / "studio.exe", *args)


def metadata(sid):
    title = SONGS[sid].stem
    if sid.startswith("u"):
        title = "＋  " + (SAVE / sid / "title.txt").read_text(encoding="utf8")
    return {"id": sid, "name": title, "album": "Local import" if sid.startswith("u") else "Spindizzy II",
            "reference": f"v{REFERENCES[sid]}" if sid in REFERENCES else None,
            "saved": history_file(sid).exists(), "candidate": candidate_file(sid).exists()}


def history_file(sid):
    path = SAVE / sid / "edits.sqlite3"
    return path if path.exists() else SAVE / sid / "edits.json.gz"


def migrate_history(sid):
    with LOCK[sid]:
        old = history_file(sid)
        if not old.exists() or old.suffix != ".gz":
            return
        h = history(sid)
        number_versions(sid, h)
        # create() compares the complete replay with the old history before
        # publishing the database. A failed conversion leaves the gzip intact.
        edit_history.create(old.with_name("edits.sqlite3"), h)
        old.unlink()


def candidate_file(sid):
    return SAVE / sid / "candidate.json.gz"


def save_gz(path, obj):
    atomic(path, gzip.compress(pack(obj), compresslevel=6, mtime=0))


def read_gz(path):
    return json.loads(gzip.decompress(path.read_bytes()))


def source_id(sid):
    return digest(SONGS[sid].read_bytes())


def basis(sid):
    if sid.startswith("u"):
        return "libraryPath", LIB
    fur = next((ALBUM / SONGS[sid].stem).glob("*.fur"), None)
    return ("furPath", fur) if fur else ("libraryPath", LIB)


def matches_basis(path, expected):
    # Git may check the same JSON library out with LF or CRLF line endings.
    data = path.read_bytes()
    if digest(data) == expected:
        return True
    if path.suffix != ".json":
        return False
    lf = data.replace(b"\r\n", b"\n")
    return expected in (digest(lf), digest(lf.replace(b"\n", b"\r\n")))


def source_zip(sid):
    """Keep one portable, compact, regenerable import, never a pretty-printed song."""
    path = CACHE / sid / (source_id(sid)[:16] + ".song.json.gz")
    with LOCK[sid]:
        if not path.exists() or (BIN/"vgm2json.exe").stat().st_mtime_ns > path.stat().st_mtime_ns:
            path.parent.mkdir(parents=True, exist_ok=True)
            with tempfile.TemporaryDirectory(dir=path.parent) as t:
                raw = Path(t) / "import.json"
                run(BIN / "vgm2json.exe", SONGS[sid], "-o", raw, "--no-raw", "--compact")
                atomic(path, gzip.compress(raw.read_bytes(), compresslevel=6, mtime=0))
    return path


def initial():
    return {"tempo": 1.0, "channelGain": [0] * 9, "voices": {}, "notes": {}, "added": []}


def history(sid):
    f = history_file(sid)
    if f.exists():
        h = edit_history.load(f) if f.suffix == ".sqlite3" else read_gz(f)
        check(h["format"] == SCHEMA and h["source"] == source_id(sid), "Source changed. Previous project retained for migration.")
        return h
    return {"format": SCHEMA, "source": source_id(sid), "revision": 0, "cursor": 0,
            "items": [{"label": "Imported source", "state": initial()}]}


_recent = {}


def history_identity(path):
    stat = path.stat()
    return stat.st_ino, stat.st_mtime_ns, stat.st_size


def remember_history(sid, path, h):
    if len(_recent) >= 4 and sid not in _recent:
        _recent.pop(next(iter(_recent)))
    _recent[sid] = (path, history_identity(path), h)


def save_history(sid, h):
    number_versions(sid, h)
    path = SAVE / sid / "edits.sqlite3"
    edit_history.save(path, h)
    remember_history(sid, path, h)


def read_history(sid):
    """Published states are immutable. Writers copy only the fields they edit."""
    with LOCK[sid]:
        path = history_file(sid)
        if not path.exists():
            return history(sid)
        cached = _recent.get(sid)
        if cached and cached[:2] == (path, history_identity(path)) and cached[2]["source"] == source_id(sid):
            return cached[2]
        h = history(sid)
        number_versions(sid, h)
        remember_history(sid, path, h)
        return h


def current(h):
    return h["items"][h["cursor"]]["state"]


def number_versions(sid, h):
    # Older saves have no version IDs. Revision counts requests, including
    # undo and proposals, so it is not a musical version number.
    first = REFERENCES.get(sid, 1)
    for i, item in enumerate(h["items"]):
        item.setdefault("version", first+i)
    h.setdefault("nextVersion", max(x["version"] for x in h["items"])+1)


def append_version(sid, h, item):
    number_versions(sid, h)
    item = dict(item)
    item.setdefault("baseVersion", h["items"][h["cursor"]]["version"])
    item["version"] = h["nextVersion"]
    h["nextVersion"] += 1
    h["items"] = h["items"] + [item]
    h["cursor"] = len(h["items"])-1
    h["redoVersions"] = []


def parent_version(h, index):
    # Legacy histories were linear unless the writer supplied an explicit base.
    item = h["items"][index]
    return item.get("baseVersion", h["items"][index-1]["version"] if index else None)


def redo_versions(h):
    if "redoVersions" in h:
        return h["redoVersions"]
    return [i["version"] for i in reversed(h["items"][h["cursor"]+1:])]


@lru_cache(maxsize=2)
def archives(sid):
    # Only known album folders can supply audio. Grass Maze v1 is OPM only.
    files = {}
    if sid in REFERENCES:
        root = ALBUM / SONGS[sid].stem / "versions"
        for i in range(1, REFERENCES[sid]+1):
            folder = root / f"v{i}"
            options = [folder/f"song.ym2413.v{i}.vgm", folder/"song.ym2413.vgm",
                       folder/(SONGS[sid].stem+"-song.ym2413.vgm"), folder/"song.ym2413.json"]
            path = next((f for f in options if f.is_file()), None)
            if path:
                files[i] = path
    return files


# Localize labels generated by earlier versions without rewriting user history.
def display_label(label):
    if label and not label.strip("?"):
        return "Legacy edit"
    return {"导入原曲": "Imported source", "应用参考调音候选": "Apply reference mix",
            "恢复工程快照": "Restore project snapshot"}.get(label, label)


def select_version(sid, h, version=None):
    number_versions(sid, h)
    working = h["items"][h["cursor"]]["version"]
    items = {item["version"]:item for item in h["items"]}
    files = archives(sid)
    labels = {i:"YM2413 audio archive" for i in files}
    labels.update({i:display_label(item["label"]) for i,item in items.items()})
    if version is None:
        version = working
    check(type(version) is int and version in labels, "Version missing. Refresh the song.")
    parents = {item["version"]:parent_version(h, i) for i,item in enumerate(h["items"])}
    info = dict(version=version, workingVersion=working, comparison=version!=working,
                baseVersion=parents.get(version), archive=version not in items, versions=[
                    {"number":i, "label":labels[i], "baseVersion":parents.get(i),
                     "archive":i not in items,
                     "inferred":parents.get(i) is not None and "baseVersion" not in items[i]}
                    for i in sorted(labels,reverse=True)])
    return info, items[version]["state"] if version in items else initial()


def version_file(sid, h, version=None):
    info, state = select_version(sid, h, version)
    if not info["archive"]:
        return build(sid, state)/"target.vgm"
    f = archives(sid)[version]
    if f.suffix == ".vgm":
        return f
    # Some early exports (Grass Maze v15) only have a converted register log.
    path = CACHE / sid / ("archive-"+digest(f.read_bytes())[:16]+".vgm")
    with LOCK[sid]:
        if not path.is_file() or path.stat().st_mtime_ns < (BIN/"studio.exe").stat().st_mtime_ns:
            path.parent.mkdir(parents=True,exist_ok=True)
            with tempfile.TemporaryDirectory(dir=path.parent) as tmp:
                out = Path(tmp)/"archive.vgm"
                cli("preview", f, out)
                out.replace(path)
    return path


def trim_builds(sid, keep=8, min_age=60):
    """Bound regenerable previews without touching imports or exported music."""
    root = CACHE / sid
    if not root.is_dir() or root.resolve().parent != CACHE.resolve():
        return
    candidates = []
    for folder in root.iterdir():
        if not re.fullmatch("[0-9a-f]{20}", folder.name) or not folder.is_dir():
            continue
        with contextlib.suppress(OSError):
            candidates.append(((folder / "view.json.gz").stat().st_mtime, folder))
    cutoff = time.time() - min_age
    for stamp, folder in sorted(candidates, reverse=True)[keep:]:
        if stamp > cutoff:
            continue
        with contextlib.suppress(OSError):
            if folder.resolve() != root.resolve() / folder.name:
                continue
            if {p.name for p in folder.iterdir()} != {"view.json.gz", "target.vgm"}:
                continue
            (folder / "view.json.gz").unlink()
            (folder / "target.vgm").unlink()
            folder.rmdir()


def build(sid, state):
    """Compile a snapshot. The cache is content addressed. No user paths accepted."""
    state = song_bank.expand(state)
    if "names" in state:
        state = {k:v for k,v in state.items() if k != "names"}
    key, ref = basis(sid)
    engine = [(BIN / tool).stat().st_mtime_ns for tool in ("studio.exe","vgm2json.exe")]
    uid = digest(pack([source_id(sid), digest(ref.read_bytes()), engine, state]))[:20]
    base = CACHE / sid / uid
    with LOCK[sid]:
        if not (base / "view.json.gz").exists():
            base.mkdir(parents=True, exist_ok=True)
            with tempfile.TemporaryDirectory(dir=base) as tmp:
                d = Path(tmp)
                (d / "src.json").write_bytes(gzip.decompress(source_zip(sid).read_bytes()))
                config = {**state, key: str(ref), "holdArp": sid not in LEGACY_ARP_PROJECTS}
                (d / "config.json").write_bytes(pack(config))
                cli("project", d / "src.json", d / "config.json", d)
                view = json.loads((d / "view.json").read_bytes())
                check(len(view["channels"]) == 9, "Missing target channel")
                # The compiler takes sounding MIDI keys. The roll uses the
                # imported KC/KF scale, which can differ for FM carriers.
                offsets = {n["id"]: n["registerOffset"] for n in state["added"] if "registerOffset" in n}
                for lane in view["channels"]:
                    for note in lane["notes"]:
                        if note["index"] in offsets:
                            offset = integer(offsets[note["index"]], -96, 96)
                            note["registerOffset"] = offset
                            note["midi"] = integer(note["midi"] - offset, 0, 127)
                (d / "target.vgm").replace(base / "target.vgm")
                save_gz(base / "view.json.gz", view)
            trim_builds(sid)
    return base


@lru_cache(maxsize=5)
def view_for(base):
    return read_gz(base / "view.json.gz")


def status(sid, h):
    return dict(**metadata(sid), revision=h["revision"], label=display_label(h["items"][h["cursor"]]["label"]),
                undo=h["cursor"] > 0, redo=bool(redo_versions(h)),
                engine="Furnace" if HOST.exists() else "libvgm", proposal=h.get("proposal", {}).get("label"))


@lru_cache(maxsize=5)
def _analysis(path, modified):
    doc = read_gz(path)
    return dict(detect_tempo(doc), timeBase=doc["timeBase"]), expression.analyze(doc)


def analysis(sid):
    path = source_zip(sid)
    return _analysis(path, path.stat().st_mtime_ns)


def snapshot(sid, h, version=None):
    info, s = select_version(sid, h, version)
    base = build(sid, s)
    timing, groups = analysis(sid)
    view = expression.musical_view(view_for(base), groups)
    # Pre-roll is a slot setting, independent of the macros stored in a FUI.
    # Return it to the editor so undoing a library load restores the old timing.
    primed = {k for k, row in song_bank.expand(s)["voices"].items() if row.get("primeSilentTick")}
    if primed:
        view = dict(view, voices={k: dict(row, primeSilentTick=True) if k in primed else row
                                  for k, row in view["voices"].items()})
    if s.get("names"):
        voices = view["voices"].copy()
        for slot, fields in s["names"].items():
            row = voices[slot] = voices[slot].copy()
            for side, name in fields.items():
                row[side] = dict(row[side], name=name)
        view = dict(view, voices=voices)
    view = song_bank.describe(s, view)
    view["followSlots"] = [slot for slot,row in s["voices"].items() if row.get("holdSharedPatch")]
    details = status(sid, h)
    if info["comparison"]:
        details.update(undo=False, redo=False, proposal=None,
                       label=next(v["label"] for v in info["versions"] if v["number"]==version))
    return dict(**details, **info, view=view, timing=timing, tempo=s["tempo"], gain=s["channelGain"],
                instrumentGain=s.get("instrumentGain", {}),
                fm9Layers=s.get("fm9Layers", {}),
                uid=base.name, sourceBytes=SONGS[sid].stat().st_size,
                compressedBytes=source_zip(sid).stat().st_size,
                editBytes=history_file(sid).stat().st_size if history_file(sid).exists() else 0)


def note_table(view):
    return {f"{i}:{n['index']}": n for i, c in enumerate(view["channels"], 1) for n in c["notes"]}


def validate_voice(v, type_id):
    check(v["type"] == type_id and isinstance(v["name"], str) and len(v["name"]) <= 300, "Invalid patch type or name")
    check(len(v["op"]) == 4 and len(v["macros"]) == 22 and len(v["opMacros"]) == 4, "Invalid patch structure")
    integer(v["opllPreset"], 0, 16)
    for group in [v["macros"], *v["opMacros"]]:
        check(len(group) in (20, 22))
        for m in group:
            check(len(m["val"]) <= 255, "Macro limit 255 steps")
            for p in m["val"]:
                integer(p, -2147483648, 2147483647)
            integer(m["type"], 0, 2)
            for k in ("speed", "delay", "loop", "rel"):
                integer(m[k], 0, 255)
    return v


def edit_note(s, table, key, patch, total):
    check(key in table, "Note not found. Refresh the song.")
    n = table[key]
    check("link" not in n, "FM9 is linked. Edit the source note.")
    check(patch and patch.keys() <= {"start", "end", "transpose", "volume", "deleted", "channel"})
    if "channel" in patch:
        integer(patch["channel"], 1, 9)
    if "volume" in patch:
        integer(patch["volume"], 0, 15)
    if "transpose" in patch:
        integer(patch["transpose"], -72, 72)
    if "deleted" in patch:
        check(patch["deleted"] is True)
    if "start" in patch or "end" in patch:
        a = integer(patch.get("start", n["baseStart"]), 0, total)
        integer(patch.get("end", n["baseEnd"]), a + 1, total)
    if "sourceChannel" in n:
        key = f"{n['sourceChannel']}:{n['sourceIndex']}"
        s["notes"].setdefault(key, {}).update(patch)
    elif isinstance(n["index"], str):
        item = next(i for i in s["added"] if i["id"] == n["index"])
        if patch.get("deleted"):
            s["added"].remove(item)
        else:
            changes = dict(patch)
            if "transpose" in changes:
                changes["midi"] = integer(item["midi"] + changes.pop("transpose"), 0, 127)
                integer(changes["midi"] - item.get("registerOffset", 0), 0, 127)
            item.update(changes)
    else:
        s["notes"].setdefault(key, {}).update(patch)


def edit_group(s, table, notes, key, patch, total):
    check(key in notes, "Note was merged or removed. Refresh and select its main note.")
    n = notes[key]
    if "parts" not in n:
        return edit_note(s, table, key, patch, total)
    ch = key.split(":")[0]
    length = n["baseEnd"] - n["baseStart"]
    # A held note can use the volume writes of its legato continuations.
    # Store ordinary block edits so existing project readers render the fade.
    curve = {}
    if "volumeCurve" in patch:
        points = patch["volumeCurve"]
        check(len(patch) == 1 and isinstance(points, list) and 0 < len(points) <= len(n["parts"]),
              "Provide a separate volume curve for this note.")
        last = -1
        for point in points:
            check(isinstance(point, list) and len(point) == 2)
            at = integer(point[0], last+1, length-1)
            check(last >= 0 or at == 0, "Start the volume curve at zero.")
            curve[at] = integer(point[1], 0, 15)
            last = at
    move = "start" in patch or "end" in patch
    if move:
        start = integer(patch.get("start", n["baseStart"]), 0, total)
        end = integer(patch.get("end", start+length), start+len(n["parts"]), total)
        check(length > 0, "Cannot scale a zero-length note")
        cursor = start
    for j, index in enumerate(n["parts"]):
        block = f"{ch}:{index}"
        change = dict(patch)
        if "volumeCurve" in patch:
            offset = table[block]["baseStart"] - n["baseStart"]
            if offset in curve:
                level = curve.pop(offset)
            change = {"volume": level}
        elif "volume" in patch and n.get("volumeCurve"):
            # An overall level edit should preserve the decay.
            delta = integer(patch["volume"], 0, 15) - n["volume"]
            change["volume"] = max(0, min(15, table[block]["volume"] + delta))
        if move:
            # Transform shared boundaries only once. Retain at least one
            # sample per source block even when shortening a dense envelope.
            pos = 1 if j == len(n["parts"])-1 else (table[block]["baseEnd"]-n["baseStart"])/length
            boundary = min(end-len(n["parts"])+j+1, max(cursor+1, start+round(pos*(end-start))))
            change.update(start=cursor, end=boundary)
            cursor = boundary
        edit_note(s, table, block, change, total)
    check(not curve, "Place volume changes on existing note block boundaries.")


def apply(sid, old, ops):
    check(type(ops) is list and 1 <= len(ops) <= 5000)
    # Continuous instrument edits need no copies of other instruments, notes
    # or mixer settings. A general batch may mutate any of those collections.
    voice_only = all(op["op"] in ("rename", "voice") for op in ops)
    if voice_only:
        s = dict(old, voices={k:row.copy() for k,row in old["voices"].items()})
        if "instrumentBank" in old:
            s["instrumentBank"] = {k:item.copy() for k,item in old["instrumentBank"].items()}
        if "names" in old:
            s["names"] = copy.deepcopy(old["names"])
    else:
        s = copy.deepcopy(old)
    original_voices = song_bank.expand(old)["voices"]
    if all(op["op"] == "rename" and op["side"] in original_voices.get(op["slot"], {}) for op in ops):
        view = {"voices": original_voices}
    else:
        view = view_for(build(sid, old))
    table = {} if voice_only else note_table(view)
    notes = None
    check_boundaries = False
    # Old bookmarks and AI selections can point to a continuation block.
    # Resolve these to the same musical note as clicking its envelope.
    parents = {}
    total = None if voice_only else view_for(build(sid, initial()))["timeBase"]["totalSamples"]
    for op in ops:
        kind = op["op"]
        if kind in ("note", "quantize") and notes is None:
            notes = note_table(expression.musical_view(view, analysis(sid)[1]))
            parents = {f"{key.split(':')[0]}:{index}": key
                       for key, n in notes.items() for index in n.get("parts", [])}
        if kind == "tempo":
            ratio = op["ratio"]
            check(type(ratio) in (int, float) and 0.25 <= ratio <= 4, "Tempo must be 0.25 ~ 4 × original speed")
            s["tempo"] = ratio
        elif kind == "gain":
            s["channelGain"][integer(op["channel"], 1, 9)-1] = integer(op["steps"], -15, 15)
        elif kind == "fm9Layer":
            slot = op["slot"]
            check(isinstance(slot, str) and slot in view["voices"] and slot != "ch9ins1"
                  and "ch9ins1" in view["voices"], "Missing layer source or FM9 patch")
            layers = s.setdefault("fm9Layers", {})
            if op.get("remove") is True:
                layers.pop(slot, None)
                if not layers:
                    del s["fm9Layers"]
            else:
                layers[slot] = dict(midi=integer(op["midi"], 0, 127),
                                    volume=integer(op["volume"], 0, 15),
                                    ticks=integer(op["ticks"], 1, 255))
        elif kind == "customPriority":
            order = op["channels"]
            check(isinstance(order, list) and len(order) == 9 and
                  sorted(integer(ch, 1, 9) for ch in order) == list(range(1, 10)), "Invalid priority order")
            s["customPriority"] = order.copy()
        elif kind == "channelFollow":
            channel = integer(op["channel"], 1, 9)
            check(type(op["enabled"]) is bool, "Expected a follow flag")
            slots = [k for k in view["voices"] if k.startswith(f"ch{channel}ins")]
            check(slots, "No instruments on this channel")
            s.setdefault("customPriority", list(range(1, 10)))
            for slot in slots:
                s["voices"].setdefault(slot, {})["holdSharedPatch"] = op["enabled"]
        elif kind == "instrumentGain":
            slot = op["slot"]
            check(isinstance(slot, str) and slot in view["voices"], "Missing patch")
            steps = integer(op["steps"], -15, 15)
            # Keep zero trims implicit so older projects keep their original digest.
            gains = s.setdefault("instrumentGain", {})
            if steps:
                gains[slot] = steps
            else:
                gains.pop(slot, None)
                if not gains:
                    del s["instrumentGain"]
        elif kind == "assignInstrument":
            slot = op["slot"]
            check(isinstance(slot, str) and slot in view["voices"], "Missing instrument slot")
            song_bank.initialize(s, view["voices"])
            song_bank.assign(s, slot, op["instrumentId"])
            s.setdefault("customPriority", list(range(1, 10)))
        elif kind == "rename":
            slot, side, name = op["slot"], op["side"], op["name"]
            check(side in ("source", "target") and side in view["voices"].get(slot, {}), "Missing patch")
            check(isinstance(name, str) and 0 < len(name) <= 300, "Invalid instrument name")
            ident = s["voices"].get(slot, {}).get("instrumentId")
            if side == "target" and ident:
                bank = s["instrumentBank"]
                item = bank[ident]
                label = song_bank.split_name(name)[0]
                suffix = song_bank.split_name(item["target"]["name"])[1]
                item["alias"] = song_bank.unique(bank, label + suffix, ident)
            else:
                s.setdefault("names", {}).setdefault(slot, {})[side] = name
        elif kind == "voice":
            slot = op["slot"]
            template = view["voices"].get(slot)
            if "variantOf" in op:
                parent = op["variantOf"]
                indices = op.get("noteIndices")
                check(template is None and re.fullmatch(r"ch[1-8]ins[1-9][0-9]*", slot)
                      and parent in view["voices"] and slot[:6] == parent[:6]
                      and "variantOf" not in s["voices"].get(parent, {})
                      and isinstance(indices, list) and indices and "target" in op
                      and "source" not in op, "Invalid target instrument variant")
                template = view["voices"][parent]
                # Keep the cached original view immutable during a batch.
                view = dict(view, voices={**view["voices"], slot: template})
                s["voices"][slot] = dict(variantOf=parent, noteIndices=sorted(
                    integer(i, 0, 2**31-1) for i in indices))
                # A copied one-step arpeggio must keep its parent's behavior
                # even when the song defaults to the legacy macro mode.
                if "holdArp" in s["voices"].get(parent, {}):
                    s["voices"][slot]["holdArp"] = s["voices"][parent]["holdArp"]
            ident = s["voices"].get(slot, {}).get("instrumentId")
            for option in ("primeSilentTick", "holdSharedPatch", "extendOpenGate"):
                if option in op:
                    check(type(op[option]) is bool and "target" in op)
                    if ident and option == "primeSilentTick":
                        s["instrumentBank"][ident][option] = op[option]
                    else:
                        s["voices"].setdefault(slot, {})[option] = op[option]
                    if option == "holdSharedPatch" and op[option]:
                        s.setdefault("customPriority", list(range(1, 10)))
            # Songs imported without a linked instrument have no FM9 slot yet.
            # Use the triggering OPLL voice as a complete starting point.
            if template is None and slot == "ch9ins1":
                target = op.get("target")
                check(isinstance(target, dict) and "source" not in op, "FM9 requires a target patch")
                link = re.search(r"(?:^|-)link:(ch[1-8]ins[0-9]+)(?:-|$)", str(target.get("name", "")))
                check(link and link[1] in view["voices"], "FM9 needs a link to an existing source patch")
                template = {"target": view["voices"][link[1]]["target"]}
            check(template is not None, "Missing patch")
            for field, type_id in (("source", 33), ("target", 13)):
                if field not in op:
                    continue
                check(field in template, "Missing patch on this chip")
                shared = field == "target" and ident
                original = (s["instrumentBank"][ident]["target"] if shared else
                            s["voices"].get(slot, {}).get(field) or template[field])
                # Top-level fields, individual operators and individual macros support sparse edits.
                v = copy.deepcopy(original)
                for k, val in op[field].items():
                    check(k in v)
                    if k in ("op", "macros") and isinstance(val, dict):
                        for idx, fields in val.items():
                            v[k][integer(int(idx), 0, len(v[k])-1)].update(fields)
                    else:
                        v[k] = val
                validate_voice(v, type_id)
                if "name" in op[field] and field in s.get("names", {}).get(slot, {}):
                    del s["names"][slot][field]
                    if not s["names"][slot]:
                        del s["names"][slot]
                    if not s["names"]:
                        del s["names"]
                if field == "target":
                    check(v["opllPreset"] <= 15, "Drum presets are only supported in instrument files")
                    if op.get("customPriority") == "channel":
                        s.setdefault("customPriority", list(range(1, 10)))
                    if original["macros"][1] != v["macros"][1]:
                        owner = s["instrumentBank"][ident] if shared else s["voices"].setdefault(slot, {})
                        owner["holdArp"] = True
                    if "instrumentBank" in s:
                        if not shared:
                            song_bank.allocate(s, slot, v)
                        else:
                            bank = s["instrumentBank"]
                            if "name" in op[field]:
                                if slot == "ch9ins1" and (link := song_bank.LINK.search(v["name"])):
                                    s["voices"][slot]["layerLink"] = link.group()
                                v["name"] = song_bank.unique(bank, song_bank.LINK.sub("", v["name"]), ident)
                                bank[ident].pop("alias", None)
                            bank[ident]["target"] = v
                        continue
                s["voices"].setdefault(slot, {})[field] = v
        elif kind == "note":
            key = op["key"]
            check_boundaries |= bool({"start", "end", "channel"} & op["set"].keys())
            edit_group(s, table, notes, parents.get(key, key), op["set"], total)
        elif kind == "add":
            check(op["slot"] in view["voices"] and not op["slot"].startswith("ch9"), "Choose a melodic patch")
            a = integer(op["start"], 0, total-1)
            offset = integer(op.get("registerOffset", 0), -96, 96)
            midi = integer(op["midi"], 0, 127)
            item = {"id": "n"+uuid.uuid4().hex[:12], "channel": integer(op["channel"], 1, 9),
                    "midi": integer(midi+offset, 0, 127), "volume": integer(op.get("volume", 13), 0, 15),
                    "slot": op["slot"], "start": a, "end": integer(op["end"], a+1, total)}
            if offset:
                item["registerOffset"] = offset
            s["added"].append(item)
        elif kind == "quantize":
            check_boundaries = True
            step = op["step"]
            check(type(step) in (int, float) and 1 <= step <= RATE*20)
            anchor = integer(op.get("anchor", 0), 0, total)
            strength = float(op.get("strength", 1))
            check(0 < strength <= 1 and len(op["keys"]) <= len(table))
            for key in {parents.get(k, k) for k in op["keys"]}:
                check(key in notes, "Quantization selection changed. Reselect notes.")
                n = notes[key]
                a, b = n["baseStart"], n["baseEnd"]
                if b <= a:
                    continue
                dest = anchor + floor((a-anchor)/step+.5)*step
                new = min(total-(b-a), max(0, floor(a + (dest-a)*strength+.5)))
                if new != a:
                    edit_group(s, table, notes, key, {"start": new, "end": new+b-a}, total)
        elif kind == "candidate":
            c = read_gz(candidate_file(sid))
            check(c["source"] == source_id(sid))
            for slot, data in c["voices"].items():
                if slot not in s["voices"]:
                    s["voices"][slot] = data
            s["channelGain"] = c["channelGain"]
        elif kind == "reset":
            s = initial()
        else:
            raise ValueError("Unsupported operation " + str(kind))
    if check_boundaries and parents:
        # The underlying monophonic compiler clips at the next raw block.
        # Never let an overlapping edit insert a new attack inside an envelope.
        result = view_for(build(sid, s))
        projected = note_table(expression.musical_view(result, analysis(sid)[1]))
        def source_parts(key, note, raw):
            ch = key.split(':')[0]
            for index in note["parts"]:
                part = raw[f"{ch}:{index}"]
                yield f"{part.get('sourceChannel', ch)}:{part.get('sourceIndex', index)}"

        after = note_table(result)
        groups = {tuple(source_parts(k, n, after)) for k, n in projected.items() if "parts" in n}
        for key, n in notes.items():
            if "parts" in n:
                original = tuple(source_parts(key, n, table))
                check(s["notes"].get(original[0], {}).get("deleted") or original in groups,
                      "Overlap would truncate the pitch curve. Shorten or move the note.")
    return s


class Conflict(Exception):
    pass


def action(sid, req):
    with LOCK[sid]:
        migrate_history(sid)
        h = read_history(sid).copy()
        if req["revision"] != h["revision"]:
            raise Conflict("Revision changed. Refresh first.")
        mode = req.get("mode", "commit")
        selected, base = select_version(sid, h, req.get("version"))
        check(not selected["archive"], "This archive contains audio only")
        if mode not in ("commit", "propose"):
            check(not selected["comparison"], "Select the working version first")
        if mode in ("undo", "redo"):
            redo = list(redo_versions(h))
            if mode == "undo":
                dest = parent_version(h, h["cursor"])
                redo.append(selected["version"])
            else:
                check(redo, "History limit reached")
                dest = redo.pop()
            positions = {item["version"]:i for i,item in enumerate(h["items"])}
            check(dest in positions, "History limit reached")
            h["cursor"], h["redoVersions"] = positions[dest], redo
        elif mode == "reject":
            h.pop("proposal", None)
        else:
            check(mode in ("commit", "propose", "accept"))
            if mode == "accept":
                item = h["proposal"]
            else:
                info = selected
                if "baseVersion" in req:
                    info, base = select_version(sid, h, integer(req["baseVersion"], 1, 2**31-1))
                    check(not info["archive"], "An audio-only archive cannot be used as an edit base")
                    check(not selected["comparison"] or selected["version"] == info["version"],
                          "Selected version and edit base disagree")
                state = apply(sid, base, req["ops"])
                label = str(req.get("label", req["ops"][0]["op"]))[:128]
                item = {"state": state, "label": label, "baseVersion":info["version"]}
            if mode == "accept" or not all(op["op"] == "rename" for op in req["ops"]):
                build(sid, item["state"])  # validate changes to sound before publishing
            if mode == "propose":
                h["proposal"] = item
            else:
                append_version(sid, h, item)
        if mode != "propose":
            h.pop("proposal", None)
        h["revision"] += 1
        save_history(sid, h)
        result = dict(**status(sid, h), **select_version(sid, h)[0],
                      editBytes=history_file(sid).stat().st_size)
        if mode == "commit" and all(op["op"] == "rename" for op in req["ops"]):
            result["bankNames"] = {i:item.get("alias",item["target"]["name"])
                                   for i,item in state.get("instrumentBank", {}).items()}
        return result


def render(sid, h, mode, mute, version=None):
    check(mode in ("source", "target", "base", "proposal"))
    if mode == "source":
        f = SONGS[sid]
    elif mode == "target":
        f = version_file(sid, h, version)
    else:
        state = {"base": initial(),
                 "proposal": h.get("proposal", {}).get("state")}[mode]
        check(state is not None)
        f = build(sid, state) / "target.vgm"
    integer(mute, 0, 511)
    with tempfile.TemporaryDirectory(dir=CACHE) as t:
        wav = Path(t) / "mix.wav"
        cli("render", f, wav, mute)
        return wav.read_bytes()


def bundle(sid, h, version=None):
    """Self-contained snapshot, including the original VGM and its exact mapping inputs."""
    out = io.BytesIO()
    info, state = select_version(sid, h, version)
    check(not info["archive"], "Audio archive only. Export VGM")
    rows = {row["number"]:row for row in info["versions"]}
    chain = []
    cursor = info["version"]
    while cursor in rows:
        row = rows.pop(cursor)
        chain.append(row)
        cursor = row["baseVersion"]
    k, ref = basis(sid)
    with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as z:
        z.writestr("project.json", pack({"format": SCHEMA, "source": source_id(sid),
                   "song": sid, "title":metadata(sid)["name"][3:],
                   "version":info["version"], "versionChain":chain[::-1],
                   "holdArp":sid not in LEGACY_ARP_PROJECTS,
                   "basis": digest(ref.read_bytes()), "state": state}))
        z.write(SONGS[sid], "source.vgm")
        z.write(ref, "basis"+ref.suffix)
        z.write(build(sid, state) / "target.vgm", "target.vgm")
    return out.getvalue()


def import_music(data, title, archive=False):
    """Validate with libvgm before registering an OPM file. Never unpack archive paths."""
    from logview import unpack
    saved = None
    legacy_render = None
    if archive:
        try:
            with zipfile.ZipFile(io.BytesIO(data)) as z:
                check(z.getinfo("project.json").file_size <= 8*1024*1024)
                check(z.getinfo("source.vgm").file_size <= 32*1024*1024)
                saved = json.loads(z.read("project.json"))
                if ("holdArp" not in saved and "target.vgm" in z.namelist()
                        and z.getinfo("target.vgm").file_size <= 32*1024*1024):
                    legacy_render = z.read("target.vgm")
                data = z.read("source.vgm")
                check(saved["format"] == SCHEMA and digest(data) == saved["source"], "Project source mismatch")
                title = str(saved.get("title", title))
        except zipfile.BadZipFile as e:
            raise ValueError("Invalid project file") from e
    raw = unpack(data, 32*1024*1024)
    sha = digest(raw)
    sid = next((i for i in list(SONGS) if source_id(i) == sha), None)
    if sid is None:
        sid = "u" + sha[:16]
        with tempfile.TemporaryDirectory(dir=CACHE) as tmp:
            f = Path(tmp)/"source.vgm"
            f.write_bytes(raw)
            run(BIN / "vgm2json.exe", f, "-o", f.with_suffix(".json"), "--no-raw", "--compact")
            doc = json.loads(f.with_suffix(".json").read_bytes())
            check(len(doc["chips"]) == 1 and doc["chips"][0]["type"] == "YM2151"
                  and len(doc["channels"]) == 8 and any(c["notes"] for c in doc["channels"]),
                  "Note conversion requires a single YM2151. Use the Event Editor instead.")
            check(0 < doc["timeBase"]["totalSamples"] <= 15*60*RATE)
            (Path(tmp)/"cfg.json").write_bytes(pack({"libraryPath": str(LIB)}))
            cli("project", f.with_suffix(".json"), Path(tmp)/"cfg.json", tmp)
            atomic(SAVE/sid/"title.txt", title[:140].encode("utf8"))
            atomic(SAVE/sid/"source.vgm", raw)
            LOCK.setdefault(sid, threading.RLock())
            SONGS[sid] = SAVE/sid/"source.vgm"
    if saved:
        with LOCK[sid]:
            check(matches_basis(basis(sid)[1], saved["basis"]), "Instrument library mismatch. Current project retained.")
            state = saved["state"]
            check(state.keys() - {"instrumentGain", "fm9Layers", "names", "customPriority", "instrumentBank"} == initial().keys() and 0.25 <= state["tempo"] <= 4)
            # A portable snapshot may receive a new song ID. Pin the previous
            # default on its voices without overriding later per-voice edits.
            origin = saved.get("song", sid)
            check(isinstance(origin, str))
            hold = saved.get("holdArp", origin not in LEGACY_ARP_PROJECTS)
            check(type(hold) is bool and isinstance(state["voices"], dict))
            if "instrumentBank" in state:
                bank = state["instrumentBank"]
                check(isinstance(bank, dict) and 0 < len(bank) <= 8192, "Invalid song bank")
                for ident, item in bank.items():
                    check(re.fullmatch(r"[1-9][0-9]{0,7}", ident) and isinstance(item, dict)
                          and set(item) <= {"target","holdArp","primeSilentTick","alias"})
                    validate_voice(item["target"], 13)
                    check(item["target"]["opllPreset"] <= 15 and not song_bank.LINK.search(item["target"]["name"]))
                    check(isinstance(item.get("alias",""), str) and len(item.get("alias","")) <= 300)
                    check(all(type(item.get(k, False)) is bool for k in ("holdArp","primeSilentTick")))
                for slot,row in state["voices"].items():
                    check(isinstance(row, dict) and isinstance(row.get("instrumentId"), str)
                          and row["instrumentId"] in bank and "target" not in row)
                    check("layerLink" not in row or (slot == "ch9ins1" and song_bank.LINK.fullmatch(row["layerLink"])))
            if hold != (sid not in LEGACY_ARP_PROJECTS):
                for voice in state.get("instrumentBank", state["voices"]).values():
                    check(isinstance(voice, dict))
                    voice.setdefault("holdArp", hold)
            if "customPriority" in state:
                order = state["customPriority"]
                check(isinstance(order, list) and len(order) == 9 and
                      sorted(integer(ch, 1, 9) for ch in order) == list(range(1, 10)), "Invalid priority order")
            check(type(state.get("fm9Layers", {})) is dict)
            check(type(state.get("instrumentGain", {})) is dict)
            for steps in state.get("instrumentGain", {}).values():
                integer(steps, -15, 15)
            check(type(state["channelGain"]) is list and len(state["channelGain"]) == 9)
            compiled = build(sid, state)
            # Some early snapshots predate the held-arpeggio default. Trust
            # the alternate behavior only on an exact register-log match.
            if legacy_render and hold and (compiled / "target.vgm").read_bytes() != legacy_render:
                trial = copy.deepcopy(state)
                for voice in trial.get("instrumentBank", trial["voices"]).values():
                    voice.setdefault("holdArp", False)
                if trial != state:
                    alternate = build(sid, trial)
                    if (alternate / "target.vgm").read_bytes() == legacy_render:
                        state, compiled = trial, alternate
            voices = view_for(compiled)["voices"]
            check(isinstance(state.get("names", {}), dict))
            for slot, fields in state.get("names", {}).items():
                check(slot in voices and isinstance(fields, dict))
                for side, name in fields.items():
                    check(side in ("source", "target") and side in voices[slot])
                    check(isinstance(name, str) and 0 < len(name) <= 300)
            migrate_history(sid)
            h = read_history(sid).copy()
            append_version(sid, h, {"label":"Restore project snapshot","state":state})
            h["revision"] += 1
            h.pop("proposal", None)
            save_history(sid, h)
    return metadata(sid)
