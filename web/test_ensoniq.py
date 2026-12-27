"""Integration test using the Furnace driver's built-in calibration sample."""
import json
import tempfile
import unittest
import wave
from array import array
from pathlib import Path

import composition
import project


class EnsoniqTest(unittest.TestCase):
    def test_furnace_export_and_libvgm_render(self):
        systems = composition.request("systems", {}, None)[0]["systems"]
        with tempfile.TemporaryDirectory(dir=project.CACHE) as tmp:
            root = Path(tmp).relative_to(project.ROOT)
            chip = next(s for s in systems if s["name"] == "Ensoniq ES5506")
            self.assertEqual(chip["vgmVersion"], 0x171)
            for count in (1, 2):
                notes = [dict(channel=i*32, step=i*8, duration=5, midi=60) for i in range(count)]
                config = dict(systems=[chip["id"]]*count, bpm=120, length=16, stepsPerBeat=4,
                              samples=[], instruments=[], notes=notes, name="Ensoniq calibration")
                (root/"song.json").write_bytes(project.pack(config))
                project.run(project.HOST, "project", root/"song.json", root/"host.wav",
                            root/"test.vgm", root/"test.fur")
                project.run(project.BIN/"logtrace.exe", root/"test.vgm", root/"trace.json")
                trace = json.loads((root/"trace.json").read_bytes())
                self.assertEqual([c["name"] for c in trace["chips"]], ["ES5506"]*count)
                self.assertEqual({e[1] for e in trace["events"]}, set(range(count)))
                project.cli("render", root/"test.vgm", root/"mix.wav", 0)
                with wave.open(str(root/"mix.wav"), "rb") as f:
                    self.assertEqual(f.getnframes(), trace["total"])
                    for _ in range(count):
                        samples = array("h", f.readframes(44100))
                        self.assertGreater(max(samples), 1000)
                        self.assertLess(max(samples), 32767)
