"""Native Furnace composition API. No file paths are accepted over HTTP."""
import base64
import json
import subprocess
import tempfile
import threading
from pathlib import Path

from project import (CACHE, SAVE, HOST, ROOT, ENV, check, integer, digest, run, pack, cli,
                     validate_voice, read_gz, save_gz, atomic, Conflict)

BASE = CACHE / "composer"
DRAFT = SAVE / "composition.json.gz"
LOCK = threading.RLock()


def systems():
    with LOCK:
        meta = BASE / "systems.json"
        if not meta.exists() or meta.stat().st_mtime_ns < HOST.stat().st_mtime_ns:
            run(HOST, "systems", meta)
        return json.loads(meta.read_bytes())


def channels(ids):
    by_id = {s["id"]: s for s in systems()["systems"]}
    check(1 <= len(ids) <= 16 and all(i in by_id for i in ids), "Unsupported chip configuration")
    c = [(i, j) for i in ids for j in range(len(by_id[i]["channels"]))]
    check(len(c) <= 128, "Maximum 128 channels")
    return c


def voice_file(d, k, voice):
    validate_voice(voice, voice["type"])
    (d / "voice.json").write_bytes(pack(voice))
    name = d / f"{k}.fui"
    cli("encode", d / "voice.json", name)
    return name


def compile_music(obj):
    """Build native exports together so audio, VGM and .fur refer to the same revision."""
    key = digest(pack([obj, HOST.stat().st_mtime_ns]))[:24]
    folder = BASE / key
    if (folder / "info.json").exists():
        return json.loads((folder / "info.json").read_bytes())
    chs = channels(obj["systems"])
    with tempfile.TemporaryDirectory(dir=BASE) as tmp:
        d = Path(tmp).relative_to(ROOT)
        config = {k: obj[k] for k in ("systems", "bpm", "length", "stepsPerBeat", "name", "loop") if k in obj}
        config.update(instruments=[], samples=[], notes=[])
        if obj.get("waveHeight"):
            config["waveHeight"] = integer(obj["waveHeight"], 2, 256)
        for wave in obj.get("waves", []):
            check(1 <= len(wave) <= 256)
            config.setdefault("waves", []).append([integer(v, 0, 255) for v in wave])
        if obj.get("sample"):
            config["sampleFormat"] = integer(obj.get("sampleFormat", -1), -1, 16)
            sample = base64.b64decode(obj["sample"], validate=True)
            check(sample[:4] == b"RIFF" and sample[8:12] == b"WAVE" and len(sample) <= 8*1024*1024, "Expected WAV up to 8 MB")
            (d / "sample.wav").write_bytes(sample)
            config["samples"].append(str(d / "sample.wav"))
        mapping = {}
        for key_ch, voice in obj.get("voices", {}).items():
            ch = integer(int(key_ch), 0, len(chs)-1)
            mapping[ch] = len(mapping)
            config["instruments"].append(str(voice_file(d, ch, voice)))
        for n in obj["notes"]:
            ch = integer(n["channel"], 0, len(chs)-1)
            if ch in obj.get("mute", []):
                continue
            config["notes"].append(dict(n, instrument=mapping.get(ch, -1)))
        check(config["notes"], "Add a note to an unmuted channel first")
        (d/"song.json").write_bytes(pack(config))
        p = subprocess.run([HOST, "project", d/"song.json", d/"out.wav", d/"out.vgm", d/"out.fur"],
                           cwd=ROOT, env=ENV, capture_output=True, timeout=90,
                           creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
        check(p.returncode == 0, p.stderr.decode("utf8", "replace")[-500:] or "Furnace Render failed")
        info = dict(json.loads(p.stdout.splitlines()[-1]), key=key)
        folder.mkdir(parents=True, exist_ok=True)
        for ext in ("wav", "vgm", "fur"):
            (d/f"out.{ext}").replace(folder/f"out.{ext}")
        atomic(folder / "info.json", pack(info))
        return info


def draft():
    return read_gz(DRAFT) if DRAFT.exists() else {"revision": 0, "project": None}


def request(action, query, body):
    BASE.mkdir(parents=True, exist_ok=True)
    check(HOST.is_file(), "Build the Furnace native engine first")
    if action == "systems":
        return systems(), "application/json"
    if action == "draft":
        with LOCK:
            item = draft()
            if body:
                data = json.loads(body)
                if data["revision"] != item["revision"]:
                    raise Conflict("Composition changed. Reload first.")
                song = data["project"]
                channels(song["systems"])
                integer(song["length"], 1, 256)
                check(type(song["notes"]) is list and type(song.get("voices", {})) is dict)
                item = dict(project=song, revision=item["revision"]+1)
                save_gz(DRAFT, item)
                return {"revision":item["revision"]}, "application/json"
            if "revision" in query:
                return {"revision":item["revision"]}, "application/json"
            return item, "application/json"
    if action in ("default", "audition"):
        obj = json.loads(body)
        sys, ch = obj["system"], obj["channel"]
        integer(ch, 0, len(channels([sys]))-1)
        with tempfile.TemporaryDirectory(dir=BASE) as tmp:
            d = Path(tmp).relative_to(ROOT)
            if action == "default":
                run(HOST, "default", sys, ch, d/"default.fui")
                cli("decode", d/"default.fui", d/"voice.json")
                return (d/"voice.json").read_bytes(), "application/json"
            f = voice_file(d, ch, obj["voice"])
            run(HOST, f, d/"note.wav", integer(obj["midi"], 0, 127), 700, 60, sys, ch)
            return (d/"note.wav").read_bytes(), "audio/wav"
    if action == "build":
        return compile_music(json.loads(body)), "application/json"
    if action == "out":
        key = query["key"]
        check(len(key) == 24 and all(x in "0123456789abcdef" for x in key))
        ext = query["ext"]
        check(ext in ("wav", "vgm", "fur"))
        return (BASE/key/f"out.{ext}").read_bytes(), ("audio/wav" if ext == "wav" else "application/octet-stream")
    raise ValueError("Unknown composition operation")
