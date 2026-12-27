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

    def test_edit_from_older_version_leaves_later_versions_available(self):
        p.action("01", {"revision":0,"ops":[dict(op="gain",channel=1,steps=3)]})
        p.action("01", {"revision":1,"baseVersion":1,"ops":[dict(op="gain",channel=2,steps=2)]})
        h = p.history("01")
        self.assertEqual(p.current(h)["channelGain"][:2], [0,2])
        self.assertEqual(h["items"][-1]["baseVersion"], 1)
        self.assertEqual(p.select_version("01",h,2)[1]["channelGain"][:2], [3,0])

    def test_transfer_imported_note_keeps_source_and_remains_editable(self):
        state = p.initial()
        base = p.view_for(p.build("01",state))
        n = base["channels"][0]["notes"][0]
        key = "1:"+str(n["index"])
        moved = p.apply("01",state,[dict(op="note",key=key,set={"channel":9})])
        view = p.view_for(p.build("01",moved))
        note = view["channels"][8]["notes"][0]
        self.assertEqual((note["sourceChannel"],note["sourceIndex"],note["start"]), (1,n["index"],n["start"]))
        changed = p.apply("01",moved,[dict(op="note",key="9:"+note["index"],set={"volume":9})])
        self.assertEqual(changed["notes"][key]["volume"],9)
        self.assertEqual(p.view_for(p.build("01",changed))["channels"][8]["notes"][0]["volume"],9)

    def test_read_history_is_shared_only_until_a_write(self):
        p.action("01", {"revision":0,"ops":[dict(op="gain", channel=1, steps=1)]})
        first = p.read_history("01")
        self.assertIs(first,p.read_history("01"))
        p.action("01", {"revision":1,"mode":"undo"})
        self.assertEqual(p.current(first)["channelGain"][0],1)
        self.assertEqual(p.current(p.read_history("01"))["channelGain"][0],0)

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

    @staticmethod
    def register_writes(state):
        data = (p.build("01", state) / "target.vgm").read_bytes()
        at, i = 0, 52 + int.from_bytes(data[52:56], "little")
        while data[i] != 0x66:
            cmd = data[i]
            if cmd == 0x51:
                yield at, data[i+1], data[i+2]
                i += 3
            elif cmd == 0x61:
                at += int.from_bytes(data[i+1:i+3], "little")
                i += 3
            else:
                assert 0x70 <= cmd <= 0x7f
                at += cmd - 0x6f
                i += 1

    def test_zoom_up_library_pass(self):
        import zoom_up
        sid = "02"
        candidate = p.ROOT/"out"/"studio"/sid/"candidate.json.gz"
        if not candidate.exists():
            self.skipTest("Zoom Up candidate missing")
        p.atomic(p.candidate_file(sid), candidate.read_bytes())
        base = p.apply(sid, p.initial(), [{"op": "candidate"}])
        view = p.view_for(p.build(sid, base))
        edits = zoom_up.operations(view) + zoom_up.first_pass(view)
        result = p.build(sid, p.apply(sid, base, edits))
        for before, after in zip(view["channels"][:8], p.view_for(result)["channels"]):
            self.assertEqual([n["start"] for n in before["notes"]],
                             [n["start"] for n in after["notes"]])
        data = (result / "target.vgm").read_bytes()
        word = lambda pos: int.from_bytes(data[pos:pos+4], "little")
        self.assertEqual(word(4)+4, len(data))
        total, loop = word(24), word(28)+28
        self.assertEqual(total, view["timeBase"]["totalSamples"])
        self.assertEqual(total-word(32), view["timeBase"]["loopSample"])
        at, i, jump = 0, 52+word(52), None
        while data[i] != 0x66:
            if i == loop:
                jump = at
            cmd = data[i]
            if cmd == 0x51:
                reg, val = data[i+1:i+3]
                self.assertGreaterEqual(reg, 8)
                if 0x30 <= reg <= 0x38:
                    self.assertGreater(val >> 4, 0)
                i += 3
            elif cmd == 0x61:
                at += int.from_bytes(data[i+1:i+3], "little")
                i += 3
            else:
                self.assertIn(cmd, range(0x70, 0x80))
                at += cmd - 0x6f
                i += 1
        self.assertEqual((at, jump), (total, total-word(32)))

    def test_additional_fm9_snare_layer_follows_the_source(self):
        sid = "02"
        candidate = p.ROOT/"out"/"studio"/sid/"candidate.json.gz"
        if not candidate.exists():
            self.skipTest("Zoom Up candidate missing")
        p.atomic(p.candidate_file(sid), candidate.read_bytes())
        state = p.apply(sid, p.initial(), [{"op":"candidate"}])
        layer = dict(op="fm9Layer", slot="ch6ins8", midi=57, volume=14, ticks=6)
        linked = p.apply(sid, state, [layer])
        view = p.view_for(p.build(sid, linked))
        snares = [n for n in view["channels"][5]["notes"] if n["slot"] == layer["slot"]]
        hits = [n for n in view["channels"][8]["notes"] if n.get("link","").startswith("6:")]
        self.assertEqual(len(hits), 40)
        self.assertEqual([n["start"] for n in hits], [n["start"] for n in snares])
        self.assertTrue(all(n["end"] - n["start"] <= 4410 for n in hits))
        key = hits[0]["link"]
        removed = p.apply(sid, linked, [dict(op="note",key=key,set={"deleted":True})])
        lane = p.view_for(p.build(sid, removed))["channels"][8]["notes"]
        self.assertFalse(any(n.get("link") == key for n in lane))
        self.assertEqual(p.apply(sid, linked, [dict(layer,remove=True)]), state)
        with self.assertRaises(ValueError):
            p.apply(sid, state, [dict(layer,ticks=0)])

    def test_shared_custom_patch_and_conflict(self):
        import arsys
        s = p.apply("01", p.initial(), arsys.operations())
        s = p.apply("01", s, arsys.custom_brass())
        writes = list(self.register_writes(s))
        user = [(r,v) for _,r,v in writes if r < 8]
        self.assertEqual(user, list(enumerate(bytes.fromhex("2121260771f1814f"))))
        self.assertLess(next(i for i,(_,r,v) in enumerate(writes) if r == 7),
                        next(i for i,(_,r,v) in enumerate(writes) if r == 0x20 and v & 16))
        s["voices"]["ch2ins1"]["target"]["fb"] = 3
        with self.assertRaisesRegex(ValueError, "preset 00 conflict.*FM1 and FM2"):
            p.build("01", s)

    def test_custom_patch_handoff_at_final_scaled_sample(self):
        import arsys
        s = p.apply("01", p.initial(), arsys.operations())
        for key, fb in (("ch3ins1", 3), ("ch3ins2", 7)):
            s["voices"][key]["target"].update(opllPreset=0, fb=fb)
        s["tempo"] = 1.5
        notes = p.view_for(p.build("01", s))["channels"][2]["notes"]
        expected = [next(n["start"] for n in notes if n["slot"] == key)
                    for key in ("ch3ins1","ch3ins2")]
        actual = [(at,v & 7) for at,r,v in self.register_writes(s) if r == 3]
        self.assertEqual(actual, list(zip(expected,[3,7])))

    def test_wave_macro_can_enter_custom_patch_mid_note(self):
        import arsys
        s = p.apply("01", p.initial(), arsys.operations())
        target = s["voices"]["ch1ins1"]["target"]
        target["macros"][3]["val"] = [7,0,7]
        target["fb"] = 4
        writes = list(self.register_writes(s))
        start = next(at for at,r,v in writes if r == 0x30)
        enter = next(at for at,r,v in writes if r == 0x30 and v < 16)
        self.assertGreater(enter, start)
        self.assertEqual(next((at,v & 7) for at,r,v in writes if r == 3), (enter,4))
        self.assertTrue(any(at > enter and r == 0x30 and v >> 4 == 7 for at,r,v in writes))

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

    def test_mapping_line_endings(self):
        lf = b'{\n  "fb": 7\n}\n'
        crlf = lf.replace(b'\n', b'\r\n')
        path = Path(self.d.name) / "library.json"
        for local, other in ((lf, crlf), (crlf, lf)):
            path.write_bytes(local)
            self.assertTrue(p.matches_basis(path, p.digest(other)))
            self.assertFalse(p.matches_basis(path, p.digest(other.replace(b'7', b'6'))))
        path = path.with_suffix(".fur")
        path.write_bytes(lf)
        self.assertFalse(p.matches_basis(path, p.digest(crlf)))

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

    def test_fm9_harmony_is_editable_but_linked_hits_stay_protected(self):
        sid = "01"
        state = p.apply(sid, p.initial(), [
            dict(op="voice", slot="ch1ins1", target={"opllPreset": 7}),
            dict(op="add", channel=9, slot="ch1ins1", start=100, end=4510,
                 midi=67, registerOffset=14)])
        key = "9:" + state["added"][0]["id"]
        note = p.note_table(p.view_for(p.build(sid, state)))[key]
        self.assertEqual((note["midi"], note["registerOffset"], note["program"]), (67, 14, 7))
        edited = p.apply(sid, state, [dict(op="note", key=key, set={"transpose": 1})])
        self.assertEqual(edited["added"][0]["midi"], 82)
        self.assertEqual(p.note_table(p.view_for(p.build(sid, edited)))[key]["midi"], 68)
        with self.assertRaisesRegex(ValueError, "linked"):
            p.edit_note(state, {"9:0": {"link": "4:1"}}, "9:0", {"deleted": True}, 5000)

    def test_instrument_and_track_gains_sum_before_clamping(self):
        slot = "ch1ins1"
        base = p.apply("01", p.initial(), [
            dict(op="voice", slot=slot, target={"opllPreset":7,
                 "macros":{"0":{"val":[]}, "3":{"val":[]}}}),
            dict(op="add", channel=9, slot=slot, start=100, end=4510, midi=67, volume=12)])
        trim = dict(op="instrumentGain", slot=slot, steps=6)
        mixed = p.apply("01", base, [trim, dict(op="gain", channel=9, steps=-4)])
        self.assertEqual(mixed["added"], base["added"])
        self.assertEqual(mixed["voices"], base["voices"])
        # 12 + 6 - 4 = 14, so the attenuation is 1. Clamping twice gives 4.
        self.assertIn((100, 0x38, 0x71), list(self.register_writes(mixed)))
        self.assertEqual(p.apply("01", mixed, [dict(trim, steps=0), dict(op="gain",channel=9,steps=0)]), base)
        for bad in [dict(trim, steps=16), dict(trim, steps=1.1), dict(trim, slot="missing")]:
            with self.assertRaises(ValueError):
                p.apply("01", base, [bad])
        p.action("01", {"revision":0, "ops":[trim]})
        h = p.history("01")
        self.assertEqual(p.snapshot("01", h, 1)["instrumentGain"], {})
        self.assertEqual(p.snapshot("01", h)["instrumentGain"], {slot:6})
        p.action("01", {"revision":1, "mode":"undo"})
        p.import_music(p.bundle("01", h), "snapshot", True)
        self.assertEqual(p.current(p.history("01"))["instrumentGain"], {slot:6})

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
