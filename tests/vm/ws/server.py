#!/usr/bin/env python3
"""WebSocket servers (RFC 6455) for tests/vm/ws/wstest.c, for VMs and Wine only (127.0.0.1; a VM sees them at 10.0.2.2):
  8460  http
  8461  https, certificate for vx.test signed by the test CA
  8462  https, certificate for another name (other.test)
  8463  https, expired certificate
  8464  https, certificate that no one signed
  8465  a proxy: CONNECT and plain requests; "vx.test", "10.0.2.2" and "127.0.0.1" on 8460-8464 only
  8466  the same, asks for a name and a password (vx / geheim)
  8467  https as 8461, asks for a client certificate and goes on without one
TLS 1.2 with ECDHE_RSA and AES-GCM only, as many servers are now.
  server.py <dir with the certificates (build.sh)> [first port instead of 8460]
What a path does is at `paths` below. Everything the client does wrong is told on standard output ("BAD ...")."""
import base64, hashlib, os, socket, socketserver, ssl, struct, sys, threading, time, urllib.parse

D = sys.argv[1]
P0 = int(sys.argv[2]) if len(sys.argv) > 2 else 8460
GUID = b"258EAFA5-E914-47DA-95CA-C5AB0DC85B11"
def log(*a): print(time.strftime("%H:%M:%S"), *a, flush=True)

def big(n): return bytes((i * 7 + (i >> 8)) & 255 for i in range(n))

class Gone(Exception): pass

class Sock:
    """reads exactly, keeps what came too early"""
    def __init__(self, s, rest=b""): self.s, self.b = s, rest
    def more(self):
        d = self.s.recv(65536)
        if not d: raise Gone()
        self.b += d
    def exact(self, n):
        while len(self.b) < n: self.more()
        r, self.b = self.b[:n], self.b[n:]
        return r
    def until(self, mark, limit=65536):
        while mark not in self.b:
            if len(self.b) > limit: raise Gone()
            self.more()
        i = self.b.index(mark) + len(mark)
        r, self.b = self.b[:i], self.b[i:]
        return r

def frame(op, data=b"", fin=1, rsv=0, mask=None, length=None):
    n = len(data) if length is None else length
    h = bytes([fin << 7 | rsv << 4 | op])
    m = 0x80 if mask else 0
    h += bytes([m | n]) if n < 126 else bytes([m | 126]) + struct.pack(">H", n) if n < 65536 else bytes([m | 127]) + struct.pack(">Q", n)
    if mask: h += mask; data = bytes(c ^ mask[i & 3] for i, c in enumerate(data))
    return h + data

class WS:
    def __init__(self, k): self.k, self.last_ping = k, None
    def send(self, *a, **kw): self.k.s.sendall(frame(*a, **kw))
    def raw(self):
        a, b = self.k.exact(2)
        n = b & 127
        if n == 126: n, = struct.unpack(">H", self.k.exact(2)); short = n < 126
        elif n == 127: n, = struct.unpack(">Q", self.k.exact(8)); short = n < 65536
        else: short = False
        if short: log("BAD length not in the shortest form")
        if not b & 128: log("BAD frame without a mask")
        m = self.k.exact(4) if b & 128 else b"\0\0\0\0"
        if a & 0x70: log("BAD reserved bits")
        d = self.k.exact(n)
        if n: d = (int.from_bytes(d, "little") ^ int.from_bytes((m * (n // 4 + 1))[:n], "little")).to_bytes(n, "little")
        if (a & 15) >= 8 and (n > 125 or not a & 128): log("BAD control frame")
        return a >> 7, a & 15, d
    def message(self, pings=True):
        """one whole message: (op, data, frames); pings are answered"""
        op, data, frames = 0, [], 0
        while True:
            fin, o, d = self.raw()
            if o == 9: self.send(10, d); continue
            if o == 10:
                if pings: continue
                return 10, d, 1
            if o == 8: return 8, d, 1
            if (o == 0) != bool(frames): log("BAD continuation")
            if o: op = o
            data.append(d); frames += 1
            if fin: return op, b"".join(data), frames
    def closing(self, d=None):
        """the client's close is answered; ours is sent when d is given and the client's waited for"""
        if d is not None:
            self.send(8, d)
            while True:
                op, x, _ = self.message()
                if op == 8: log("closed by us, answer", x); return x
        op, x, _ = self.message()
        while op != 8: op, x, _ = self.message()
        self.send(8, x)
        log("closed by them", x)

# ---- what each path does; q: the query, req: the request's headers
def echo(w, q, req):
    while True:
        op, d, _ = w.message()
        if op == 8: w.send(8, d); log("echo: closed by them", d); return
        w.send(op, d)
def frames(w, q, req):             # how many frames each message came in, and its kind
    while True:
        op, d, n = w.message()
        if op == 8: w.send(8, d); return
        w.send(1, b"%d %d %d" % (op, n, len(d)))
def headers(w, q, req):            # sorted, and without what differs from run to run or in case
    def tidy(n, v):
        l = n.lower()
        return "%d characters" % len(v) if l == "sec-websocket-key" else v.lower() if l in ("upgrade", "connection") else "(host)" if l == "host" and v.split(":")[0] in ("vx.test", "vx.localhost", "localhost") else v
    w.send(1, "|".join(sorted("%s: %s" % (h[0], tidy(*h)) for h in req)).encode()); w.closing()
def frag(w, q, req):               # a text in five frames, a ping and a pong nobody asked for between them, one frame empty; cut inside a character
    w.send(1, "Grü".encode()[:3], fin=0); w.send(9, b"are you there"); w.send(0, "Grü".encode()[3:], fin=0); w.send(10, b"unasked"); w.send(0, b"", fin=0); w.send(0, "ße".encode(), fin=0); w.send(0, " €".encode())
    op, d, _ = w.message(pings=False)
    w.send(1, b"pong " + d if op == 10 else b"no pong"); w.closing()
def pings(w, q, req):              # many pings: answers in the right order; the last one must be among them (5.5.3: the others need not)
    want = [b"p%d" % i for i in range(50)] + [b"", b"x" * 125]
    w.k.s.sendall(b"".join(frame(9, d) for d in want))
    at, got = 0, 0
    while at < len(want):
        op, d, _ = w.message(pings=False)
        if op != 10 or d not in want[at:]: w.send(1, b"wrong answer"); break
        at = want.index(d, at) + 1; got += 1
    else: w.send(1, b"the last ping is answered"); log("pings: %d answers" % got)
    w.closing()
def bigone(w, q, req):
    n, part = int(q.get("n", 1000000)), int(q.get("part", 0))
    d = big(n)
    if not part: w.send(2, d)
    else:
        for i in range(0, n, part): w.send(2 if not i else 0, d[i:i + part], fin=int(i + part >= n))
    w.closing()
def take(w, q, req):               # a big message from the client, checked
    op, d, n = w.message()
    w.send(1, b"%d %d %s" % (op, len(d), b"right" if d == big(len(d)) else b"wrong")); w.closing()
def burst(w, q, req):              # 200 messages at once, right behind the answer
    w.k.s.sendall(b"".join(frame(1, b"message %d" % i) for i in range(200))); w.closing()
def bye(w, q, req):
    code, why = int(q.get("code", 1000)), q.get("why", "").encode()
    w.closing(struct.pack(">H", code) + why)
def byeempty(w, q, req): w.closing(b"")
def bylate(w, q, req):             # data first, then a close at once
    w.send(1, b"last words"); w.closing(struct.pack(">H", 1001) + b"going")
def drop(w, q, req): w.send(1, b"half", fin=0); time.sleep(.2)
def dropin(w, q, req): w.k.s.sendall(frame(1, b"half of it", length=100)); time.sleep(.2)
def never(w, q, req):              # does not answer a close for long
    try: w.raw(); log("never: got a frame and says nothing"); w.k.s.settimeout(40); w.k.s.recv(1)
    except (Gone, OSError): pass
    log("never: the client has gone")
def slow(w, q, req):
    for i in range(3): time.sleep(.5); w.send(1, b"tick %d" % i)
    w.closing()
def quiet(w, q, req):              # nothing until the client closes; says when a ping comes
    while True:
        fin, op, d = w.raw()
        if op in (9, 10): w.send(1, b"a ping came" if op == 9 else b"a pong came"); log("quiet: op", op, d)
        if op == 8: w.send(8, d); return
def halfclose(w, q, req):          # after the client's shutdown still sends
    op, d, _ = w.message()
    log("halfclose: ", op, d)
    w.send(1, b"after your close"); w.send(8, struct.pack(">H", 1000) + b"now I too"); time.sleep(.3)
evil = {
    "rsv": frame(1, b"x", rsv=4), "rsv1": frame(2, b"x", rsv=1), "op3": frame(3, b"x"), "op11": frame(11, b"x"), "masked": frame(1, b"masked", mask=b"abcd"),
    "bigping": frame(9, b"x" * 126), "fragping": frame(9, b"x", fin=0), "cont": frame(0, b"x"),
    "newinside": frame(1, b"x", fin=0) + frame(1, b"y"),
    "utf8": frame(1, b"ok \xc3\x28"), "utf8end": frame(1, b"cut \xe2\x82"), "huge": bytes([0x82, 127]) + b"\xff" * 8 + b"abc", "huge2": bytes([0x82, 127]) + b"\x7f" + b"\xff" * 7 + b"abc",
    "big4g": bytes([0x82, 127]) + struct.pack(">Q", 0x100000005) + b"abcde" + frame(1, b"smuggled"),
    "long": bytes([0x82, 126, 0, 5]) + b"hello", "long2": bytes([0x82, 127, 0, 0, 0, 0, 0, 0, 0, 5]) + b"hello",
    "close1": frame(8, b"\x03"), "close1005": frame(8, struct.pack(">H", 1005)), "close0": frame(8, struct.pack(">H", 0)), "closeutf8": frame(8, struct.pack(">H", 1000) + b"\xff\xfe"),
    "closebig": frame(8, struct.pack(">H", 1000) + b"x" * 124),
}
def hostile(w, q, req):
    w.k.s.sendall(evil[q["what"]]); w.k.s.settimeout(5)
    try:
        while True: log("hostile", q["what"], "answer", w.raw())
    except (Gone, OSError) as e: log("hostile", q["what"], "ended", type(e).__name__)
paths = {"/echo": echo, "/frames": frames, "/headers": headers, "/frag": frag, "/pings": pings, "/big": bigone, "/take": take, "/burst": burst,
         "/close": bye, "/closeempty": byeempty, "/closelate": bylate, "/drop": drop, "/dropin": dropin, "/never": never, "/slow": slow,
         "/quiet": quiet, "/halfclose": halfclose, "/hostile": hostile}

def answer(k, status, body=b"", *more):
    k.s.sendall(("HTTP/1.1 %s\r\nContent-Length: %d\r\n%s\r\n" % (status, len(body), "".join(m + "\r\n" for m in more))).encode() + body)

def serve_http(k, port, line=None, head=None):
    while True:
        if line is None:
            head = k.until(b"\r\n\r\n").decode("latin1").split("\r\n"); line = head.pop(0)
        log(port, line)
        req = [tuple(x.strip() for x in h.split(":", 1)) for h in head if ":" in h]
        h = {a.lower(): b for a, b in req}
        method, url, _ = line.split(" ", 2)
        u = urllib.parse.urlsplit(url); q = dict(urllib.parse.parse_qsl(u.query, keep_blank_values=True))
        line = None
        body = k.exact(int(h.get("content-length", 0)))
        up = h.get("upgrade", "").lower() == "websocket" and "upgrade" in h.get("connection", "").lower()
        if u.path == "/": answer(k, "200 OK", b"here"); continue
        if u.path == "/deny": answer(k, "403 Forbidden", b"not for you"); continue
        if u.path == "/noupgrade": answer(k, "200 OK", b"just a page"); continue
        if u.path == "/redirect": answer(k, "302 Found", b"", "Location: " + q.get("to", "/echo").replace("HOST", dict((a.lower(), b) for a, b in req).get("host", "").split(":")[0])); continue
        if u.path == "/cookie": answer(k, "200 OK", b"", "Set-Cookie: vx=biscuit; path=/"); continue
        if u.path == "/auth" and h.get("authorization") != "Basic " + base64.b64encode(b"vx:geheim").decode():
            answer(k, "401 Unauthorized", b"who are you", 'WWW-Authenticate: Basic realm="vx"'); continue
        if u.path == "/digest" and not digest_right(h.get("authorization", ""), method): answer(k, "401 Unauthorized", b"", 'WWW-Authenticate: Digest realm="vx", qop="auth", nonce="6e6f6e6365", algorithm=MD5'); continue
        if not up: log("BAD no upgrade headers", req); answer(k, "426 Upgrade Required", b"websocket only", "Upgrade: websocket"); continue
        key = h.get("sec-websocket-key", "")
        try: ok = len(base64.b64decode(key, validate=True)) == 16
        except ValueError: ok = False
        if method != "GET" or not ok or h.get("sec-websocket-version") != "13" or "host" not in h: log("BAD handshake", line, req)
        acc = base64.b64encode(hashlib.sha1(key.encode() + GUID).digest()).decode()
        if u.path == "/badaccept": acc = base64.b64encode(b"x" * 20).decode()
        a = ["Upgrade: websocket", "Connection: Upgrade"]
        if u.path != "/noaccept": a.append("Sec-WebSocket-Accept: " + acc)
        if "proto" in q: a.append("Sec-WebSocket-Protocol: " + q["proto"])
        if "ext" in q: a.append("Sec-WebSocket-Extensions: " + q["ext"])
        if "extra" in q: a.append("X-Extra: " + "e" * int(q["extra"]))
        do = paths.get(u.path, echo)
        r = ("HTTP/1.1 101 Switching Protocols\r\n" + "".join(x + "\r\n" for x in a) + "\r\n").encode()
        if "wait" in q: time.sleep(float(q["wait"]))
        if "split" in q:                  # one byte at a time
            for c in r: k.s.sendall(bytes([c])); time.sleep(.002)
        elif do is burst: r += b"".join(frame(1, b"message %d" % i) for i in range(200)); k.s.sendall(r); WS(k).closing(); return
        else: k.s.sendall(r)
        do(WS(k), q, req)
        return

def digest_right(a, method):
    if not a.startswith("Digest "): return False
    f = dict(x.strip().split("=", 1) for x in a[7:].split(",")); f = {n: v.strip('"') for n, v in f.items()}
    md = lambda s: hashlib.md5(s.encode()).hexdigest()
    return f.get("response") == md(":".join([md("vx:vx:geheim"), f.get("nonce", ""), f.get("nc", ""), f.get("cnonce", ""), "auth", md(method + ":" + f.get("uri", ""))]))

def pump(a, b, first=b""):
    try:
        if first: b.sendall(first)
        while True:
            d = a.recv(65536)
            if not d: break
            b.sendall(d)
    except OSError: pass
    for s in (a, b):
        try: s.shutdown(socket.SHUT_RDWR)
        except OSError: pass

def serve_proxy(k, port, password):
    while True:
        head = k.until(b"\r\n\r\n").decode("latin1").split("\r\n"); line = head.pop(0)
        h = {a.strip().lower(): b.strip() for a, b in (x.split(":", 1) for x in head if ":" in x)}
        log("proxy", port, line)
        if password and h.get("proxy-authorization") != "Basic " + base64.b64encode(b"vx:geheim").decode():
            answer(k, "407 Proxy Authentication Required", b"name?", 'Proxy-Authenticate: Basic realm="proxy"'); continue
        method, url, _ = line.split(" ", 2)
        if method == "CONNECT": host, _, p = url.rpartition(":")
        else:
            u = urllib.parse.urlsplit(url); host, p = u.hostname, u.port or 80
            line = "%s %s HTTP/1.1" % (method, urllib.parse.urlunsplit(("", "", u.path or "/", u.query, "")))
        if host not in ("vx.test", "10.0.2.2", "127.0.0.1", "localhost", "vx.localhost") or not P0 <= int(p) <= P0 + 4: answer(k, "502 Bad Gateway", b"no way"); return
        to = socket.create_connection(("127.0.0.1", int(p)))
        first = b""
        if method == "CONNECT": k.s.sendall(b"HTTP/1.1 200 Connection established\r\nX-Proxy: vx\r\n\r\n")
        else: first = (line + "\r\n" + "\r\n".join(x for x in head if not x.lower().startswith("proxy-"))).encode("latin1")
        if method != "CONNECT": first = (line + "\r\nX-Via-Proxy: yes\r\n" + "\r\n".join(x for x in head if x and not x.lower().startswith("proxy-")) + "\r\n\r\n").encode("latin1")
        t = threading.Thread(target=pump, args=(to, k.s), daemon=True); t.start()
        pump(k.s, to, first + k.b); t.join(5)
        return

class H(socketserver.BaseRequestHandler):
    def handle(self):
        s, port = self.request, self.server.server_address[1]
        s.settimeout(60); s.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        try:
            if self.server.tls: s = self.server.tls.wrap_socket(s, server_side=True)
        except OSError as e: log(port, "TLS refused:", e); return
        k = Sock(s)
        try:
            if port - P0 in (5, 6): serve_proxy(k, port, port - P0 == 6)
            else: serve_http(k, port)
        except (Gone, OSError) as e: log(port, "ended:", type(e).__name__, e)
        except Exception as e: log(port, "SERVER ERROR", repr(e))
        if self.server.tls:
            try: s.settimeout(1); s = s.unwrap()
            except (OSError, ValueError): pass
        try: s.shutdown(socket.SHUT_WR); s.settimeout(1); s.recv(1)
        except OSError: pass
        s.close()

class S(socketserver.ThreadingTCPServer): daemon_threads = True; allow_reuse_address = True; request_queue_size = 50

def serve(off, cert=None, ask=False):
    s = S(("127.0.0.1", P0 + off), H); s.tls = None
    if cert:
        c = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER); c.minimum_version = c.maximum_version = ssl.TLSVersion.TLSv1_2
        c.set_ciphers("ECDHE-RSA-AES128-GCM-SHA256:ECDHE-RSA-AES256-GCM-SHA384:@SECLEVEL=0")
        c.load_cert_chain("%s/%s.pem" % (D, cert), D + "/server.key"); c.load_verify_locations(D + "/ca.pem")
        c.verify_mode = ssl.CERT_OPTIONAL if ask else ssl.CERT_NONE
        s.tls = c
    threading.Thread(target=s.serve_forever, daemon=True).start()

serve(0); serve(1, "server"); serve(2, "other"); serve(3, "expired"); serve(4, "alone"); serve(5); serve(6); serve(7, "server", True); serve(8)
log("ready")
threading.Event().wait()
