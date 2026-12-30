"""Read-only SoundFont table helpers adapted from the local FM Patch Lab."""
import hashlib
import mmap
import struct


def chunks(buf, start, end):
    while start + 8 <= end:
        tag, size = struct.unpack_from("<4sI", buf, start)
        start += 8
        assert start + size <= end
        yield tag, start, start + size
        start += size + size % 2


def read(path):
    with path.open("rb") as f, mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ) as b:
        assert b[:4] == b"RIFF" and b[8:12] == b"sfbk"
        digest = hashlib.sha256(b).hexdigest()
        for tag, p, q in chunks(b, 12, len(b)):
            if tag == b"LIST" and b[p:p+4] == b"pdta":
                raw = {t.decode(): b[i:j] for t, i, j in chunks(b, p+4, q)}
            if tag == b"LIST" and b[p:p+4] == b"sdta":
                frames = next((j-i)//2 for t, i, j in chunks(b, p+4, q) if t == b"smpl")
    formats = dict(phdr="20sHHHIII", inst="20sH", shdr="20sIIIIIBbHH",
                   pbag="HH", ibag="HH", pgen="HH", igen="HH")
    tables = {k: list(struct.iter_unpack("<"+v, raw[k])) for k, v in formats.items()}
    return tables, digest, frames


def name(b):
    return b.partition(b"\0")[0].decode("cp1252", errors="replace").strip()


def zones(t, kind, i):
    h, idx, link = ("phdr", 3, 41) if kind == "p" else ("inst", 1, 53)
    bags, gens = t[kind+"bag"], t[kind+"gen"]
    glob = {}
    for j in range(t[h][i][idx], t[h][i+1][idx]):
        g = dict(gens[bags[j][0]:bags[j+1][0]])
        if link not in g:
            if j == t[h][i][idx]:
                glob = g
            continue
        # A local value overrides its global value at the same level.
        g = glob | g
        def span(op):
            value = g.get(op, 0x7f00)
            return [value & 255, value >> 8]
        yield g[link], dict(bag=j, key=span(43), vel=span(44), gen=g)
