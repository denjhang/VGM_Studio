"""Lossless VGM/VGZ import and non-destructive sample clip lists."""
import base64
import gzip
import io
import json
import re
import tempfile
import threading
import wave
from pathlib import Path

from project import BIN, CACHE, ROOT, RATE, atomic, check, cli, digest, integer, pack, run

STORE = CACHE / "logs"
ENGINE = BIN / "logtrace.exe" if (BIN / "logtrace.exe").is_file() else STORE / "logtrace.exe"
FORMAT = "vgm-studio/log-1"
LOCK = threading.Lock()
MAX_SOURCE = 32 * 1024 * 1024
MAX_LENGTH = 15 * 60 * RATE


def ensure_engine():
    if ENGINE.parent == BIN:
        return
    sources = [ROOT / "web/logtrace.cpp", *sorted((ROOT/"refs/libvgm/build/bin").glob("*.a"))]
    if not ENGINE.exists() or any(f.stat().st_mtime > ENGINE.stat().st_mtime for f in sources):
        run("g++.exe", "-std=c++17", "-O2", "-Irefs/libvgm", "web/logtrace.cpp",
            "-Lrefs/libvgm/build/bin", "-lvgm-player", "-lvgm-emu", "-lvgm-utils",
            "-liconv", "-lz", "-o", ENGINE)


def unpack(data, limit):
    if data.startswith(b"\x1f\x8b"):
        try:
            with gzip.GzipFile(fileobj=io.BytesIO(data)) as stream:
                data = stream.read(limit + 1)
        except (EOFError, OSError):
            raise ValueError("Invalid archive")
    check(0 < len(data) <= limit, "Unpacked file is too large")
    return data


def ranges(items, total):
    check(isinstance(items, list) and len(items) <= 256, "Maximum 256 clips")
    result = []
    for pair in items:
        check(isinstance(pair, list) and len(pair) == 2)
        start = integer(pair[0], 0, total-1)
        result.append([start, integer(pair[1], start+1, total)])
    check(sum(b-a for a, b in result) <= MAX_LENGTH, "Arrangement length limit 15 minutes")
    return result


def open_file(query, body):
    name = query.get("name", "untitled.vgm")[:220]
    imported = {}
    is_project = name.lower().endswith(".vgmlog.gz")
    source = body
    if is_project:
        imported = json.loads(unpack(body, 108*1024*1024))
        check(imported.get("format") == FORMAT, "Project type mismatch")
        source = base64.b64decode(imported["original"], validate=True)
        name = str(imported["name"])[:220]
        check(digest(source) == imported["sha256"], "Project source verification failed")
    raw = unpack(source, MAX_SOURCE)
    key = digest(source)
    folder = STORE / key
    with LOCK:
        STORE.mkdir(parents=True, exist_ok=True)
        ensure_engine()
        folder.mkdir(exist_ok=True)
        trace = folder / "trace.json"
        if not trace.is_file() or trace.stat().st_mtime < ENGINE.stat().st_mtime:
            with tempfile.TemporaryDirectory(dir=STORE) as directory:
                tmp = Path(directory).relative_to(ROOT)
                (tmp/"music.vgm").write_bytes(raw)
                run(ENGINE, tmp/"music.vgm", tmp/"trace.json")
                atomic(folder/"original", source)
                atomic(folder/"music.vgm", raw)
                (tmp/"trace.json").replace(trace)
    info = json.loads(trace.read_bytes())
    total = info["total"]
    clips = ranges(imported.get("clips", []), total)
    region = ranges([imported.get("region", [0, total])], total)[0]
    return pack(dict(info, id=key, name=name, clips=clips, region=region)), "application/json"


def request(action, query, body):
    if action == "open":
        return open_file(query, body)
    key = query.get("id", "")
    check(re.fullmatch("[0-9a-f]{64}", key), "Invalid audio source ID")
    folder = STORE / key
    trace = folder/"trace.json"
    check(trace.is_file(), "Reimport the source file")
    if action == "source":
        return (folder/"music.vgm").read_bytes(), "application/octet-stream"
    if action in ("play", "wav"):
        audio = folder/"render.wav"
        with LOCK:
            if not audio.is_file() or audio.stat().st_mtime_ns < trace.stat().st_mtime_ns:
                with tempfile.TemporaryDirectory(dir=STORE) as directory:
                    tmp = Path(directory).relative_to(ROOT)/"mix.wav"
                    cli("render", (folder/"music.vgm").relative_to(ROOT), tmp, 0)
                    tmp.replace(audio)
        if action == "play":
            return audio.read_bytes(), "audio/wav"
    check(action in ("wav", "save"))
    payload = json.loads(body)
    log = json.loads(trace.read_bytes())
    clips = ranges(payload["clips"], log["total"])
    region = ranges([payload["region"]], log["total"])[0]
    if action == "save":
        obj = dict(format=FORMAT, name=str(payload["name"])[:220], sha256=key,
                   original=base64.b64encode((folder/"original").read_bytes()).decode(),
                   sampleRate=RATE, clips=clips, region=region, trace=log,
                   columns=["sample","device","port","address","value","commandOffset"])
        return gzip.compress(pack(obj), compresslevel=3, mtime=0), "application/gzip"
    data = io.BytesIO()
    with wave.open(str(audio), "rb") as src, wave.open(data, "wb") as dst:
        dst.setparams(src.getparams())
        for a,b in clips or [region]:
            src.setpos(a)
            dst.writeframes(src.readframes(b-a))
    return data.getvalue(), "audio/wav"
