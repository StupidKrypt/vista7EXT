#!/usr/bin/env python3
"""Web servers for tests/vm/cases/modtls.cmd, for VMs only (127.0.0.1; a VM sees them at 10.0.2.2):
  8443  TLS 1.2 with ECDHE_RSA and AES-GCM only, as many servers are now
  8448  asks for a client certificate and says whose it takes (openssl s_server)
  8444  asks for a client certificate and ends the connection without one (older suites, too)
  8445  TLS 1.2 with older suites, too, no TLS 1.0
  8447  as 8443, asks for a client certificate, but goes on without one
  8449  the same with the older suites, too (Windows' own TLS on 7 can do them)
  server.py <dir with ca.pem server.pem server.key>"""
import http.server, ssl, sys, threading
D = sys.argv[1]
BIG = bytes((i * 7 + (i >> 8)) & 255 for i in range(3_000_000))

class H(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    def answer(self, b):
        self.send_response(200); self.send_header("Content-Length", str(len(b))); self.end_headers(); self.wfile.write(b)
    def do_GET(self):
        s = self.connection
        self.answer(BIG if self.path == "/big" else ("%s %s alpn=%s client=%s" % (s.version(), s.cipher()[0], s.selected_alpn_protocol(), bool(s.getpeercert()))).encode())
    def do_POST(self):
        b = self.rfile.read(int(self.headers["Content-Length"]))
        self.answer(("%d %d" % (len(b), sum(b))).encode())
    def log_message(self, f, *a): print(self.server.server_port, self.connection.cipher(), f % a, flush=True)

class S(http.server.ThreadingHTTPServer):
    daemon_threads = True
    def finish_request(self, sock, addr):          # (in its own thread: the handshake may not stop the others)
        sock.settimeout(60)
        try: tls = self.ctx.wrap_socket(sock, server_side=True)
        except OSError as e: print(self.server_port, "refused:", e, flush=True); return
        try: self.RequestHandlerClass(tls, addr, self)
        except OSError as e: print(self.server_port, "broken off:", e, flush=True)
        finally:
            try: tls.unwrap()
            except (OSError, ValueError): pass
            tls.close()

def serve(port, ciphers, verify):
    c = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    c.minimum_version = c.maximum_version = ssl.TLSVersion.TLSv1_2
    if port == 8449: c.minimum_version = ssl.TLSVersion.TLSv1
    c.set_ciphers(ciphers + ":@SECLEVEL=0")
    c.load_cert_chain(D + "/server.pem", D + "/server.key")
    c.load_verify_locations(D + "/ca.pem")
    c.verify_mode = verify
    c.set_alpn_protocols(["http/1.1"])
    s = S(("127.0.0.1", port), H); s.ctx = c
    threading.Thread(target=s.serve_forever, daemon=True).start()

new, old = "ECDHE-RSA-AES128-GCM-SHA256:ECDHE-RSA-AES256-GCM-SHA384", "ECDHE-RSA-AES128-GCM-SHA256:ECDHE+AES:AES"
serve(8443, new, ssl.CERT_NONE); serve(8444, old, ssl.CERT_REQUIRED); serve(8445, old, ssl.CERT_NONE); serve(8447, new, ssl.CERT_OPTIONAL); serve(8449, old, ssl.CERT_OPTIONAL)
# (Python's server never says whose certificates it takes; openssl's does, from -CAfile)
import atexit, signal, subprocess
signal.signal(signal.SIGTERM, lambda *a: sys.exit(0))
o = subprocess.Popen(["openssl", "s_server", "-accept", "127.0.0.1:8448", "-Verify", "1", "-verify_return_error", "-CAfile", D + "/ca.pem",
                      "-cert", D + "/server.pem", "-key", D + "/server.key", "-tls1_2", "-www", "-quiet"],
                     stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
atexit.register(o.terminate)
print("ready", flush=True)
threading.Event().wait()
