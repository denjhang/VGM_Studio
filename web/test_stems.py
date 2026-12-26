"""Check progressive playback against the standalone libvgm render."""
from pathlib import Path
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

    def test_cancel_discards_partial_render(self):
        stream = stems.stream("01", {}, "source", None)
        next(stream)
        stream.close()
        self.assertEqual(list((p.CACHE/"stems").iterdir()), [])
        self.assertFalse(stems.LOCKS["source"].locked())
