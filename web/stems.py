"""Stream time-aligned stereo lanes from libvgm and reuse completed renders."""
import contextlib
import struct
import subprocess
import tempfile
import threading
from functools import lru_cache

import project as p

LIMIT = 1024**3
LOCKS = {mode: threading.Lock() for mode in ("source", "target")}


@lru_cache(maxsize=8)
def _events(path, stamp, engine, build):
    with tempfile.TemporaryDirectory(dir=p.CACHE) as tmp:
        output = p.Path(tmp)/"events.bin"
        p.run(engine, path.relative_to(p.ROOT), output.relative_to(p.ROOT))
        return output.read_bytes()


def live_trace(sid, h, version, mode="target"):
    p.check(mode in ("source", "target", "proposal"), "Bad chip selection")
    engine = p.BIN/"live_trace.exe"
    p.check(engine.is_file(), "Build live_trace to enable real-time playback")
    if mode == "proposal":
        p.check("proposal" in h, "No pending proposal")
        path = p.build(sid, h["proposal"]["state"]) / "target.vgm"
    else:
        path = p.SONGS[sid] if mode == "source" else p.version_file(sid, h, version)
    return _events(path, path.stat().st_mtime_ns, engine, engine.stat().st_mtime_ns)


def trim(directory):
    files = []
    for path in directory.glob("*.pcm"):
        with contextlib.suppress(OSError):
            info = path.stat()
            files.append((info.st_mtime_ns, info.st_size, path))
    used = 0
    for _, size, path in sorted(files, reverse=True):
        used += size
        if used > LIMIT:
            with contextlib.suppress(OSError):
                path.unlink()


def packets(path, lanes):
    # Header: total frames. Each packet: frame count, then one S16 stereo
    # block per lane. No end marker is required once all frames have arrived.
    children = []
    try:
        for i in range(lanes):
            children.append(subprocess.Popen(
                [p.BIN/"studio.exe", "stream", path, str(511 ^ (1 << i))],
                cwd=p.ROOT, env=p.ENV, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL,
                creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0)))
        headers = [child.stdout.read(4) for child in children]
        p.check(len(headers[0]) == 4 and len(set(headers)) == 1, "Cannot start stem renderer")
        yield headers[0]
        remaining, = struct.unpack("<I", headers[0])
        size = p.RATE
        while remaining:
            count = min(size, remaining)
            yield struct.pack("<I", count)
            for child in children:
                block = child.stdout.read(count*4)
                p.check(len(block) == count*4, "Incomplete audio render")
                yield block
            remaining -= count
            size = min(3*p.RATE, 2*size)
        p.check(all(child.wait(timeout=5) == 0 for child in children), "Audio renderer failed")
    finally:
        for child in children:
            if child.poll() is None:
                child.kill()
            child.stdout.close()
            child.wait()


def location(sid, h, mode, version):
    p.check(mode in LOCKS, "Invalid chip")
    path = p.SONGS[sid] if mode == "source" else p.version_file(sid, h, version)
    directory = p.CACHE/"stems"
    directory.mkdir(exist_ok=True, parents=True)
    stamp = (p.BIN/"studio.exe").stat().st_mtime_ns
    key = p.digest(path.read_bytes()+f"pcm1-{mode}-{stamp}".encode())
    return path, directory/(key+".pcm")


def window(sid, h, mode, version, at):
    """Read a short packet at the playhead without waiting behind a full stream."""
    _, cache = location(sid, h, mode, version)
    lanes = 8 if mode == "source" else 9
    try:
        f = cache.open("rb")
    except FileNotFoundError:
        return b""
    with f:
        total, = struct.unpack("<I", f.read(4))
        if at >= total:
            return b""
        end = min(at + 8*p.RATE, total)
        blocks = [bytearray() for _ in range(lanes)]
        pos = 0
        while pos < end:
            count, = struct.unpack("<I", f.read(4))
            p.check(0 < count <= total-pos, "Invalid cached audio packet")
            base = f.tell()
            lo, hi = max(at-pos, 0), min(end-pos, count)
            if hi > lo:
                for i, block in enumerate(blocks):
                    f.seek(base + (i*count+lo)*4)
                    block.extend(f.read((hi-lo)*4))
            f.seek(base + lanes*count*4)
            pos += count
        return struct.pack("<II", total, end-at) + b"".join(blocks)


def stream(sid, h, mode, version):
    path, cache = location(sid, h, mode, version)
    directory = cache.parent
    with LOCKS[mode]:
        if cache.exists():
            cache.touch()
            with cache.open("rb") as f:
                while data := f.read(256*1024):
                    yield data
            return
        with tempfile.TemporaryDirectory(dir=directory) as tmp:
            result = p.Path(tmp)/"render"
            with result.open("wb") as out, contextlib.closing(packets(path, 8 if mode == "source" else 9)) as parts:
                for block in parts:
                    yield block
                    out.write(block)
            if result.stat().st_size <= LIMIT:
                result.replace(cache)
                trim(directory)
