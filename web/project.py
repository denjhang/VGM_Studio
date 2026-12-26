"""Local VGM Studio projects. Source bytes are immutable. All edits are sample based."""
from __future__ import annotations

import copy
import gzip
import hashlib
import json
import io
import os
import re
import subprocess
import tempfile
import threading
import uuid
import zipfile
from functools import lru_cache
from math import floor
from pathlib import Path

import expression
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
ENV = dict(os.environ, PATH=r"D:\msys64\mingw64\bin" + os.pathsep + os.environ["PATH"])
HOST = ROOT / "furnace-host/build/furnace-preview.exe"
SCHEMA = "vgm-studio/project-1"


def check(ok, msg="参数不合法"):
    if not ok:
        raise ValueError(msg)


def integer(x, low, high):
    check(type(x) is int and low <= x <= high, f"参数应为 {low} ~ {high} 的整数")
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
                         or f"引擎返回 {p.returncode}")


def cli(*args):
    run(BIN / "studio.exe", *args)


def metadata(sid):
    title = SONGS[sid].stem
    if sid.startswith("u"):
        title = "＋  " + (SAVE / sid / "title.txt").read_text(encoding="utf8")
    return {"id": sid, "name": title, "album": "本地导入" if sid.startswith("u") else "Spindizzy II",
            "reference": {"31": "v18", "33": "v11"}.get(sid),
            "saved": history_file(sid).exists(), "candidate": candidate_file(sid).exists()}


def history_file(sid):
    return SAVE / sid / "edits.json.gz"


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
        h = read_gz(f)
        check(h["format"] == SCHEMA and h["source"] == source_id(sid), "源曲已变化，保留旧工程以便迁移")
        return h
    return {"format": SCHEMA, "source": source_id(sid), "revision": 0, "cursor": 0,
            "items": [{"label": "导入原曲", "state": initial()}]}


def current(h):
    return h["items"][h["cursor"]]["state"]


def build(sid, state):
    """Compile a snapshot. The cache is content addressed. No user paths accepted."""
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
                config = {**state, key: str(ref)}
                (d / "config.json").write_bytes(pack(config))
                cli("project", d / "src.json", d / "config.json", d)
                view = json.loads((d / "view.json").read_bytes())
                check(len(view["channels"]) == 9, "工程缺少目标通道")
                (d / "target.vgm").replace(base / "target.vgm")
                save_gz(base / "view.json.gz", view)
    return base


@lru_cache(maxsize=5)
def view_for(base):
    return read_gz(base / "view.json.gz")


def status(sid, h):
    return dict(**metadata(sid), revision=h["revision"], label=h["items"][h["cursor"]]["label"],
                undo=h["cursor"] > 0, redo=h["cursor"] + 1 < len(h["items"]),
                engine="Furnace" if HOST.exists() else "libvgm", proposal=h.get("proposal", {}).get("label"))


@lru_cache(maxsize=5)
def _analysis(path, modified):
    doc = read_gz(path)
    return dict(detect_tempo(doc), timeBase=doc["timeBase"]), expression.analyze(doc)


def analysis(sid):
    path = source_zip(sid)
    return _analysis(path, path.stat().st_mtime_ns)


def snapshot(sid, h):
    s = current(h)
    base = build(sid, s)
    timing, groups = analysis(sid)
    view = expression.musical_view(view_for(base), groups)
    return dict(**status(sid, h), view=view, timing=timing, tempo=s["tempo"], gain=s["channelGain"],
                uid=base.name, sourceBytes=SONGS[sid].stat().st_size,
                compressedBytes=source_zip(sid).stat().st_size,
                editBytes=history_file(sid).stat().st_size if history_file(sid).exists() else 0)


def note_table(view):
    return {f"{i}:{n['index']}": n for i, c in enumerate(view["channels"], 1) for n in c["notes"]}


def validate_voice(v, type_id):
    check(v["type"] == type_id and isinstance(v["name"], str) and len(v["name"]) <= 300, "音色类型或名称错误")
    check(len(v["op"]) == 4 and len(v["macros"]) == 22 and len(v["opMacros"]) == 4, "音色结构错误")
    integer(v["opllPreset"], 0, 16)
    for group in [v["macros"], *v["opMacros"]]:
        check(len(group) in (20, 22))
        for m in group:
            check(len(m["val"]) <= 255, "宏最多 255 步")
            for p in m["val"]:
                integer(p, -2147483648, 2147483647)
            integer(m["type"], 0, 2)
            for k in ("speed", "delay", "loop", "rel"):
                integer(m[k], 0, 255)
    return v


def edit_note(s, table, key, patch, total):
    check(key in table, "未找到该音符，请刷新")
    check(1 <= int(key.split(":")[0]) <= 8, "FM9 由联动音色驱动，请编辑对应源音符")
    n = table[key]
    check(patch and patch.keys() <= {"start", "end", "transpose", "volume", "deleted"})
    if "volume" in patch:
        integer(patch["volume"], 0, 15)
    if "transpose" in patch:
        integer(patch["transpose"], -72, 72)
    if "deleted" in patch:
        check(patch["deleted"] is True)
    if "start" in patch or "end" in patch:
        a = integer(patch.get("start", n["baseStart"]), 0, total)
        integer(patch.get("end", n["baseEnd"]), a + 1, total)
    if isinstance(n["index"], str):
        item = next(i for i in s["added"] if i["id"] == n["index"])
        if patch.get("deleted"):
            s["added"].remove(item)
        else:
            changes = dict(patch)
            if "transpose" in changes:
                changes["midi"] = integer(item["midi"] + changes.pop("transpose"), 0, 127)
            item.update(changes)
    else:
        s["notes"].setdefault(key, {}).update(patch)


def edit_group(s, table, notes, key, patch, total):
    check(key in notes, "音符已合并或移除，请刷新后选择主音符")
    n = notes[key]
    if "parts" not in n:
        return edit_note(s, table, key, patch, total)
    ch = key.split(":")[0]
    length = n["baseEnd"] - n["baseStart"]
    move = "start" in patch or "end" in patch
    if move:
        start = integer(patch.get("start", n["baseStart"]), 0, total)
        end = integer(patch.get("end", start+length), start+len(n["parts"]), total)
        check(length > 0, "无法缩放零时长音符")
        cursor = start
    for j, index in enumerate(n["parts"]):
        block = f"{ch}:{index}"
        change = dict(patch)
        if move:
            # Transform shared boundaries only once. Retain at least one
            # sample per source block even when shortening a dense envelope.
            pos = 1 if j == len(n["parts"])-1 else (table[block]["baseEnd"]-n["baseStart"])/length
            boundary = min(end-len(n["parts"])+j+1, max(cursor+1, start+round(pos*(end-start))))
            change.update(start=cursor, end=boundary)
            cursor = boundary
        edit_note(s, table, block, change, total)


def apply(sid, old, ops):
    check(type(ops) is list and 1 <= len(ops) <= 5000)
    s = copy.deepcopy(old)
    view = view_for(build(sid, old))
    table = note_table(view)
    notes = None
    check_boundaries = False
    # Old bookmarks and AI selections can point to a continuation block.
    # Resolve these to the same musical note as clicking its envelope.
    parents = {}
    total = view_for(build(sid, initial()))["timeBase"]["totalSamples"]
    for op in ops:
        kind = op["op"]
        if kind in ("note", "quantize") and notes is None:
            notes = note_table(expression.musical_view(view, analysis(sid)[1]))
            parents = {f"{key.split(':')[0]}:{index}": key
                       for key, n in notes.items() for index in n.get("parts", [])}
        if kind == "tempo":
            ratio = op["ratio"]
            check(type(ratio) in (int, float) and 0.25 <= ratio <= 4, "速度必须为原速的 0.25 ~ 4 倍")
            s["tempo"] = ratio
        elif kind == "gain":
            s["channelGain"][integer(op["channel"], 1, 9)-1] = integer(op["steps"], -15, 15)
        elif kind == "voice":
            slot = op["slot"]
            check(slot in view["voices"], "音色不存在")
            for field, type_id in (("source", 33), ("target", 13)):
                if field not in op:
                    continue
                original = s["voices"].get(slot, {}).get(field) or view["voices"][slot][field]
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
                if field == "target":
                    check(v["opllPreset"] <= 15, "鼓组预设仅可在音色文件中使用")
                s["voices"].setdefault(slot, {})[field] = v
        elif kind == "note":
            key = op["key"]
            check_boundaries |= bool({"start", "end"} & op["set"].keys())
            edit_group(s, table, notes, parents.get(key, key), op["set"], total)
        elif kind == "add":
            check(op["slot"] in view["voices"] and not op["slot"].startswith("ch9"), "请选择普通音色")
            a = integer(op["start"], 0, total-1)
            s["added"].append({"id": "n"+uuid.uuid4().hex[:12], "channel": integer(op["channel"], 1, 8),
                "midi": integer(op["midi"], 0, 127), "volume": integer(op.get("volume", 13), 0, 15),
                "slot": op["slot"], "start": a, "end": integer(op["end"], a+1, total)})
        elif kind == "quantize":
            check_boundaries = True
            step = op["step"]
            check(type(step) in (int, float) and 1 <= step <= RATE*20)
            anchor = integer(op.get("anchor", 0), 0, total)
            strength = float(op.get("strength", 1))
            check(0 < strength <= 1 and len(op["keys"]) <= len(table))
            for key in {parents.get(k, k) for k in op["keys"]}:
                check(key in notes, "量化选区已变化，请重新选择音符")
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
            raise ValueError("不支持的操作 " + str(kind))
    if check_boundaries and parents:
        # The underlying monophonic compiler clips at the next raw block.
        # Never let an overlapping edit insert a new attack inside an envelope.
        result = view_for(build(sid, s))
        projected = note_table(expression.musical_view(result, analysis(sid)[1]))
        for key, n in notes.items():
            if "parts" in n and not s["notes"].get(key, {}).get("deleted"):
                check(projected.get(key, {}).get("parts") == n["parts"],
                      "重叠会截断音高曲线，请缩短音符或调整位置")
    return s


class Conflict(Exception):
    pass


def action(sid, req):
    with LOCK[sid]:
        h = history(sid)
        if req["revision"] != h["revision"]:
            raise Conflict("版本已更新，请刷新后再操作")
        mode = req.get("mode", "commit")
        if mode in ("undo", "redo"):
            pos = h["cursor"] + (1 if mode == "redo" else -1)
            check(0 <= pos < len(h["items"]), "已到历史边界")
            h["cursor"] = pos
        elif mode == "reject":
            h.pop("proposal", None)
        else:
            check(mode in ("commit", "propose", "accept"))
            if mode == "accept":
                item = h["proposal"]
            else:
                state = apply(sid, current(h), req["ops"])
                label = str(req.get("label", req["ops"][0]["op"]))[:128]
                item = {"state": state, "label": label}
            build(sid, item["state"])  # validate and render before making an edit visible
            if mode == "propose":
                h["proposal"] = item
            else:
                h["items"] = (h["items"][:h["cursor"]+1] + [item])[-64:]
                h["cursor"] = len(h["items"])-1
        if mode != "propose":
            h.pop("proposal", None)
        h["revision"] += 1
        save_gz(history_file(sid), h)
        return status(sid, h)


def render(sid, h, mode, mute):
    check(mode in ("source", "target", "base", "proposal"))
    if mode == "source":
        f = SONGS[sid]
    else:
        state = {"base": initial(), "target": current(h),
                 "proposal": h.get("proposal", {}).get("state")}[mode]
        check(state is not None)
        f = build(sid, state) / "target.vgm"
    integer(mute, 0, 511)
    with tempfile.TemporaryDirectory(dir=CACHE) as t:
        wav = Path(t) / "mix.wav"
        cli("render", f, wav, mute)
        return wav.read_bytes()


def bundle(sid, h):
    """Self-contained snapshot, including the original VGM and its exact mapping inputs."""
    out = io.BytesIO()
    k, ref = basis(sid)
    with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as z:
        z.writestr("project.json", pack({"format": SCHEMA, "source": source_id(sid),
                   "song": sid, "title":metadata(sid)["name"][3:],
                   "basis": digest(ref.read_bytes()), "state": current(h)}))
        z.write(SONGS[sid], "source.vgm")
        z.write(ref, "basis"+ref.suffix)
        z.write(build(sid, current(h)) / "target.vgm", "target.vgm")
    return out.getvalue()


def import_music(data, title, archive=False):
    """Validate with libvgm before registering an OPM file. Never unpack archive paths."""
    from logview import unpack
    saved = None
    if archive:
        try:
            with zipfile.ZipFile(io.BytesIO(data)) as z:
                check(z.getinfo("project.json").file_size <= 8*1024*1024)
                check(z.getinfo("source.vgm").file_size <= 32*1024*1024)
                saved = json.loads(z.read("project.json"))
                data = z.read("source.vgm")
                check(saved["format"] == SCHEMA and digest(data) == saved["source"], "工程源文件不一致")
                title = str(saved.get("title", title))
        except zipfile.BadZipFile as e:
            raise ValueError("工程文件损坏") from e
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
                  "逐音符移植需要单颗 YM2151，请改用事件工程")
            check(0 < doc["timeBase"]["totalSamples"] <= 15*60*RATE)
            (Path(tmp)/"cfg.json").write_bytes(pack({"libraryPath": str(LIB)}))
            cli("project", f.with_suffix(".json"), Path(tmp)/"cfg.json", tmp)
            atomic(SAVE/sid/"title.txt", title[:140].encode("utf8"))
            atomic(SAVE/sid/"source.vgm", raw)
            LOCK.setdefault(sid, threading.RLock())
            SONGS[sid] = SAVE/sid/"source.vgm"
    if saved:
        with LOCK[sid]:
            check(saved["basis"] == digest(basis(sid)[1].read_bytes()), "音色库版本不同，未覆盖当前工程")
            state = saved["state"]
            check(state.keys() == initial().keys() and 0.25 <= state["tempo"] <= 4)
            check(type(state["channelGain"]) is list and len(state["channelGain"]) == 9)
            build(sid, state)
            h = history(sid)
            h["items"] = (h["items"][:h["cursor"]+1]+[{"label":"恢复工程快照","state":state}])[-64:]
            h["cursor"] = len(h["items"])-1
            h["revision"] += 1
            h.pop("proposal", None)
            save_gz(history_file(sid), h)
    return metadata(sid)
