"""Check progressive playback against the standalone libvgm render."""
from pathlib import Path
import shutil
import struct
import tempfile
import unittest
from unittest.mock import patch

import project as p
import stems


class StemTests(unittest.TestCase):
    def setUp(self):
        root = self.enterContext(tempfile.TemporaryDirectory())
        self.enterContext(patch.object(p, "CACHE", Path(root)))

    def test_render_and_replay(self):
        data = b"".join(stems.stream("01", {}, "source", None))
        length, = struct.unpack_from("<I", data)
        self.assertEqual(struct.unpack_from("<I", data, 4)[0], p.RATE)
        pos = 4
        fm1 = bytearray()
        while pos < len(data):
            count, = struct.unpack_from("<I", data, pos)
            self.assertGreater(count, 0)
            pos += 4
            fm1.extend(data[pos:pos+4*count])
            pos += 8*4*count
        self.assertEqual(pos, len(data))
        self.assertEqual(len(fm1), length*4)
        self.assertEqual(fm1, p.render("01", {}, "source", 510)[44:])
        with patch.object(stems, "packets", side_effect=AssertionError):
            self.assertEqual(data, b"".join(stems.stream("01", {}, "source", None)))
        # Start inside the first packet and span all remaining packet boundaries.
        at = p.RATE-101
        with stems.LOCKS["source"]:
            window = stems.window("01", {}, "source", None, at)
        self.assertEqual(struct.unpack_from("<II",window), (length, length-at))
        self.assertEqual(window[8:8+4*(length-at)], fm1[at*4:])
        self.assertEqual(len(window), 8+8*4*(length-at))
        self.assertEqual(stems.window("01", {}, "source", None, length), b"")

    @unittest.skipUnless(shutil.which("node") and (p.BIN/"live_trace.exe").is_file(), "Live preview tools required")
    def test_live_opll_matches_native_voice(self):
        # Exercise the same C++ event reader and WASM as the browser.
        with tempfile.TemporaryDirectory(dir=p.ROOT/".work") as tmp, patch.object(p, "CACHE", Path(tmp)):
            h = p.history("01")
            events = stems.live_trace("01", h, None)
            self.assertEqual(events[:4], b"OPL1")
            (Path(tmp)/"trace").write_bytes(events)
            script = """
                import fs from 'node:fs'
                import {Chip} from './web/live-core.js'
                const data=fs.readFileSync(process.argv[1])
                const module=new WebAssembly.Module(fs.readFileSync('web/live_opll.wasm'))
                const chip=new Chip(module,new Uint32Array(data.buffer,data.byteOffset,data.length/4))
                const out=new Int16Array(chip.end)
                while(chip.pos<chip.end){
                  const p=chip.pos,n=Math.min(128,chip.end-p)
                  chip.render(n)
                  for(let i=0;i<n;i++)out[p+i]=chip.out[i]*32768
                }
                fs.writeFileSync(process.argv[2],out)
            """
            p.run(shutil.which("node"), "--input-type=module", "-e", script, Path(tmp)/"trace", Path(tmp)/"fm1")
            pcm = p.render("01", h, "target", 510)[44:]
            mono = (Path(tmp)/"fm1").read_bytes()
            self.assertTrue(any(mono))
            self.assertTrue(mono[0::2] == pcm[0::4] and mono[1::2] == pcm[1::4])

    def test_cancel_discards_partial_render(self):
        stream = stems.stream("01", {}, "source", None)
        next(stream)
        stream.close()
        self.assertEqual(list((p.CACHE/"stems").iterdir()), [])
        self.assertFalse(stems.LOCKS["source"].locked())
