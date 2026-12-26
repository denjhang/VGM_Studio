"""Local regression checks for the C++ Studio command surface.

Run with the CLI runtime DLLs on PATH: python cli/tests/studio_test.py
"""
import json
from pathlib import Path
import subprocess
import tempfile
import unittest
import wave

ROOT = Path(__file__).resolve().parents[2]
BIN = ROOT / "cli" / "build"
ALBUM = ROOT / "out" / "Spindizzy_II"


class StudioTest(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.d = Path(temp.name)

    def call(self, *args, exe="studio"):
        p = subprocess.run([BIN / (exe + ".exe"), *args], capture_output=True, cwd=ROOT)
        self.assertEqual(p.returncode, 0, p.stderr.decode("utf-8", errors="replace"))

    def build(self, name, **edits):
        directory = ALBUM / name
        self.call(directory / "song.ym2151.vgm", "-o", self.d / "source.json",
                  "--compact", "--no-raw", exe="vgm2json")
        config = {"furPath": str(next(directory.glob("*.fur"))), **edits}
        path = self.d / "config.json"
        path.write_text(json.dumps(config), encoding="utf-8")
        self.call("project", self.d / "source.json", path, self.d)
        return json.loads((self.d / "view.json").read_bytes())

    def test_reference_bytes(self):
        for song, expected in [("31 Grass Maze", 2569), ("33 Oily Way", 2876)]:
            with self.subTest(song=song):
                v = self.build(song)
                self.assertEqual(sum(len(c["notes"]) for c in v["channels"]), expected)
                self.assertEqual((self.d / "target.vgm").read_bytes(),
                                 (ALBUM / song / "song.ym2413.vgm").read_bytes())

    def test_arrangement(self):
        name = "31 Grass Maze"
        v = self.build(name)
        n = v["channels"][0]["notes"][1]
        links = v["channels"][8]["notes"]
        added = {"id": "n1", "start": n["start"], "end": n["end"], "channel": 1,
                 "midi": 60, "slot": "ch1ins1", "volume": 13}
        edits = {"1:1": {"deleted": True}, links[0]["link"]: {"deleted": True},
                 "1:2": {"transpose": 12, "volume": 3}}
        out = self.build(name, notes=edits, added=[added], channelGain=[1]*9, tempo=2)
        self.assertEqual(out["channels"][0]["notes"][1]["index"], "n1")
        self.assertEqual(out["channels"][0]["notes"][2]["transpose"], 12)
        self.assertEqual(len(out["channels"][8]["notes"]), len(links) - 1)
        for field in ["loopSample", "totalSamples"]:
            self.assertEqual(out["timeBase"][field], v["timeBase"][field] // 2)
        self.call("render", self.d / "target.vgm", self.d / "muted.wav", "511")
        with wave.open(str(self.d / "muted.wav")) as w:
            self.assertEqual(w.getnframes(), out["timeBase"]["totalSamples"])
            self.assertFalse(any(w.readframes(w.getnframes())))

    def test_fui_and_preview(self):
        v = self.build("31 Grass Maze")
        for side in ("source", "target"):
            a = v["voices"]["ch1ins1"][side]
            js, fui, preview = [self.d / f"voice.{ext}" for ext in ("json", "fui", "wav")]
            js.write_text(json.dumps(a), encoding="utf-8")
            self.call("encode", js, fui)
            self.call("decode", fui, js)
            self.call("encode", js, self.d / "same.fui")
            self.assertEqual(fui.read_bytes(), (self.d / "same.fui").read_bytes())
            b = json.loads(js.read_bytes())
            self.assertEqual(a["name"], b["name"])
            self.assertEqual(a["macros"][3]["val"], b["macros"][3]["val"])
            self.call("audition", js, preview, "60")
            with wave.open(str(preview)) as w:
                self.assertTrue(any(w.readframes(w.getnframes())))


if __name__ == "__main__":
    unittest.main()
