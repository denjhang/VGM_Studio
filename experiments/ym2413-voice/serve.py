"""Local listening page and one-at-a-time WAV encoder. Run python serve.py."""
import argparse
from base64 import b64encode
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
from pathlib import Path
import re
import tempfile
from threading import Lock
from urllib.parse import parse_qs, unquote
import wave

ROOT = Path(__file__).resolve().parent
STATIC = {'index.html', 'app.js', 'style.css', 'results.json', 'README.md', 'probe-results.json'}
TYPES = {'.html': 'text/html; charset=utf-8', '.js': 'text/javascript; charset=utf-8',
         '.css': 'text/css; charset=utf-8', '.md': 'text/markdown; charset=utf-8',
         '.json': 'application/json', '.png': 'image/png', '.wav': 'audio/wav',
         '.vgm': 'application/octet-stream', '.vgz': 'application/gzip'}
LIMIT = 10 * 1024 * 1024
BUSY = Lock()
MIN_HZ, MAX_HZ = 45, 400
MODES = ('fit', 'flat', 'detail', 'harmonic', 'sine', 'flow', 'refine', 'clear')


def encode(body, hz, lanes, mode):
    scratch = ROOT / '.temp'
    scratch.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='upload-', dir=scratch) as tmp:
        path, base = Path(tmp) / 'input.wav', Path(tmp) / 'voice'
        path.write_bytes(body)
        try:
            with wave.open(str(path), 'rb') as source:
                frames, rate = source.getnframes(), source.getframerate()
                if not frames or not 4000 <= rate <= 384000:
                    return 422, {'error': 'Use a nonempty WAV at 4 to 384 kHz.'}
                if frames > 12 * rate:
                    return 413, {'error': 'Choose a recording of 12 seconds or less.'}
                if len(source.readframes(frames)) != frames * source.getnchannels() * source.getsampwidth():
                    return 422, {'error': 'The WAV file is incomplete.'}
        except (wave.Error, EOFError, RuntimeError):
            return 422, {'error': 'Use an uncompressed WAV file, preferably 16-bit PCM.'}

        # Load the scientific dependencies only when encoding is requested.
        try:
            if mode in ('clear','refine'):
                import clarity
                audit = clarity.encode(path, base, hz, lanes, mode)
            elif mode == 'flow':
                import flow
                audit = flow.encode(path, base, hz, lanes)
            else:
                import wavefit
                audit = wavefit.encode(path, base, hz, lanes, mode, start='short')
        except ValueError as exc:
            return 422, {'error': str(exc)}
        result = {'audit': audit}
        for ext in ('wav', 'vgm', 'vgz'):
            result[ext] = b64encode(base.with_suffix('.' + ext).read_bytes()).decode('ascii')
        return 200, result


class Handler(BaseHTTPRequestHandler):
    timeout = 20

    def send(self, status, body, mime='application/json', **headers):
        if isinstance(body, dict):
            body = json.dumps(body, allow_nan=False, separators=(',', ':')).encode()
        self.send_response(status)
        self.send_header('Content-Type', mime)
        self.send_header('Content-Length', str(len(body)))
        self.send_header('Cache-Control', 'no-store')
        self.send_header('X-Content-Type-Options', 'nosniff')
        self.send_header('Cross-Origin-Resource-Policy', 'same-origin')
        self.send_header('X-Frame-Options', 'DENY')
        for name, value in headers.items():
            self.send_header(name, value)
        self.end_headers()
        if self.command != 'HEAD':
            self.wfile.write(body)

    def error(self, code, message):
        self.send(code, {'error': message})

    def local(self):
        host = self.headers.get('Host', '')
        port = self.server.server_port
        if (host not in (f'127.0.0.1:{port}', f'localhost:{port}') or
                len(self.headers.get_all('Host', [])) != 1 or
                self.headers.get_all('Origin', []) not in ([], ['http://' + host])):
            self.error(403, 'Use this local server directly.')
            return False
        return True

    def do_GET(self):
        if not self.local():
            return
        name = unquote(self.path.partition('?')[0]).removeprefix('/') or 'index.html'
        if name == 'capabilities.json':
            return self.send(200, {'flow': True, 'min_hz': MIN_HZ, 'max_hz': MAX_HZ, 'modes': MODES})
        if name not in STATIC and not re.fullmatch(r'audio/[a-zA-Z0-9_][a-zA-Z0-9_. -]*\.(wav|vgm|vgz|png|json)', name):
            return self.error(404, 'File not found.')
        path = ROOT / name
        if not path.is_file() or path.resolve() != path:
            return self.error(404, 'File not found.')
        body, mime = path.read_bytes(), TYPES[path.suffix]
        if path.suffix != '.wav':
            return self.send(200, body, mime)

        # Single byte ranges allow seeking in the browser's native audio player.
        size = len(body)
        headers = {'Accept-Ranges': 'bytes'}
        span = re.fullmatch(r'bytes=(\d{0,12})-(\d{0,12})', self.headers.get('Range', ''))
        if span and any(span.groups()):
            left, right = span.groups()
            first = int(left) if left else max(0, size - int(right))
            last = min(int(right), size - 1) if left and right else size - 1
            if first > last:
                return self.send(416, {'error': 'Invalid range.'}, **{'Content-Range': f'bytes */{size}'})
            headers['Content-Range'] = f'bytes {first}-{last}/{size}'
            return self.send(206, body[first:last + 1], mime, **headers)
        self.send(200, body, mime, **headers)

    do_HEAD = do_GET

    def do_POST(self):
        if not self.local():
            return
        route, _, query = self.path.partition('?')
        if route != '/encode':
            return self.error(404, 'Unknown endpoint.')
        params = parse_qs(query, keep_blank_values=True)
        if (params.keys() - {'hz', 'lanes', 'mode'} or
                any(len(v) != 1 for v in params.values())):
            return self.error(400, 'Use only hz, lanes and mode once each.')
        mode = params.get('mode', ['fit'])[0]
        comparison = mode in ('flow','refine','clear')
        hz = params.get('hz', ['60' if comparison else '120'])[0]
        lanes = params.get('lanes', ['2' if comparison else '3'])[0]
        if not re.fullmatch(r'[0-9]{2,3}', hz) or not MIN_HZ <= int(hz) <= MAX_HZ:
            return self.error(400, 'Expected an integer IRQ rate from 45 to 400 Hz')
        if lanes not in ('1', '2', '3') or mode not in MODES:
            return self.error(400, 'Use 1 to 3 lanes and a listed mode.')
        length = self.headers.get('Content-Length', '')
        if ('Transfer-Encoding' in self.headers or len(self.headers.get_all('Content-Length', [])) != 1
                or not re.fullmatch(r'[0-9]{1,16}', length)):
            return self.error(411, 'Send a raw WAV body with a Content-Length header.')
        size = int(length)
        if size > LIMIT:
            return self.error(413, 'Choose a WAV file no larger than 10 MiB.')
        if not BUSY.acquire(blocking=False):
            return self.error(429, 'An encoding job is running. Try again when it finishes.')
        try:
            body = self.rfile.read(size)
            if len(body) != size or not size:
                return self.error(400, 'The WAV body is empty or incomplete.')
            status, result = encode(body, int(hz), int(lanes), mode)
        except TimeoutError:
            return self.error(408, 'WAV upload timed out.')
        except Exception as exc:
            self.log_error('Encoder failure: %s', exc)
            return self.error(500, 'Encoding failed. Check the local server log and dependencies.')
        finally:
            BUSY.release()
        self.send(status, result)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--port', type=int, default=8746)
    args = parser.parse_args()
    with ThreadingHTTPServer(('127.0.0.1', args.port), Handler) as server:
        server.daemon_threads = False  # Let any active upload clean up on shutdown.
        print(f'Listening at http://127.0.0.1:{server.server_port}/', flush=True)
        try:
            server.serve_forever()
        except KeyboardInterrupt:
            pass


if __name__ == '__main__':
    main()
