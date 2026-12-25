#!/usr/bin/env python3
"""Serves the test page of the sandbox cases (tests/vm/cases/sandbox-web.cmd).

    serve.py <port> <results folder> [<folder for the made files>]

Binds 127.0.0.1 only; a VM with user networking reaches it as http://10.0.2.2:<port>/.
Pages: /r/<name of the run>/page.html; what a page reports is added to <results>/<name>.jsonl.
Videos, pictures and sounds are made with ffmpeg at the first start.
"""
import json, os, re, subprocess, sys, time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

HERE = os.path.dirname(os.path.abspath(__file__))
PORT, OUT = int(sys.argv[1]), sys.argv[2]
MADE = sys.argv[3] if len(sys.argv) > 3 else os.path.join(OUT, "made")
TYPES = dict(html="text/html; charset=utf-8", js="text/javascript", json="application/json", png="image/png", jpg="image/jpeg",
             webp="image/webp", avif="image/avif", webm="video/webm", mp4="video/mp4", opus="audio/ogg", ttf="font/ttf", bin="application/octet-stream")


def make():
    os.makedirs(MADE, exist_ok=True)
    v = ["-f", "lavfi", "-i", "testsrc2=s=640x360:r=30:d=10", "-f", "lavfi", "-i", "sine=440:d=10"]
    red = ["-f", "lavfi", "-i", "color=red:s=64x64:d=1", "-frames:v", "1"]
    for name, args in {
        "vp9.webm": v + ["-c:v", "libvpx-vp9", "-b:v", "800k", "-c:a", "libopus"],
        "av1.webm": v + ["-c:v", "libsvtav1", "-pix_fmt", "yuv420p", "-b:v", "800k", "-c:a", "libopus"],
        "h264.mp4": v + ["-c:v", "libx264", "-pix_fmt", "yuv420p", "-profile:v", "main", "-c:a", "aac", "-movflags", "+faststart"],
        "tone.opus": ["-f", "lavfi", "-i", "sine=440:d=1", "-c:a", "libopus"],
        "red.png": red, "red.jpg": red, "red.webp": red, "red.avif": red + ["-c:v", "libaom-av1", "-still-picture", "1", "-pix_fmt", "yuv420p"],
    }.items():
        p = os.path.join(MADE, name)
        if not os.path.exists(p):
            subprocess.run(["ffmpeg", "-loglevel", "error", "-y", *args, p], check=True)
    p = os.path.join(MADE, "big.bin")
    if not os.path.exists(p):
        open(p, "wb").write(os.urandom(1000000) * 20)
    p = os.path.join(MADE, "font.ttf")
    if not os.path.exists(p):
        f = subprocess.run(["fc-match", "-f", "%{file}", "DejaVu Serif:style=Bold"], capture_output=True, text=True).stdout
        open(p, "wb").write(open(f, "rb").read())


class H(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, *a):
        pass

    def do_GET(self):
        m = re.fullmatch(r"/r/([\w.-]+)/([\w.-]+)", self.path.split("?")[0])
        f = m and next((p for d in (HERE, MADE) if os.path.isfile(p := os.path.join(d, m.group(2)))), None)
        if not f or f.endswith(".py"):
            self.send_response(404); self.send_header("Content-Length", "0"); self.end_headers(); return
        body = open(f, "rb").read()
        n = len(body); a, z, code = 0, n - 1, 200
        r = re.fullmatch(r"bytes=(\d+)-(\d*)", self.headers.get("Range", ""))
        if r and int(r.group(1)) < n:
            a, code = int(r.group(1)), 206
            z = min(int(r.group(2)), n - 1) if r.group(2) else n - 1
        self.send_response(code)
        self.send_header("Content-Type", TYPES.get(f.rsplit(".", 1)[-1], "application/octet-stream"))
        self.send_header("Content-Length", str(z - a + 1))
        self.send_header("Accept-Ranges", "bytes")
        self.send_header("Cache-Control", "no-store")
        if code == 206:
            self.send_header("Content-Range", f"bytes {a}-{z}/{n}")
        self.end_headers()
        try:
            self.wfile.write(body[a:z + 1])
        except OSError:
            pass

    def do_POST(self):
        n = int(self.headers.get("Content-Length") or 0)
        m = re.fullmatch(r"/r/([\w.-]+)/report", self.path)
        if not m or n > 1 << 20:
            self.send_response(400); self.send_header("Content-Length", "0"); self.end_headers(); return
        data = self.rfile.read(n)
        try:
            line = json.dumps(dict(json.loads(data), at=time.strftime("%H:%M:%S")))
            with open(os.path.join(OUT, m.group(1) + ".jsonl"), "a") as o:
                o.write(line + "\n")
        except ValueError:
            pass
        self.send_response(204); self.send_header("Content-Length", "0"); self.end_headers()


os.makedirs(OUT, exist_ok=True)
make()
ThreadingHTTPServer(("127.0.0.1", PORT), H).serve_forever()
