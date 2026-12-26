"""Smoke-test the compiled native project pipeline. Uses no external music."""

import argparse
from concurrent.futures import ThreadPoolExecutor
from functools import partial
import json
from pathlib import Path
import subprocess
import tempfile
import wave
from array import array


ROOT = Path(__file__).resolve().parent
HOST = ROOT / "build" / "furnace-preview.exe"
LIBVGM = ROOT.parent / "refs" / "libvgm" / "build" / "bin" / "vgm2wav.exe"


def run(*args):
    result = subprocess.run([HOST, *map(str, args)], capture_output=True, timeout=30)
    if result.returncode:
        raise RuntimeError(f"{args[0]} exited {result.returncode}: {result.stderr.decode(errors='replace')}")
    return result.stdout


def peak(path, frames):
    with wave.open(str(path), "rb") as wav:
        assert (wav.getframerate(), wav.getnchannels(), wav.getsampwidth()) == (44100, 2, 2)
        assert wav.getnframes() == frames
        return max(map(abs, array("h", wav.readframes(frames))))


def replay(dst):
    run_vgm = subprocess.run(
        [LIBVGM, "--fade", "0", "--loops", "1", dst / "song.vgm", dst / "vgm.wav"],
        capture_output=True, timeout=12)
    if run_vgm.returncode:
        raise RuntimeError(run_vgm.stderr.decode(errors='replace'))
    with wave.open(str(dst / "vgm.wav"), "rb") as wav:
        assert wav.getsampwidth() == 2
        pcm = array("h", wav.readframes(44100))
        return max(map(abs, pcm), default=0)


def probe(chip, verify):
    name = chip["name"]
    try:
        with tempfile.TemporaryDirectory(dir=HOST.parent) as tmp:
            dst = Path(tmp)
            fui = dst / "音色.fui"
            run("default", chip["id"], 0, fui)
            assert fui.stat().st_size > 8
            run(fui, dst / "note.wav", 60, 200, 60, chip["id"], 0)
            single = peak(dst / "note.wav", 30870)
            song = {
                "systems": [chip["id"]], "bpm": 120, "length": 4,
                "loop": True, "instruments": [str(fui)],
                "notes": [{"step": 0, "channel": 0, "duration": 2, "midi": 60, "instrument": 0}],
                "waves": [list(range(32))],
            }
            path = dst / "project.json"
            path.write_text(json.dumps(song), encoding="utf-8")
            info = json.loads(run("project", path, dst / "song.wav", dst / "song.vgm", dst / "song.fur"))
            project = peak(dst / "song.wav", 22050)
            assert (dst / "song.vgm").read_bytes().startswith(b"Vgm ")
            assert (dst / "song.fur").read_bytes().startswith(b"-Furnace module-")
            assert info["vgmVersion"] >= chip["vgmVersion"]
            check = replay(dst) if verify else None
            return (chip["id"], name, single, project, check, info["warnings"].strip())
    except Exception as error:
        return (chip["id"], name, None, None, None, repr(error))


def check_catalog(devices):
    kinds = {k: {v["id"] for v in devices[k]}
             for k in ("instrumentTypes", "sampleFormats", "channelTypes")}
    assert 2 not in kinds["sampleFormats"] and 51 not in kinds["instrumentTypes"]
    for chip in devices["systems"]:
        assert chip["capabilities"] and chip["key"].startswith("DIV_SYSTEM_")
        assert chip["sampleFormatMask"] == sum(1 << d for d in chip["renderFormats"])
        assert chip["hasWavetable"] == ("Wave" in chip["capabilities"])
        assert chip["hasWavetable"] == bool(chip["waveHeight"])
        for k in kinds:
            assert set(chip[k]) <= kinds[k]
        for ch in chip["channels"]:
            assert ch["typeName"] and ch["type"] in chip["channelTypes"]
            for label in ("instrument", "alternate"):
                if ch[label] != devices["nullInstrument"]:
                    assert ch[label+"Name"] and ch[label] in chip["instrumentTypes"]


def check_formats(devices, verify):
    # Pick one compatible channel for every distinct encoding used by these chips.
    targets = {1: (6, 4), 3: (184, 0), 4: (224, 16), 5: (158, 9), 6: (158, 15),
               7: (204, 0), 8: (155, 0), 10: (170, 0), 11: (206, 0),
               12: (207, 0), 14: (174, 18), 16: (184, 0)}
    assert set(targets) == {fmt for s in devices["systems"] for fmt in s["sampleFormats"]}
    with tempfile.TemporaryDirectory(dir=HOST.parent) as tmp:
        d = Path(tmp)
        run("default", 137, 0, d / "tone.fui")
        run(d / "tone.fui", d / "tone.wav")
        for fmt, (chip, channel) in targets.items():
            p = {"systems": [chip], "length": 4, "sampleFormat": fmt, "samples": [str(d / "tone.wav")],
                 "notes": [{"channel": channel, "midi": 60, "step": 0, "duration": 2}]}
            (d / "project.json").write_text(json.dumps(p), encoding="utf-8")
            run("project", d / "project.json", d / "song.wav", d / "song.vgm", d / "song.fur")
            original = peak(d / "song.wav", 22050)
            exported = replay(d) if verify else None
            print("format", fmt, "system", chip, "native", original, "VGM", exported)
            assert original and (not verify or exported)
        # The bundled libvgm build drops 12-bit MultiPCM, unlike 12-bit OPL4.
        p.update(systems=[146], sampleFormat=14)
        (d / "project.json").write_text(json.dumps(p), encoding="utf-8")
        info = json.loads(run("project", d / "project.json", d / "song.wav", d / "song.vgm", d / "song.fur"))
        assert peak(d / "song.wav", 22050) and "MultiPCM" in info["warnings"]
        if verify:
            print("MultiPCM 12-bit VGM (local libvgm limitation):", replay(d))


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--all", action="store_true", help="exercise all advertised VGM targets")
    parser.add_argument("--libvgm", action="store_true", help="replay each VGM through the local libvgm build")
    parser.add_argument("--formats", action="store_true", help="check native sample depth conversion")
    options = parser.parse_args()
    with tempfile.TemporaryDirectory(dir=HOST.parent) as tmp:
        out = Path(tmp) / "systems.json"
        run("systems", out)
        devices = json.loads(out.read_text(encoding="utf-8"))
    chips = devices["systems"]
    print(devices["version"], len(chips), "systems")
    check_catalog(devices)
    if options.formats:
        check_formats(devices, options.libvgm)
    assert chips and len({c["id"] for c in chips}) == len(chips)
    if not options.all:
        chips = [c for c in chips if any(s in c["name"] for s in ("YM2151", "YM2413", "SN76489", "Game Boy"))]
        assert chips
    with ThreadPoolExecutor(3) as pool:
        results = list(pool.map(partial(probe, verify=options.libvgm), chips))
    for row in results:
        print(*row)
    failures = [r for r in results if r[2] is None]
    print("exports", len(results)-len(failures), "audible", sum(bool(r[3]) for r in results))
    if options.libvgm:
        print("libvgm audible", sum(bool(r[4]) for r in results),
              "silent/error ids", [r[0] for r in results if not r[4]])
        assert all(r[4] for r in results)
    assert not failures
    assert all(r[2] and r[3] for r in results)


if __name__ == "__main__":
    main()
