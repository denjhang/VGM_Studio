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
