"""Local conversion adapters. Never forward a client path or execute shell text."""
import base64
import io
import json
from pathlib import Path
import re
import subprocess
import tempfile
import threading
import wave
import zipfile
import zlib

from project import ROOT, CACHE, ENV, BIN, LIB, check, pack, integer
from logview import unpack

SLOTS = threading.BoundedSemaphore(2)
MB = 1024 * 1024
ESPEAK = ROOT / "refs/espeak-ng/build/espeak-ng-data"
CHIPS = {"opm", "opn", "opl3"}
VGM = "application/octet-stream"
JSON = "application/json"


def execute(directory, name, *args):
    binary = ROOT / "cli/tools/wav2vgm.exe" if name == "wav2vgm" else BIN / (name + ".exe")
    check(binary.is_file(), f"Missing local component {name}.exe. Build this tool first.")
    proc = subprocess.run([str(binary), *map(str, args)], cwd=directory, env=ENV, timeout=90,
                          stdin=subprocess.DEVNULL, capture_output=True,
                          creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
    stdout = proc.stdout.decode("utf-8", "replace").replace("\r", "")
    if proc.returncode:
        message = proc.stderr.decode("utf-8", "replace") or stdout
        raise ValueError(message.strip()[-480:] or f"{name} Cannot process this input")
    return stdout


def speech(d, body):
    req = json.loads(body)
    check(isinstance(req, dict))
    text = req.get("text")
    check(isinstance(text, str) and 1 <= len(text.strip()) <= 120 and "\x00" not in text,
          "Enter 1 to 120 characters")
    chip = req.get("chip", "opm")
    language = req.get("language", "cmn")
    check(chip in ("opm", "opn", "opl", "opl3") and language in ("cmn", "en", "ja"))
    speed = integer(req.get("speed", 120), 80, 450)
    check(ESPEAK.is_dir(), "Missing local build for eSpeak NG speech data")
    execute(d, "txt2vgm", "--data", ESPEAK, "--voice", language, "--chip", chip, "--speed", speed,
            "--channels", 8 if chip == "opm" else 4, "--syllable-gap", 90 if language == "cmn" else 0,
            "--text", text, "-o", "out.vgm", "--no-tag", "--wav")
    return pair(d)


def wave_input(d, body, chip):
    check(chip in CHIPS, "Select a supported target chip")
    try:
        with wave.open(io.BytesIO(body)) as f:
            ch, width, rate, frames = f.getparams()[:4]
            check(ch in (1,2) and width == 2 and rate in (44100,48000),
                  "Only 44.1 or 48 kHz mono or stereo 16 bit PCM")
            check(rate//10 <= frames <= rate*30, "WAV Duration must be 0.1 to 30 seconds")
            raw = f.readframes(frames)
            check(len(raw) == frames*ch*width, "WAV data incomplete")
    except (wave.Error, EOFError, OverflowError) as exc:
        raise ValueError("Cannot read PCM WAV file") from exc
    # Normalize to a standard PCM header with no extra metadata chunks.
    with wave.open(str(d/"in.wav"), "wb") as out:
        out.setparams((ch, width, rate, frames, "NONE", "not compressed"))
        out.writeframes(raw)
    execute(d, "wav2vgm", "in.wav", "out.vgm", "--chip", chip, "-j", "2")
    execute(d, "studio", "render", "out.vgm", "out.wav", "0")
    return pair(d)


def pair(d):
    check((d/"out.wav").is_file() and (d/"out.vgm").is_file(), "No valid preview generated")
    files = {ext:base64.b64encode((d/("out."+ext)).read_bytes()).decode("ascii")
             for ext in ("vgm","wav")}
    return pack(files), JSON


def furnace(d, body):
    if not body.startswith(b"-Furnace module-"):
        try:
            z = zlib.decompressobj()
            body = z.decompress(body, 32*MB+1)
            check(z.eof and len(body) <= 32*MB, "Invalid project or unpacked size exceeds 32 MB")
        except zlib.error as exc:
            raise ValueError("Select a readable .fur project") from exc
    check(body.startswith(b"-Furnace module-"), "Unrecognized Furnace project")
    (d/"in.fur").write_bytes(body)
    data = io.BytesIO()
    with zipfile.ZipFile(data, "w", zipfile.ZIP_DEFLATED) as archive:
        for kind, folder in ((33,"OPM"),(13,"OPLL"),(1,"FM"),(14,"OPL")):
            log = execute(d, "fuitool", "unpack", "in.fur", folder, "--type="+str(kind))
            items = sorted((d/folder).glob("*.fui"))
            check(f"\n{len(items)} instruments ->" in log,
                  "Duplicate patch names or export failed. Rename patches in Furnace first")
            for path in items:
                archive.writestr(folder+"/"+path.name, path.read_bytes())
        check(archive.namelist(), "No OPM, OPLL, FM or OPL patches found")
    return data.getvalue(), "application/zip"


def vgm(d, action, body):
    data = unpack(body, 8*MB)
    check(data.startswith(b"Vgm "), "Choose a valid VGM or VGZ file")
    (d/"in.vgm").write_bytes(data)
    info = execute(d, "vgminfo", "in.vgm")
    if action == "info":
        return pack({"report": info}), JSON
    length = re.search(r"totalSamples\s*:\s*(\d+)", info)
    check(length and 0 < int(length[1]) <= 44100*300, "Provide a file with a known duration up to 5 minutes in VGM")
    if action == "roundtrip":
        return pack({"report":execute(d, "vgmroundtrip", "in.vgm")}), JSON
    if action == "render":
        execute(d, "studio", "render", "in.vgm", "out.wav", 0)
        return (d/"out.wav").read_bytes(), "audio/wav"
    check(action == "convert" and "YM2151" in info, "Conversion requires a single YM2151 source")
    execute(d, "vgm2json", "in.vgm", "--compact", "--no-raw", "-o", "source.json")
    (d/"config.json").write_bytes(pack({"libraryPath":str(LIB)}))
    execute(d, "studio", "project", "source.json", "config.json", ".")
    return (d/"target.vgm").read_bytes(), VGM


def request(action, query, body):
    check(0 < len(body) <= 8*MB, "Provide input up to 8 MB in size")
    check(action in {"speech", "wav", "info", "roundtrip", "render", "convert", "fur"})
    CACHE.mkdir(parents=True, exist_ok=True)
    with SLOTS, tempfile.TemporaryDirectory(dir=CACHE) as folder:
        d = Path(folder)
        if action == "speech":
            return speech(d, body)
        if action == "wav":
            return wave_input(d, body, query.get("chip","opl3"))
        if action == "fur":
            return furnace(d, body)
        return vgm(d, action, body)
