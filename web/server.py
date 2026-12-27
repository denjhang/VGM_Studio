"""Single-user local server. Run python web/server.py --open."""
import argparse
from contextlib import closing
import webbrowser
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import parse_qs, urlsplit

from project import (ROOT, SONGS, CACHE, HOST, import_music, Conflict, action, build,
                     bundle, check, cli, current, gzip, read_history, integer, json, metadata,
                     pack, read_gz, render, run, snapshot, source_zip, status, tempfile,
                     Path, subprocess, validate_voice, version_file)

STATIC = {"index.html", "style.css", "app.js", "instrument.css", "instrument.js",
          "favicon.png", "logo-a.png", "logo-b.png", "logo-c.png", "logo-d.png",
          "opll.js", "opll.wasm", "emu2413-LICENSE.txt", "live_opll.wasm", "live_opm.wasm",
          "live-core.js", "live.js", "live-worker.js", "live-worklet.js",
          "libvgm.js", "libvgm.wasm", "libvgm-worker.js", "libvgm-core.js", "session.js",
          "roll.js", "audio.js", "composer.js", "composer.css", "logview.js", "logview.css",
          "toolbox.js", "toolbox.css", "catalog.js", "dock.js"}
selection = {}
TYPES = {".html": "text/html; charset=utf-8", ".css": "text/css", ".js": "text/javascript",
         ".wasm": "application/wasm", ".txt": "text/plain; charset=utf-8", ".png": "image/png"}


def instrument(path, data):
    with tempfile.TemporaryDirectory(dir=CACHE) as tmp:
        d = Path(tmp).relative_to(ROOT)
        fui, code, wav = d / "ins.fui", d / "voice.json", d / "note.wav"
        if path == "decode":
            check(8 <= len(data) <= 262144, "Invalid instrument file size")
            fui.write_bytes(data)
            cli("decode", fui, code)
            return code.read_bytes(), "application/json"
        req = json.loads(data)
        v = req["voice"]
        validate_voice(v, v["type"])
        code.write_bytes(pack(v))
        if path == "audition-trace":
            midi = integer(req.get("midi", 69), 0, 127)
            rate = integer(round(req.get("hz", 60)), 1, 1000)
            trace = d / "key.bin"
            cli("audition-trace", code, trace, midi, rate)
            return trace.read_bytes(), "application/octet-stream"
        if path == "encode" or HOST.exists():
            cli("encode", code, fui)
            if path == "encode":
                return fui.read_bytes(), "application/octet-stream"
        midi = integer(req.get("midi", 69), 0, 127)
        if HOST.exists():
            run(HOST, fui, wav, midi, 650, 60)
        else:
            cli("audition", code, wav, midi)
        return wav.read_bytes(), "audio/wav"


class Handler(BaseHTTPRequestHandler):
    def log_message(self, fmt, *args):
        if getattr(self.server, "verbose", False):
            super().log_message(fmt, *args)

    def send(self, body, mime="application/json", code=200, name=None):
        if not isinstance(body, bytes):
            body = pack(body)
        self.send_response(code)
        if len(body) > 2048 and mime.startswith(("application/json", "text/")) and "gzip" in self.headers.get("Accept-Encoding", ""):
            body = gzip.compress(body, compresslevel=2, mtime=0)
            self.send_header("Content-Encoding", "gzip")
        self.send_header("Content-Type", mime)
        self.send_header("Cache-Control", "no-store")
        self.send_header("Content-Length", str(len(body)))
        self.send_header("X-Content-Type-Options", "nosniff")
        self.send_header("Content-Security-Policy", "default-src 'self'; script-src 'self' 'wasm-unsafe-eval'; style-src 'self' 'unsafe-inline'; media-src 'self' blob:; img-src 'self' data:; frame-ancestors 'none'")
        if name:
            self.send_header("Content-Disposition", f'attachment; filename="{name}"')
        self.end_headers()
        self.wfile.write(body)

    def dispatch(self):
        host = self.headers.get("Host", "")
        check(host in {f"{h}:{self.server.server_port}" for h in ("localhost", "127.0.0.1")})
        check(self.headers.get("Origin", "http://"+host) == "http://"+host)
        url = urlsplit(self.path)
        path = url.path.lstrip("/") or "index.html"
        query = {k: v[-1] for k, v in parse_qs(url.query).items()}
        if path in STATIC:
            f = ROOT / "web" / path
            return self.send(f.read_bytes(), TYPES[f.suffix])
        if not path.startswith("api/"):
            return self.send({"error": "Resource not found"}, code=404)
        api = path[4:]
        if api == "instruments":
            bank = ROOT / "instruments"
            catalog = json.loads((bank / "index.json").read_bytes())
            if "file" not in query:
                return self.send(catalog)
            selected = query["file"]
            check(any(item["file"] == selected for item in catalog), "Unknown library instrument")
            path = (bank / selected).resolve()
            check(path.is_relative_to(bank.resolve()) and path.suffix == ".fui")
            return self.send(*instrument("decode", path.read_bytes()))
        if api == "songs":
            return self.send([metadata(i) for i in list(SONGS)])
        if api == "selection":
            return self.send(selection)
        body = b""
        if self.command == "POST":
            check(self.headers.get_content_type() in ("application/json", "application/octet-stream"))
            length = integer(int(self.headers["Content-Length"]), 1, 32*1024*1024)
            body = self.rfile.read(length)
            if api in ("decode", "encode", "audition", "audition-trace"):
                return self.send(*instrument(api, body))
            if api == "import":
                return self.send(import_music(body, query.get("name","Imported song"), query.get("kind")=="zip"))
        if api.startswith("tools/"):
            from toolbox import request
            return self.send(*request(api[6:], query, body))
        if api.startswith("log/"):
            from logview import request
            return self.send(*request(api[4:], query, body))
        if api.startswith("compose/"):
            from composition import request
            return self.send(*request(api[8:], query, body))
        sid = query.get("id")
        check(sid in SONGS, "Unknown song")
        if api == "action" and body:
            return self.send(action(sid, json.loads(body)))
        h = read_history(sid)
        version = int(query["version"]) if "version" in query else None
        if "revision" in query and int(query["revision"]) != h["revision"]:
            raise Conflict("Project revision changed")
        if api == "status":
            if body and len(body) <= 131072:
                selection.update(json.loads(body))
            return self.send(status(sid, h))
        if api == "song":
            return self.send(snapshot(sid, h, version))
        if api == "live":
            import stems
            data = stems.live_trace(sid, h, version, query.get("mode", "target"))
            return self.send(data, "application/octet-stream")
        if api == "stems":
            import stems
            if "at" in query:
                at = integer(int(query["at"]), 0, 2**31-1)
                data = stems.window(sid, h, query["mode"], version, at)
                return self.send(data, "application/octet-stream", code=200 if data else 204)
            with closing(stems.stream(sid, h, query["mode"], version)) as blocks:
                first = next(blocks)
                self.send_response(200)
                self.send_header("Content-Type", "application/octet-stream")
                self.send_header("Cache-Control", "no-store")
                self.send_header("Connection", "close")
                self.end_headers()
                self.close_connection = True
                self.wfile.write(first)
                try:
                    for block in blocks:
                        self.wfile.write(block)
                except (OSError, ValueError, subprocess.SubprocessError):
                    # The receiver detects truncation from the frame count.
                    return
                return
        if api == "audio":
            return self.send(render(sid, h, query["mode"], int(query.get("mask", "0")), version), "audio/wav")
        if api == "raw":
            doc = read_gz(source_zip(sid))
            ch = doc["channels"][integer(int(query["ch"]), 1, 8)-1]
            return self.send(ch["notes"][integer(int(query["i"]), 0, len(ch["notes"])-1)])
        if api == "export":
            kind = query.get("kind")
            if kind == "json":
                return self.send(source_zip(sid).read_bytes(), "application/gzip", name=sid+".song.json.gz")
            if kind == "project":
                return self.send(bundle(sid, h, version), "application/zip", name=sid+".vgms.zip")
            suffix = f"-v{version}" if version is not None else ""
            return self.send(version_file(sid, h, version).read_bytes(),
                             "application/octet-stream", name=sid+"-YM2413"+suffix+".vgm")
        return self.send({"error": "Unknown endpoint"}, code=404)

    def do_GET(self):
        try:
            self.dispatch()
        except (BrokenPipeError, ConnectionResetError, ConnectionAbortedError):
            pass
        except Conflict as e:
            self.send({"error": str(e)}, code=409)
        except (KeyError, TypeError, ValueError, IndexError, OSError, subprocess.SubprocessError, StopIteration) as e:
            self.send({"error": str(e) or "Invalid parameter"}, code=400)
        except Exception as e:
            import traceback
            traceback.print_exc()
            self.send({"error": str(e)}, code=500)

    do_POST = do_GET


if __name__ == "__main__":
    p = argparse.ArgumentParser()
    p.add_argument("--open", action="store_true")
    p.add_argument("--port", type=int, default=8732)
    p.add_argument("--verbose", action="store_true")
    args = p.parse_args()
    CACHE.mkdir(parents=True, exist_ok=True)
    server = ThreadingHTTPServer(("127.0.0.1", args.port), Handler)
    server.verbose = args.verbose
    url = f"http://127.0.0.1:{args.port}/"
    print("VGM Studio", url, flush=True)
    if args.open:
        webbrowser.open(url)
    server.serve_forever()
