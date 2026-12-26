"""Local integration checks. Every edit is written under a temporary workspace."""
import gzip
import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

import project as p
import composition


class ProjectTests(unittest.TestCase):
    def setUp(self):
        p.CACHE.mkdir(exist_ok=True, parents=True)
        self.d = tempfile.TemporaryDirectory(dir=p.CACHE)
        self.addCleanup(self.d.cleanup)
        self.enterContext(patch.object(p, 'SAVE', Path(self.d.name)))
        self.enterContext(patch.dict(p.SONGS))
        self.enterContext(patch.dict(p.LOCK))

    def test_version_selection_and_branching(self):
        edit = {"op":"gain", "channel":1, "steps":-2}
        p.action("01", {"revision":0, "version":1, "ops":[edit]})
        h = p.history("01")
        old = p.snapshot("01", h, 1)
        self.assertTrue(old["comparison"])
        self.assertEqual(old["workingVersion"], 2)
        self.assertFalse(old["undo"] or old["redo"])
        self.assertNotEqual(p.version_file("01", h, 1).read_bytes(),
                            p.version_file("01", h, 2).read_bytes())
        with self.assertRaisesRegex(ValueError, "read-only"):
            p.action("01", {"revision":1, "version":1, "ops":[edit]})
        p.action("01", {"revision":1, "version":2, "mode":"undo"})
        p.action("01", {"revision":2, "version":1, "ops":[edit]})
        info, _ = p.select_version("01", p.history("01"))
        self.assertEqual([v["number"] for v in info["versions"]], [3, 1])

    def test_grass_maze_json_archive(self):
        if 15 not in p.archives("31"):
            self.skipTest("No local Grass Maze v15 archive")
        h = p.history("31")
        self.assertTrue(p.select_version("31", h, 15)[0]["archive"])
        self.assertEqual(p.version_file("31", h, 15).read_bytes()[:4], b"Vgm ")

    def test_arsys_brass_fui_mapping(self):
        import arsys
        if not (p.ALBUM / p.SONGS["31"].stem / "fui").exists():
            self.skipTest("No local Furnace instrument collection")
        s = p.apply("01", p.initial(), arsys.operations())
        self.assertEqual(len(s["voices"]), 9)
        for key, pair in s["voices"].items():
            self.assertIn(arsys.ROLES[key][0], pair["source"]["name"])
            self.assertEqual(pair["target"]["opllPreset"], 7)
            self.assertFalse(pair["target"]["macros"][3]["val"])

    def test_review_and_conflicts(self):
        sid = "01"
        edit = {"op":"gain", "channel":1, "steps":-2}
        before = p.build(sid, p.initial())
        p.action(sid, {"revision":0, "mode":"propose", "ops":[edit]})
        h = p.history(sid)
        self.assertEqual(p.current(h), p.initial())
        with self.assertRaises(p.Conflict):
            p.action(sid, {"revision":0, "mode":"accept"})
        p.action(sid, {"revision":1, "mode":"accept"})
        self.assertEqual(p.current(p.history(sid))["channelGain"][0], -2)
        self.assertNotEqual(before, p.build(sid, p.current(p.history(sid))))
        p.action(sid, {"revision":2, "mode":"undo"})
        self.assertEqual(p.current(p.history(sid)), p.initial())
        p.action(sid, {"revision":3, "mode":"redo"})
        self.assertEqual(p.current(p.history(sid))["channelGain"][0], -2)
        with self.assertRaises(ValueError):
            p.action(sid, {"revision":4, "ops":[edit, {"op":"voice","slot":"missing"}]})
        self.assertEqual(p.history(sid)["revision"], 4)

    def test_zip_and_custom_import(self):
        original = p.SONGS.pop('01').read_bytes()
        sid = p.import_music(gzip.compress(original), "Test")["id"]
        self.assertTrue(sid.startswith("u"))
        p.action(sid, {"revision":0,"ops":[{"op":"tempo","ratio":1.25}]})
        z = p.bundle(sid, p.history(sid))
        p.action(sid, {"revision":1,"mode":"undo"})
        p.import_music(z, "snapshot", True)
        self.assertEqual(p.current(p.history(sid))["tempo"], 1.25)
        self.assertEqual(p.SONGS[sid].read_bytes(), original)
        self.assertFalse(p.read_gz(p.source_zip(sid))["raw"].get("commands"))

    def test_edited_notes_are_compiled(self):
        sid = "31"
        notes = p.note_table(p.view_for(p.build(sid, p.initial())))
        old = notes["1:2"]
        patch = {"op":"note", "key":"1:2", "set":{"transpose":1,"volume":8}}
        s = p.apply(sid, p.initial(), [patch])
        n = p.note_table(p.view_for(p.build(sid, s)))["1:2"]
        self.assertEqual((n["volume"], n["transpose"], n["baseStart"]), (8, 1, old["baseStart"]))
        self.assertFalse(p.history_file(sid).exists())

    @unittest.skipUnless(p.HOST.is_file(), "native Furnace host not built")
    def test_composition(self):
        systems, _ = composition.request("systems", {}, b"")
        self.assertTrue({3,130,137,161} <= {s["id"] for s in systems["systems"]})
        for chip in (3,130,137,161):
            raw, _ = composition.request("default", {}, p.pack({"system":chip,"channel":0}))
            project = {"systems":[chip], "voices":{"0":json.loads(raw)},
                       "notes":[{"channel":0,"step":0,"midi":60,"duration":2}]}
            info = composition.compile_music(project)
            for ext in ("wav","vgm","fur"):
                data, _ = composition.request("out", {"key":info["key"],"ext":ext}, b"")
                self.assertGreater(len(data), 44)


if __name__ == '__main__':
    unittest.main()
