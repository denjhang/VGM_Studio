"""Tests for the sample-clock grid detector, independent of the audio renderer."""
import copy
import gzip
import json
from pathlib import Path
import unittest

if __package__:
    from .tempo import detect_tempo
else:
    from tempo import detect_tempo


def song(*lanes, rate=44100):
    channels = []
    for index, starts in enumerate(lanes):
        notes = []
        for sample in starts:
            at = round(sample)
            notes.append({"startSample": at, "segments": [
                {"atSample": at, "regs": [{"reg": 8, "val": 0x78 | index}]},
                {"atSample": at + 5, "regs": [{"reg": 8, "val": index}]},
            ]})
        channels.append({"index": index, "notes": notes})
    return {"timeBase": {"sampleRate": rate, "vgmRate": 60}, "channels": channels}


class TempoTests(unittest.TestCase):
    def test_phase_and_note_subdivision(self):
        for divisions in (1, 2, 3, 4):
            with self.subTest(divisions=divisions):
                doc = song([1300 + 22050 * i / divisions for i in range(24 * divisions)],
                           [1300 + 22050 * i for i in range(24)])
                before = copy.deepcopy(doc)
                grid = detect_tempo(doc)
                self.assertEqual(doc, before)
                self.assertAlmostEqual(grid["beatSamples"], 22050, delta=1)
                self.assertAlmostEqual(grid["bpm"], 120, delta=.01)
                self.assertAlmostEqual(grid["origin"], 1300, delta=1)
                self.assertEqual(grid["subdivision"], divisions)
                self.assertTrue(grid["alternatives"])

    def test_drift_and_repeated_register_writes(self):
        # A fractional-sample period must survive a long capture and a silent lead-in.
        beat = 48000 * 60 / 137.2
        doc = song([round(2 * beat + 830 + beat * i) + (i % 3 - 1) * 14
                    for i in range(330)], rate=48000)
        lane = doc["channels"][0]
        split = []
        for n in lane["notes"]:
            at = n["startSample"]
            stop = n["segments"].pop()
            split.extend([n, {"segments": [
                {"atSample": at + 1, "regs": [{"reg": 0x28, "val": 36},
                                              {"reg": 0x30, "val": 32}]},
                {"atSample": at + 2, "regs": [{"reg": 8, "val": 0x78}]},
                {"atSample": at + 3, "regs": [{"reg": 8, "val": 0x70}]},
                stop
            ]}])
        lane["notes"] = split
        grid = detect_tempo(doc)
        self.assertEqual(grid["keyOns"], 330)
        self.assertAlmostEqual(grid["origin"], 830, delta=15)
        self.assertAlmostEqual(grid["beatSamples"], beat, delta=.08)

    def test_silence_and_single_chord_do_not_establish_tempo(self):
        for doc in (song(), song([5], [7], [15], [26], [90]), song([0, 10000, 20000])):
            grid = detect_tempo(doc)
            self.assertFalse(grid["estimated"])
            self.assertEqual(grid["confidence"], 0)
            self.assertEqual(grid["alternatives"], [])

    def test_triplets_and_delayed_voices_keep_their_own_grid(self):
        beat = 44100 * 60 / 128
        pulse = [420 + i * beat for i in range(12)]
        thirds = [420 + i * beat / 3 for i in range(36)]
        delay = [t + beat / 4 for t in thirds]
        grid = detect_tempo(song(pulse, pulse, thirds, thirds, delay))
        self.assertAlmostEqual(grid["bpm"], 128, delta=.01)
        self.assertAlmostEqual(grid["origin"], 420, delta=1)
        self.assertEqual(grid["subdivision"], 3)
        self.assertEqual(grid["fineSubdivision"], 12)

    def test_local_arsys_logo(self):
        root = Path(__file__).resolve().parents[1]
        cache = next((root / ".work/studio/01").glob("*.song.json.gz"), None)
        source = root / "out/Spindizzy_II/01 Arsys Logo/song.json"
        if cache:
            doc = json.loads(gzip.decompress(cache.read_bytes()))
        elif source.exists():
            doc = json.loads(source.read_bytes())
        else:
            self.skipTest("Import 01 Arsys Logo to enable the local regression test")
        grid = detect_tempo(doc)
        self.assertEqual(grid["keyOns"], 118)
        self.assertEqual(grid["subdivision"], 3)
        self.assertEqual(grid["fineSubdivision"], 12)
        self.assertAlmostEqual(grid["bpm"], 132, delta=.15)
        self.assertAlmostEqual(grid["origin"], 330, delta=50)
        self.assertGreater(grid["confidence"], .75)
        self.assertLess(grid["evidence"]["p95ErrorSamples"], 140)


if __name__ == "__main__":
    unittest.main()
