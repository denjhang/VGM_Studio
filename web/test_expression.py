"""Check pitch classification and edits on temporary copies of the project state."""
import json
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import patch

import expression
import logview
import project as p


def block(start, end, *writes):
    return dict(startSample=start, endSample=end, segments=[
        dict(atSample=t, regs=[dict(reg=reg, val=val)]) for t, reg, val in writes])


def channel(*blocks):
    return dict(index=0, notes=blocks, orphans=[dict(atSample=0, regs=[dict(reg=40, val=56)])])


class ExpressionTests(unittest.TestCase):
    def test_gate_and_legato(self):
        # A repeated gate stays on. Off/on at a single timestamp is a new attack.
        lane = channel(block(0, 5000, (0,8,120), (2000,8,120)),
                       block(5000, 10000, (5000,40,57), (10000,8,0)),
                       block(10000, 16000, (10000,8,120), (16000,8,0)))
        groups = expression._read(lane, 44100)
        self.assertEqual([g["attack"] for g in groups.values()], [True, False, True])
        self.assertEqual([g["pitch"] for g in groups.values()], [67, 68, 68])
        self.assertFalse(any("effects" in g for g in groups.values()))

    def test_kf_kc_serialization(self):
        lane = channel(block(0, 5010, (0,8,120), (5008,48,240)),
                       block(5010, 12000, (5010,40,54), (12000,8,0)))
        group = expression._read(lane, 44100)[0]
        self.assertEqual(group["count"], 2)
        self.assertEqual(group["curve"], [[0,0], [5008,-6.25]])
        self.assertEqual(group["effects"][0]["type"], "pitch")

    def test_held_key_at_loop_boundary(self):
        lane = channel(block(0, 0, (0,8,120), (3500,48,64)))
        doc = dict(timeBase=dict(sampleRate=44100,totalSamples=4000), channels=[lane])
        raw = dict(timeBase=dict(totalSamples=2000), channels=[dict(notes=[
            dict(index=0,transpose=0,baseStart=0,baseEnd=0,start=0,end=0)])])
        n = expression.musical_view(raw, expression.analyze(doc))["channels"][0]["notes"][0]
        self.assertEqual((n["baseEnd"],n["end"]),(4000,2000))
        self.assertEqual(n["curve"][-1],[3500,25])
        self.assertEqual(raw["channels"][0]["notes"][0]["end"],0)

    def test_bends_slides_and_uncertainty(self):
        def labels(pitches, length=18000):
            return [e["type"] for e in expression.classify(
                [(i*1000, p) for i,p in enumerate(pitches)], length)]
        self.assertEqual(labels([0]), [])
        self.assertEqual(labels([0,3,6,1]), ["pitch"])
        self.assertEqual(labels([0,90,0,90,0,90,0,90,0]), ["pitch"])
        self.assertEqual(labels([0,40,90,135,200]), ["slide"])
        self.assertEqual(labels([0,-40,-90,-135,-200]), ["slide"])
        self.assertEqual(labels([0,25,50,75,100], 4100), ["bend"])
        self.assertEqual(labels([0,30,80,120,80,40,0]), ["bend"])
        self.assertEqual(labels([0,25,0,-25,0]), ["bend"])

    def test_delayed_vibrato_after_slide(self):
        points = [(0,0),(800,25),(1600,50),(2400,75),(3200,100)]
        wave = [110,120,110,100,90,80,90,100]*4
        points.extend((10000+i*900,p) for i,p in enumerate(wave))
        fx = expression.classify(points,39000)
        self.assertEqual([f["type"] for f in fx], ["slide", "vibrato"])
        self.assertEqual(fx[1]["depthCents"], 20)
        self.assertAlmostEqual(fx[1]["rateHz"], 6.125)
        self.assertEqual(fx[1]["start"], 10000)

    def test_arsys_logo(self):
        v = p.snapshot("01", {"cursor":0, "revision":0, "items":[dict(label="test", state=p.initial())]})
        lanes = v["view"]["channels"][:8]
        self.assertEqual([len(c["notes"]) for c in lanes], [14,14,18,14,14,16,14,14])
        self.assertEqual(sum(len(n.get("parts",[0])) for c in lanes for n in c["notes"]), 273)
        for i, lane in enumerate(lanes):
            notes = lane["notes"]
            self.assertTrue(all(n["attack"] for n in notes))
            self.assertFalse(any(n.get("effects") for n in notes[:-1]))
            last = notes[-1]
            self.assertEqual(len(last["effects"]), 1)
            fx = last["effects"][0]
            self.assertEqual(fx["type"], "vibrato")
            self.assertAlmostEqual(fx["rateHz"], 5 if i==5 else 6, delta=.03)
            self.assertLess(max(abs(p) for _,p in last["curve"]), 37)
        tail = lanes[0]["notes"][-1]
        self.assertEqual((tail["pitch"],tail["baseStart"],tail["baseEnd"]), (67,140685,240929))
        self.assertEqual(tail["effects"][0]["start"],30486)
        self.assertAlmostEqual(tail["effects"][0]["depthCents"],35.16,delta=.01)
        self.assertEqual(len(p.view_for(p.build("01",p.initial()))["channels"][0]["notes"]), 33)

    def test_volume_curve_follows_one_vibrato_without_splitting_it(self):
        def tail(state):
            view = p.view_for(p.build("01", state))
            return expression.musical_view(view, p.analysis("01")[1])["channels"][0]["notes"][-1]

        def edit(state, **changes):
            return p.apply("01", state, [dict(op="note", key="1:13", set=changes)])

        base = p.initial()
        original = tail(base)
        blocks = p.view_for(p.build("01", base))["channels"][0]["notes"]
        at = blocks[original["parts"][3]]["baseStart"] - original["baseStart"]
        points = [[0, 13], [at, 10]]
        state = edit(base, volumeCurve=points)
        self.assertEqual(tail(state)["volumeCurve"], points)
        for field in ("parts", "curve", "effects", "pitch", "baseStart", "baseEnd"):
            self.assertEqual(tail(state)[field], original[field])
        self.assertEqual(tail(edit(state, volume=12))["volumeCurve"], [[0, 12], [at, 9]])
        self.assertNotIn("volumeCurve", tail(edit(state, volumeCurve=[[0, 13]])))
        for bad in ([], [[1, 10]], [[0, 16]], [[0, 12], [1, 10]], [[0, 12], [0, 10]]):
            with self.assertRaises(ValueError):
                edit(base, volumeCurve=bad)

    def test_edit_whole_note_and_restore(self):
        with TemporaryDirectory() as tmp, patch.object(p,"SAVE",Path(tmp)):
            def tail():
                return p.snapshot("01",p.history("01"))["view"]["channels"][0]["notes"][-1]
            def edit(change):
                p.action("01", dict(revision=p.history("01")["revision"],
                                    ops=[dict(op="note", key="1:13", set=change)]))
            original = tail()
            edit(dict(start=140785, end=241029, transpose=2, volume=8))
            moved = tail()
            self.assertEqual(moved["curve"], original["curve"])
            self.assertEqual(moved["pitch"],69)
            state = p.current(p.history("01"))
            self.assertEqual(len(state["notes"]),20)
            self.assertTrue(all(e["transpose"]==2 and e["volume"]==8 for e in state["notes"].values()))
            edit(dict(end=190907))
            resized = tail()
            self.assertEqual(resized["baseEnd"], 190907)
            self.assertAlmostEqual(resized["effects"][0]["rateHz"], 12.02, delta=.02)
            self.assertEqual(resized["effects"][0]["start"], 15243)
            edit(dict(deleted=True))
            self.assertEqual(tail()["index"], 12)
            p.action("01",dict(revision=3, mode="undo"))
            self.assertEqual(tail(),resized)

    def test_snap_anchor_and_fractional_spacing(self):
        sid = "01"
        timing, groups = p.analysis(sid)
        step = timing["beatSamples"]/timing["fineSubdivision"]
        anchor = timing["origin"]
        raw = p.view_for(p.build(sid,p.initial()))
        before = expression.musical_view(raw,groups)
        keys = [k for k in p.note_table(before) if not k.startswith("9:")]
        state = p.apply(sid,p.initial(),[dict(op="quantize",keys=keys,step=step,anchor=anchor)])
        after = expression.musical_view(p.view_for(p.build(sid,state)),groups)
        self.assertEqual(len(p.note_table(after)),len(keys))
        old = p.note_table(before)["1:13"]
        new = p.note_table(after)["1:13"]
        self.assertEqual(new["baseStart"],round(anchor+7*timing["beatSamples"]))
        self.assertEqual(new["curve"],old["curve"])
        self.assertEqual(new["effects"],old["effects"])

    def test_overlap_cannot_split_vibrato(self):
        with self.assertRaisesRegex(ValueError, "pitch curve"):
            p.apply("01", p.initial(), [dict(op="note", key="1:0",
                                           set=dict(start=181000, end=182000))])

    @unittest.skipUnless(logview.ENGINE.is_file(), "libvgm event reader not built")
    def test_exported_register_gates(self):
        # Check the actual OPLL stream, independently of the displayed note count.
        sid = "01"
        timing, groups = p.analysis(sid)
        raw = p.view_for(p.build(sid,p.initial()))
        notes = p.note_table(expression.musical_view(raw,groups))
        ops = [dict(op="quantize", keys=list(notes), anchor=timing["origin"],
                    step=timing["beatSamples"]/timing["fineSubdivision"]),
               dict(op="note",key="1:13",set={"transpose":1})]
        for state in (p.initial(), p.apply(sid,p.initial(),ops)):
            with TemporaryDirectory(dir=p.CACHE) as tmp:
                trace = Path(tmp)/"trace.json"
                music = p.build(sid,state)/"target.vgm"
                p.run(logview.ENGINE, music.relative_to(p.ROOT), trace.relative_to(p.ROOT))
                events = json.loads(trace.read_bytes())["events"]
            counts, held = [0]*9, [False]*9
            for _, _, _, reg, val, _ in events:
                if 0x20 <= reg <= 0x28:
                    ch = reg-0x20
                    down = bool(val & 0x10)
                    counts[ch] += int(down and not held[ch])
                    held[ch] = down
            self.assertEqual(counts, [14,14,18,14,14,16,14,14,0])
            self.assertFalse(any(held))

    def test_original_clock_at_noninteger_speed(self):
        state = dict(p.initial(), tempo=2.75)
        v = p.snapshot("01", {"cursor":0, "revision":0, "items":[dict(label="test", state=state)]})
        self.assertEqual(v["timing"]["timeBase"]["totalSamples"],251057)
        n = v["view"]["channels"][0]["notes"][-1]
        self.assertEqual(n["baseStart"],140685)
        self.assertEqual(n["start"],round(140685/2.75))


if __name__ == "__main__":
    unittest.main()
