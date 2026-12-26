"""Stream time-aligned stereo lanes from libvgm and reuse completed renders."""
import contextlib
import struct
import subprocess
import tempfile
import threading

import project as p

LIMIT = 1024**3
LOCKS = {mode: threading.Lock() for mode in ("source", "target")}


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


def stream(sid, h, mode, version):
    p.check(mode in LOCKS, "Invalid chip")
    path = p.SONGS[sid] if mode == "source" else p.version_file(sid, h, version)
    directory = p.CACHE/"stems"
    directory.mkdir(exist_ok=True, parents=True)
    stamp = (p.BIN/"studio.exe").stat().st_mtime_ns
    key = p.digest(path.read_bytes()+f"pcm1-{mode}-{stamp}".encode())
    cache = directory/(key+".pcm")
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
