"""Loopback-only listening page. Do not expose the surrounding repository."""
from pathlib import Path
from http.server import ThreadingHTTPServer, SimpleHTTPRequestHandler
import argparse

root=Path(__file__).resolve().parents[2]/'out/YM2413-ROM-PCM'
class Files(SimpleHTTPRequestHandler):
    def __init__(self,*args,**kwargs):
        super().__init__(*args,directory=str(root),**kwargs)
    def list_directory(self,path):
        self.send_error(404)
    def send_head(self):
        p=Path(self.translate_path(self.path)).resolve()
        if not p.is_relative_to(root) or (p!=root and p.suffix.lower() not in
                {'.html','.js','.css','.wav','.json','.csv','.vgm','.vgz','.ico'}):
            self.send_error(404)
            return
        return super().send_head()
    def end_headers(self):
        self.send_header('Cache-Control','no-store')
        super().end_headers()

if __name__=='__main__':
    parser=argparse.ArgumentParser()
    parser.add_argument('--port',type=int,default=8764)
    config=parser.parse_args()
    with ThreadingHTTPServer(('127.0.0.1',config.port), Files) as server:
        print(f'http://127.0.0.1:{config.port}/',flush=True)
        server.serve_forever()
