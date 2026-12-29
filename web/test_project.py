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

    def test_song_bank_share_edit_detach_and_round_trip(self):
        sid = "01"
        original = p.snapshot(sid, p.history(sid))
        slots = [k for k in original["view"]["voices"] if k.endswith("ins1") and k[2] != "9"]
        first, echo = slots[:2]
        def edit(*ops):
            p.action(sid, dict(revision=p.history(sid)["revision"], ops=list(ops)))
            return p.snapshot(sid, p.history(sid))
        def assign(instrument):
            return edit(dict(op="assignInstrument",slot=echo,instrumentId=instrument))
        ident = original["view"]["voices"][first]["instrumentId"]
        saved = original["view"]["voices"][echo]["instrumentId"]
        shared = assign(ident)
        self.assertEqual(shared["view"]["instrumentBank"][saved]["slots"], [])
        self.assertCountEqual(shared["view"]["instrumentBank"][ident]["slots"], [first,echo])
        self.assertNotIn("target",p.current(p.history(sid))["voices"][echo])
        self.assertEqual(shared["view"]["voices"][echo]["source"],original["view"]["voices"][echo]["source"])
        self.assertEqual(shared["view"]["voices"][first]["target"],shared["view"]["voices"][echo]["target"])
        with patch.object(p, "cli", side_effect=AssertionError("rename must not compile")):
            renamed = edit(dict(op="rename",slot=echo,side="target",name="FM6 Glass"))
        self.assertEqual(renamed["uid"],shared["uid"])
        self.assertTrue(renamed["view"]["voices"][first]["target"]["name"].startswith("Glass"))
        changed = edit(dict(op="voice",slot=first,target={"op":{"0":{"mult":9}}}),
                       dict(op="channelFollow",channel=int(echo[2]),enabled=True),
                       dict(op="instrumentGain",slot=echo,steps=-2))
        self.assertIn(echo,changed["view"]["followSlots"])
        self.assertNotIn(first,changed["view"]["followSlots"])
        self.assertEqual(changed["view"]["voices"][echo]["target"]["op"][0]["mult"],9)
        self.assertEqual(changed["instrumentGain"],{echo:-2})
        cloned = assign("copy")
        self.assertNotEqual(cloned["view"]["voices"][echo]["instrumentId"],ident)
        self.assertTrue(cloned["view"]["voices"][echo]["target"]["name"].startswith("Glass 2"))
        detached = edit(dict(op="voice",slot=echo,target={"op":{"0":{"mult":1}}}))
        self.assertEqual(detached["view"]["voices"][first]["target"]["op"][0]["mult"],9)
        self.assertEqual(assign(saved)["view"]["voices"][echo]["instrumentId"],saved)
        with self.assertRaises(ValueError):
            assign("999999")
        h = p.history(sid)
        self.assertEqual(p.snapshot(sid,h,original["version"])["view"],original["view"])
        p.import_music(p.bundle(sid,h,changed["version"]), "Bank", True)
        restored = p.snapshot(sid,p.history(sid))
        self.assertEqual(restored["view"]["instrumentBank"],changed["view"]["instrumentBank"])
        self.assertEqual(restored["uid"],changed["uid"])

    def test_incremental_history_and_label_only_saves(self):
        import sqlite3
        import edit_history
        from contextlib import closing
        sid = "01"
        first = p.history(sid)
        p.save_gz(p.history_file(sid), first)
        p.migrate_history(sid)
        p.number_versions(sid, first)
        self.assertEqual(p.history(sid), first)
        before = p.snapshot(sid, first)
        slot = "ch1ins1"
        rename = dict(op="rename", slot=slot, side="target", name="Brass")
        with patch.object(p, "cli", side_effect=AssertionError("rename must not compile")):
            p.action(sid, dict(revision=0, ops=[rename]))
            persisted = p.history(sid)
            after = p.snapshot(sid, persisted)
            self.assertEqual(before["uid"], after["uid"])
            self.assertEqual(after["view"]["voices"][slot]["target"]["name"], "Brass")
            self.assertEqual(p.snapshot(sid, persisted, 1)["view"], before["view"])
        with closing(sqlite3.connect(p.history_file(sid))) as db:
            rows = [edit_history.decode(r[0]) for r in db.execute("SELECT payload FROM edits ORDER BY version")]
        self.assertIn("state", rows[0])
        self.assertNotIn("state", rows[1])
        self.assertEqual(rows[1]["delta"], [[["names"], {slot: {"target": "Brass"}}]])
        archive = p.bundle(sid, persisted)
        p.action(sid, dict(revision=1, mode="undo"))
        self.assertEqual(p.current(p.history(sid)), p.initial())
        p.action(sid, dict(revision=2, mode="redo"))
        self.assertEqual(p.current(p.history(sid)), p.current(persisted))
        p.import_music(archive, "Renamed", True)
        self.assertEqual(p.current(p.history(sid)), p.current(persisted))

    def test_note_list_growth_and_shrink_are_incremental(self):
        import edit_history
        old = {"added": [{"id": i} for i in range(50)]}
        new = {"added": old["added"] + [{"id": 50}, {"id": 51}]}
        for a, b in ((old, new), (new, old)):
            delta = list(edit_history.changes(a, b))
            self.assertEqual(len(delta), 2)
            self.assertTrue(all(len(row[0]) == 2 for row in delta))
            self.assertEqual(edit_history.restore(a, delta), b)
        self.assertEqual(len(old["added"]), 50)
        self.assertEqual(len(new["added"]), 52)

    def test_delta_replay_preserves_proposal_and_long_histories(self):
        sid = "01"
        h = p.history(sid)
        p.number_versions(sid, h)
        for i in range(70):
            s = p.initial()
            s["channelGain"][i%9] = i%15
            if i%2:
                s["instrumentGain"] = {"ch1ins1": 1}
            p.append_version(sid, h, dict(label=str(i),state=s))
        h["cursor"] -= 2
        h["proposal"] = dict(label="Preview", state=p.initial())
        p.save_gz(p.history_file(sid), h)
        p.migrate_history(sid)
        self.assertEqual(p.history(sid), h)
        self.assertEqual(len(h["items"]), 71)
        p.action(sid, dict(revision=0, mode="accept"))
        saved = p.history(sid)
        self.assertEqual(saved, p.read_history(sid))
        self.assertEqual(saved["items"][-1]["version"], 72)
        self.assertEqual(p.current(saved), p.initial())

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
        other = dict(edit, channel=2)
        result = p.action("01", {"revision":1, "version":1, "ops":[other]})
        self.assertEqual((result["baseVersion"], result["version"]), (1,3))
        self.assertEqual(p.current(p.history("01"))["channelGain"][:2], [0,-2])
        result = p.action("01", {"revision":2, "version":3, "mode":"undo"})
        self.assertEqual(result["version"], 1)
        result = p.action("01", {"revision":3, "version":1, "mode":"redo"})
        self.assertEqual(result["version"], 3)
        p.action("01", {"revision":4, "mode":"undo"})
        p.action("01", {"revision":5, "version":1, "ops":[dict(edit,channel=3)]})
        h = p.history("01")
        info, _ = p.select_version("01", h)
        self.assertEqual([(v["number"],v["baseVersion"]) for v in info["versions"]],
                         [(4,1),(3,1),(2,1),(1,None)])
        self.assertFalse(p.status("01", h)["redo"])
        self.assertEqual(p.select_version("01", h, 2)[1]["channelGain"][:3],[-2,0,0])
        with self.assertRaises(p.Conflict):
            p.action("01", dict(revision=4,version=2,ops=[edit]))
        p.action("01",dict(revision=6,version=2,mode="propose",ops=[other]))
        result=p.action("01",dict(revision=7,mode="accept"))
        self.assertEqual((result["baseVersion"],result["version"]),(2,5))
        self.assertEqual(p.current(p.history("01"))["channelGain"][:3],[-2,-2,0])
        p.action("01",dict(revision=8,mode="undo"))
        p.action("01",dict(revision=9,mode="undo"))
        self.assertEqual(p.action("01",dict(revision=10,mode="redo"))["version"],2)
        self.assertEqual(p.action("01",dict(revision=11,mode="redo"))["version"],5)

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
    def register_writes(state, sid="01"):
        data = (p.build(sid, state) / "target.vgm").read_bytes()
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

    def test_first_fm9_patch_can_follow_an_imported_percussion_slot(self):
        state = p.initial()
        before = p.view_for(p.build("03", state))
        self.assertNotIn("ch9ins1", before["voices"])
        def attach(name):
            return p.apply("03", state, [dict(op="voice", slot="ch9ins1",
                target=dict(name=name, opllPreset=14))])
        for name in ("No link", "Invalid-link:ch6ins99", "Recursive-link:ch9ins1"):
            with self.assertRaises(ValueError):
                attach(name)
        linked = attach("Snare High-link:ch6ins2-vol:12-note:B3-noteoff:6")
        after = p.view_for(p.build("03", linked))
        hits = after["channels"][8]["notes"]
        body = [n for n in before["channels"][5]["notes"] if n["slot"] == "ch6ins2"]
        self.assertTrue(body)
        self.assertEqual([n["start"] for n in hits], [n["start"] for n in body])
        self.assertTrue(all(n["link"].startswith("6:") for n in hits))
        self.assertNotIn("ch9ins1", state["voices"])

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

    def test_independent_tl_uses_active_channel_priority_only_during_overlap(self):
        import arsys
        from itertools import groupby
        s = p.apply("01", p.initial(), arsys.operations())
        s = p.apply("01", s, arsys.custom_brass())
        def change(ch, tl):
            return dict(op="voice", slot=f"ch{ch}ins1", customPriority="channel",
                        target={"op": {"0": {"tl": tl}}})
        s = p.apply("01", s, [change(1, 35), change(2, 26)])
        changed = p.apply("01", s, [change(2, 18)])
        self.assertEqual(changed["voices"]["ch1ins1"], s["voices"]["ch1ins1"])
        self.assertEqual(s["voices"]["ch2ins1"]["target"]["op"][0]["tl"], 26)
        view = p.view_for(p.build("01", changed))
        self.assertTrue(any("shared during overlaps" in w for w in view["warnings"]))
        regs, seen = {}, set()
        for at, group in groupby(self.register_writes(changed), lambda item: item[0]):
            for _, r, v in group:
                regs[r] = v
            active = [i for i in (0, 1) if regs.get(0x20+i, 0) & 16 and regs.get(0x30+i, 0) < 16]
            if not active:
                continue
            seen.add(tuple(active))
            self.assertEqual(regs[2] & 63, (35, 18)[active[0]], at)
        self.assertIn((0, 1), seen)
        self.assertIn((1,), seen)
        priority = [2, 1, 3, 4, 5, 6, 7, 8, 9]
        swapped = p.apply("01", changed, [dict(op="customPriority", channels=priority)])
        self.assertEqual(swapped["voices"], changed["voices"])
        self.assertEqual(p.view_for(p.build("01", swapped))["customPriority"], priority)
        regs = {}
        for _, group in groupby(self.register_writes(swapped), lambda item: item[0]):
            for _, r, v in group:
                regs[r] = v
            if all(regs.get(0x20+i, 0) & 16 and regs.get(0x30+i, 0) < 16 for i in (0, 1)):
                self.assertEqual(regs[2] & 63, 18)
        with self.assertRaisesRegex(ValueError, "Invalid priority"):
            p.apply("01", changed, [dict(op="customPriority", channels=[1]*9)])

    def test_echo_can_keep_shared_patch_until_its_next_attack(self):
        import arsys
        s = p.apply("01", p.initial(), arsys.operations())
        s["notes"] = {key: {"deleted": True}
                      for key in p.note_table(p.view_for(p.build("01", s)))}
        def voice(ch, tl, follow):
            return dict(op="voice", slot=f"ch{ch}ins1", holdSharedPatch=follow,
                        target={"opllPreset":0, "op":{"0":{"tl":tl}}})
        # Trigger two short, isolated voices on otherwise unused lanes.
        def note(ch, start, end, slot):
            return dict(op="add", channel=ch, slot=slot, start=start, end=end, midi=60)
        edits = [voice(1, 35, False), voice(2, 18, True),
                 note(8, 100, 200, "ch1ins1"), note(9, 50, 300, "ch2ins1"),
                 note(9, 350, 450, "ch2ins1")]
        s = p.apply("01", s, edits)
        def writes(state):
            return [(t,v & 63) for t,r,v in self.register_writes(state) if r == 2 and t < 450]
        self.assertEqual(writes(s), [(50,18), (100,35), (350,18)])
        normal = p.apply("01", s, [voice(2, 18, False)])
        self.assertEqual(writes(normal), [(50,18), (100,35), (200,18)])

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

    def test_legacy_snapshot_keeps_single_step_arp_after_reimport(self):
        import zipfile
        bundle = p.ROOT / "out/02-Zoom-Up/Zoom-Up-v154.vgms.zip"
        with zipfile.ZipFile(bundle) as archive:
            expected = archive.read("target.vgm")
        p.SONGS.pop("02")
        sid = p.import_music(bundle.read_bytes(), "Zoom Up", True)["id"]
        self.assertTrue(sid.startswith("u"))
        self.assertEqual(p.version_file(sid, p.history(sid)).read_bytes(), expected)

    def test_unmarked_snapshot_uses_embedded_vgm_to_recover_arp_behavior(self):
        import io
        import zipfile
        bundle = p.ROOT / "out/02-Zoom-Up/Zoom-Up-v154.vgms.zip"
        data = io.BytesIO()
        with zipfile.ZipFile(bundle) as src, zipfile.ZipFile(data, "w") as dst:
            saved = json.loads(src.read("project.json"))
            saved.pop("holdArp", None)
            saved["song"] = "unknown"
            saved["state"] = p.song_bank.expand(saved["state"])
            expected = src.read("target.vgm")
            dst.writestr("project.json", p.pack(saved))
            dst.writestr("source.vgm", src.read("source.vgm"))
            dst.writestr("target.vgm", expected)
        p.SONGS.pop("02")
        sid = p.import_music(data.getvalue(), "Legacy", True)["id"]
        h = p.history(sid)
        self.assertTrue(any(v.get("holdArp") is False for v in p.current(h)["voices"].values()))
        self.assertEqual(p.version_file(sid, h).read_bytes(), expected)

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

    def test_noise_library_round_trip_and_timing(self):
        import build_instruments as bank
        records = json.loads((bank.ROOT / "index.json").read_bytes())
        for path, voice in bank.noise_inputs():
            record, = [r for r in records if any(s["path"] == path for s in r["sources"])]
            loaded = bank.fui(bank.ROOT / record["file"])
            self.assertEqual(bank.signature(voice), bank.signature(loaded))
            self.assertEqual(loaded["macros"][0]["val"], record["volume"])
            self.assertEqual(loaded["macros"][1]["val"], record["arpeggio"])
            self.assertEqual(record["primeSilentTick"], bank.NOISE[path][1])
        sid, slot = "03", "ch6ins2"
        tick = bank.fui(bank.ROOT / "YM2413/WN Tick.fui")
        for enabled in (True, False):
            op = dict(op="voice", slot=slot, target=tick, primeSilentTick=enabled)
            p.action(sid, dict(revision=p.history(sid)["revision"], ops=[op]))
            view = p.snapshot(sid, p.history(sid))["view"]
            self.assertEqual(view["voices"][slot].get("primeSilentTick", False), enabled)
            hits = [n for n in view["channels"][5]["notes"] if n["slot"] == slot]
            self.assertTrue(hits)
            self.assertEqual(any("triggerStart" in n for n in hits), enabled)

    def test_target_variants_keep_the_source_score(self):
        sid = "03"
        base = p.initial()
        def lane(s):
            return p.view_for(p.build(sid, s))["channels"][5]["notes"]
        original = lane(base)
        parent = "ch6ins2"
        hit = next(n for n in original if n["slot"] == parent and n["start"] > 735)
        index = hit["index"]
        variant = dict(op="voice", slot="ch6ins99", variantOf=parent, noteIndices=[index],
                       primeSilentTick=True, target=dict(name="Tick-note:G3-noteoff:4",
                       opllPreset=6, macros={"0":{"val":[0,14,9,0]}, "1":{"val":[0,58,59]},
                                            "3":{"val":[6,4,4]}}))
        state = p.apply(sid, base, [variant])
        hits = lane(state)
        self.assertEqual(state["notes"], {})
        for a, b in zip(original, hits, strict=True):
            for field in ("start", "kc", "kf", "transpose"):
                self.assertEqual(a[field], b[field])
            self.assertEqual(b["slot"], variant["slot"] if a == hit else a["slot"])
        self.assertLessEqual(hits[index]["triggerStart"], hit["start"])
        self.assertGreaterEqual(hits[index]["triggerStart"], original[index-1]["end"])
        changed = p.apply(sid, state, [dict(op="voice", slot=variant["slot"],
                          target={"macros":{"1":{"val":[0,55,56]}}})])
        self.assertEqual(lane(changed), hits)
        self.assertNotEqual(p.build(sid, state).joinpath("target.vgm").read_bytes(),
                            p.build(sid, changed).joinpath("target.vgm").read_bytes())
        for bad in ([index,index], [next(n["index"] for n in original if n["slot"] != parent)]):
            with self.assertRaises(ValueError):
                p.build(sid, p.apply(sid, base, [dict(variant, noteIndices=bad)]))

    def test_split_voice_preserves_held_arpeggio_in_legacy_song(self):
        sid, parent = "02", "ch3ins1"
        state = p.apply(sid, p.initial(), [dict(op="voice", slot=parent,
            target={"name":"Bass", "opllPreset":14, "macros":{"1":{"val":[-12]}}})])
        original = p.build(sid, state)
        hits = p.view_for(original)["channels"][2]["notes"]
        indices = [n["index"] for n in hits if n["slot"] == parent and n["start"] < 44100]
        split = p.apply(sid, state, [dict(op="voice", slot="ch3ins99", variantOf=parent,
            noteIndices=indices, target={"name":"Intro Bass"})])
        self.assertTrue(split["voices"]["ch3ins99"]["holdArp"])
        self.assertEqual((original / "target.vgm").read_bytes(),
                         (p.build(sid, split) / "target.vgm").read_bytes())

    def test_open_gate_at_loop_seam_runs_macros_without_a_key_off(self):
        sid = "08"
        edit = dict(op="voice", slot="ch7ins1", target=dict(
            name="Pluck", opllPreset=10, macros={"3":{"val":[15,10]}}))
        original = p.apply(sid, p.initial(), [edit])
        fixed = p.apply(sid, original, [dict(edit, extendOpenGate=True)])
        def view(state):
            return p.view_for(p.build(sid, state))
        before = view(original)["channels"][6]["notes"][-1]
        after = view(fixed)["channels"][6]["notes"][-1]
        self.assertEqual(before["start"], before["end"])
        self.assertEqual(before["start"], after["start"])
        self.assertEqual(after["end"], view(fixed)["timeBase"]["totalSamples"])
        self.assertEqual(view(original)["timeBase"], view(fixed)["timeBase"])
        writes = [(at,r,v) for at,r,v in self.register_writes(fixed,sid) if at >= after["start"]]
        self.assertEqual({at:v >> 4 for at,r,v in writes if r == 0x36}[after["start"]+735], 10)
        self.assertFalse(any(r == 0x26 and not (v & 16) for _,r,v in writes))

    def test_phase_reset_does_not_skip_macros_on_the_next_attack(self):
        # Two White Noise hits on FM6. The first volume envelope has already
        # reached zero by the time the second note starts.
        edit = dict(op="voice", slot="ch6ins2", target=dict(
            name="White Noise", opllPreset=14, macros={
                "0": {"val": [15, 15, 15, 0, 0, 0], "linger": True},
                "3": {"val": [10, 11, 13, 11, 8, 11, 4]},
                "14": {"val": [0, 1, 0, 0]}}))
        state = p.apply("03", p.initial(), [edit])
        view = p.view_for(p.build("03", state))
        hits = [n for n in view["channels"][5]["notes"] if n["slot"] == "ch6ins2"]
        writes = [(t,r,v) for t,r,v in self.register_writes(state, "03") if r in (0x25, 0x35)]
        self.assertGreaterEqual(len(hits), 2)
        for hit in hits[:2]:
            start, end = hit["start"], hit["end"]
            levels = {t-start:v for t,r,v in writes if r == 0x35 and start <= t < end}
            self.assertEqual(levels[0] >> 4, 10)
            self.assertLess(levels[0] & 15, 15)
            self.assertEqual(levels[735] >> 4, 11)
            self.assertEqual(levels[2205] & 15, 15)
            gates = [(t-start, bool(v & 16)) for t,r,v in writes if r == 0x25 and start <= t <= end]
            self.assertEqual(gates, [(0, True), (735, False), (735, True), (end-start, False)])

    def test_fixed_hat_arp_saturates_without_folding_or_retriggering(self):
        def hats(offset):
            edit = dict(op="voice", slot="ch6ins1", target=dict(
                name="Hat-note:E8-noteoff:self", opllPreset=2, macros={
                    "0": {"val": [15, 13, 12, 10, 7, 1, 0]},
                    "1": {"val": [offset]}, "3": {"val": [13, 13]}}))
            state = p.apply("03", p.initial(), [edit])
            view = p.view_for(p.build("03", state))
            self.assertEqual(view["voices"]["ch6ins1"]["fixedMidi"], 112)
            hits = [n for n in view["channels"][5]["notes"] if n["slot"] == "ch6ins1"]
            self.assertTrue(hits)
            low, pitches = 0, []
            for t, r, v in self.register_writes(state, "03"):
                if r == 0x15:
                    low = v
                if r == 0x25 and v & 16 and any(n["start"] <= t < n["end"] for n in hits):
                    pitches.append((low | (v & 1) << 8) << ((v >> 1) & 7))
            self.assertEqual(len(pitches), len(hits))
            self.assertEqual(len(set(pitches)), 1)
            return pitches[0]
        self.assertLess(hats(0), hats(2))
        self.assertEqual(hats(12), 511 << 7)
        self.assertEqual(hats(24), 511 << 7)

    def test_single_arp_follows_bass_pitch_writes(self):
        def bass(offset):
            edit = dict(op="voice", slot="ch5ins1", target=dict(
                name="Bass", opllPreset=14, macros={"1": {"val": [offset]}}))
            state = p.apply("03", p.initial(), [edit])
            self.assertTrue(state["voices"]["ch5ins1"]["holdArp"])
            low = 0
            pitches = {}
            for t, r, v in self.register_writes(state, "03"):
                if t > 14000:
                    break
                if r == 0x14:
                    low = v
                if r == 0x24 and v & 16:
                    pitches[t] = (low | (v & 1) << 8) << ((v >> 1) & 7)
            return pitches
        upper, lower = bass(-12), bass(-24)
        self.assertGreater(len(upper), 3)
        self.assertEqual(upper.keys(), lower.keys())
        for t in upper:
            self.assertAlmostEqual(upper[t], lower[t]*2, delta=1)

    def test_editor_carrier_level_and_sustain_reach_the_register_stream(self):
        slot = "ch1ins1"
        original = p.view_for(p.build("01", p.initial()))["voices"][slot]["target"]
        first = next(n for n in p.view_for(p.build("01", p.initial()))["channels"][0]["notes"]
                     if n["slot"] == slot)["start"]
        for macro in ([], [15]):
            target = dict(opllPreset=7, alg=1, name="Trumpet-vol:12",
                          op={"1": {"tl": 2}}, macros={str(i): {"val": []}
                                                      for i in range(len(original["macros"]))})
            target["macros"]["0"]["val"] = macro
            state = p.apply("01", p.initial(), [
                dict(op="voice", slot=slot, target=target),
                dict(op="add", channel=9, slot=slot, start=100, end=4510, midi=67, volume=12)])
            writes = list(self.register_writes(state))
            for at, channel in [(first, 0), (100, 8)]:
                regs = {reg: val for time, reg, val in writes if time == at}
                self.assertEqual(regs[0x30 + channel], 0x75)
                self.assertEqual(regs[0x20 + channel] & 0x30, 0x30)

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
