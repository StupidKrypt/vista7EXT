#!/usr/bin/env python3
"""server.py <folder> <port>: a small Microsoft Store catalog and winget list, in the real ones' formats (tests/store/run.sh).
Every request is written to <folder>/requests.log. Paths: /store/... and /winget/... as VX_STORE_URL makes them; /files/...
is a maker's own site."""
import hashlib, http.server, io, json, os, sqlite3, struct, sys, time, zipfile, zlib
T, PORT = sys.argv[1], int(sys.argv[2])
H = f'http://127.0.0.1:{PORT}'
sha = lambda b: hashlib.sha256(b).hexdigest()
FILES = {}
def file(path, body): FILES['/files/' + path] = body; return f'{H}/files/{path}', sha(body).upper()
def pe(what): return b'MZ' + what.encode() + b'\0' * 60 + os.urandom(3000)

# ---- winget
def mszip(text):                                                     # Windows' compression API, MSZIP, blocks of 32 KB
    out, hist, n = b'', b'', 32768
    for at in range(0, len(text), n):
        c = zlib.compressobj(9, zlib.DEFLATED, -15, 9, 0, hist[-32768:]) if hist else zlib.compressobj(9, zlib.DEFLATED, -15)
        b = b'CK' + c.compress(text[at:at + n]) + c.flush(); hist += text[at:at + n]
        out += struct.pack('<I', len(b)) + b
    return bytes.fromhex('0a51e5c01800') + b'\0\x02' + struct.pack('<QQ', len(text), min(len(text), n)) + out
PK = []                                                              # id, name, moniker, version, publishers, pfns, manifest
def yaml_installer(i): return ''.join(('- ' if k == 0 else '  ') + f'{a}: {b}\n' for k, (a, b) in enumerate(i.items()))
def pkg(id, name, moniker, ver, pubs, top, installers, pfns=(), spoil=False, many=0, spoil_list=False):
    y = f'Copyright: "\\xA9 someone"\nDescription: A program, with a long text that goes on in the next\n  line. InstallerUrl: http://not.this/one\n'
    y += ''.join(f'{k}: {v}\n' for k, v in top.items() if k < 'Installers')
    y += 'Installers:\n' + ''.join(yaml_installer(i) if isinstance(i, dict) else i for i in installers)
    y += 'License: Freeware\nLicenseUrl: https://example.com/licence\nLocalization:\n- PackageLocale: de-DE\n  PackageName: Falsch\n  Publisher: Falsch\n'
    y += ''.join(f'{k}: {v}\n' for k, v in top.items() if k > 'Installers')
    y += f'ManifestType: merged\nPackageIdentifier: {id}\nPackageName: {json.dumps(name)}\nPackageVersion: {ver}\nPublisher: {json.dumps(pubs[0])}\n'
    m = y.encode(); rel = f'manifests/{id[0].lower()}/{id.replace(".", "/")}/{ver}/{sha(m)[:4]}'
    FILES['/winget/' + rel] = m + (b'\n' if spoil else b'')
    v = 'sV: 1.0\nvD:\n' + f'- v: {ver}\n  rP: {rel}\n  s256H: {sha(m)}\n'
    for k in range(many): v += f'- v: 0.{many - k}\n  rP: manifests/x/{os.urandom(8).hex()}\n  s256H: {os.urandom(32).hex()}\n'
    z = mszip(v.encode()); h = sha(z)
    FILES[f'/winget/packages/{id}/{h[:8]}/versionData.mszyml'] = z + (b'\n' if spoil_list else b'')
    PK.append((id, name, moniker, ver, pubs, pfns, bytes.fromhex(h)))
def inst(arch, path, body, **more):
    u, s = file(path, body); return dict(sorted(dict(more, Architecture=arch, InstallerSha256=s, InstallerUrl=u).items()))
ex = {'InstallerType': 'inno'}
pkg('ShareX.ShareX', 'ShareX', 'sharex', '22.5.0', ['ShareX Team'], ex, [inst('arm64', 'ShareX-arm.exe', pe('arm')), inst('x64', 'ShareX-22.5.0-setup-x64.exe', pe('sharex64'), Scope='user')], many=700)
pkg('Mozilla.Firefox', 'Mozilla Firefox (en-US)', 'firefox', '162.0.2', ['Mozilla'], {'InstallerType': 'nullsoft'},
    [inst('x86', 'win32/Firefox%20Setup.exe', pe('ff32')), inst('x64', 'win64/Firefox%20Setup.exe', pe('ff64')), inst('arm64', 'ff-arm.exe', pe('ffarm'))])
pkg('Mozilla.Firefox.MSIX', 'Mozilla Firefox (MSIX)', None, '162.0.2', ['Mozilla'], {'InstallerType': 'msix'}, [inst('x64', 'ff.msix', b'PKff')])
pkg('Mozilla.Firefox.pt-BR', 'Mozilla Firefox (pt-BR)', None, '162.0.2', ['Mozilla'], {'InstallerType': 'nullsoft'}, [inst('x64', 'ffpt.exe', pe('ffpt'))])
pkg('Vlcer.Vlc', 'VLC UWP helper', None, '1', ['Vlcer'], ex, [inst('x64', 'h.exe', pe('h'))])
pkg('OpenAI.ChatGPT', 'ChatGPT', 'chatgpt', '1.0', ['OpenAI'], ex, [inst('x64', 'cg.exe', pe('cg'))])
pkg('Microsoft.WindowsTerminal', 'Windows Terminal', 'wt', '1.0', ['Microsoft Corporation'], ex, [inst('x64', 'wt.exe', pe('wt'))], pfns=['microsoft.windowsterminal_8wekyb3d8bbwe'])
pkg('Other.ShareX', 'ShareX', None, '1.0', ['Someone Else'], ex, [inst('x64', 'fake.exe', pe('fake'))])
pkg('Test.Spoilt', 'Spoilt manifest', None, '1.0', ['Test'], ex, [inst('x64', 'spoilt.exe', pe('sp'))], spoil=True)
pkg('Test.SpoiltList', 'Spoilt versions', None, '1.0', ['Test'], ex, [inst('x64', 'spoiltlist.exe', pe('sl'))], spoil_list=True)
pkg('Test.Arm', 'Arm only', None, '1.0', ['Test'], ex, [inst('arm64', 'arm.exe', pe('a'))])
pkg('Test.Only32', 'Only 32 bits', None, '1.0', ['Test'], {'InstallerType': 'wix'}, [inst('x86', 'dl?file=7', b'\xd0\xcf\x11\xe0msi')])
pkg('Test.Lang', 'Languages', None, '1.0', ['Test'], ex, [inst('x64', 'de.exe', pe('de'), InstallerLocale='de-DE'), inst('x64', 'en.exe', pe('en'), InstallerLocale='en-US'), inst('x64', 'fr.exe', pe('fr'), InstallerLocale='fr-FR')])
pkg('Test.Kinds', 'Kinds', None, '1.0', ['Test'], {}, [inst('x64', 'kinds.zip', b'PKzip', InstallerType='zip'), inst('x64', 'kinds.msix', b'PKmsix', InstallerType='msix'), inst('x64', 'kinds.msi', b'msi', InstallerType='msi')])
pkg('Test.Zip', 'Zip only', None, '1.0', ['Test'], {'InstallerType': 'zip', 'NestedInstallerFiles': '\n- RelativeFilePath: app\\start.exe', 'NestedInstallerType': 'portable'}, [inst('neutral', 'z.zip', b'PKz')])
pkg('Test.Evil', 'Evil address', None, '1.0', ['Test'], ex, [inst('x64', '..%5C..%5CWindows%5Cevil.exe%3Astream', pe('evil'))])
pkg('Test.Device', 'Device name', None, '1.0', ['Test'], ex, [inst('x64', 'nul.exe', pe('nul'))])
pkg('Test.Unicode', 'Pr\u00fcfung \u6d4b\u8bd5', None, '1.0', ['M\u00fcller GmbH'], ex, [inst('x64', 'u.exe', pe('u'))])
bad = inst('x64', 'bad.exe', pe('bad')); bad['InstallerSha256'] = '0' * 64
pkg('Test.BadHash', 'Bad hash', None, '1.0', ['Test'], ex, [bad])
slow = inst('x64', 'y', b'y'); slow['InstallerUrl'] = H + '/files/slow.exe'
pkg('Test.Slow', 'Slowly', None, '1.0', ['Test'], ex, [slow])
pkg('Test.OtherCpu', 'Other CPU', None, '2.0', ['Test'], ex, [inst('x86', 'other-x86.exe', pe('ox'))])
gone = inst('x64', 'x', b'x'); gone['InstallerUrl'] = H + '/files/gone.exe'
pkg('Test.Gone', 'Gone', None, '1.0', ['Test'], ex, [gone])
for n, w in (('Cut', 'Cut off'), ('CutWhole', 'Cut off, whole again'), ('Busy', 'Busy'), ('Never', 'Never whole')):
    pkg(f'Test.{n}', w, None, '1.0', ['Test'], ex, [inst('x64', f'{n.lower()}.exe', pe(n) * 60)])
for k in range(4000): PK.append((f'Fill.Package{k:05}', f'Filler number {k}', None, '1.0', ['Filler'], [], bytes(32)))
db = f'{T}/index.db'
if os.path.exists(db): os.unlink(db)
c = sqlite3.connect(db); c.execute('pragma page_size=4096')
c.executescript('''CREATE TABLE [metadata]([name] TEXT PRIMARY KEY NOT NULL,[value] TEXT NOT NULL) WITHOUT ROWID;
CREATE TABLE [packages](rowid INTEGER PRIMARY KEY, [id] TEXT NOT NULL, [name] TEXT NOT NULL, [moniker] TEXT, [latest_version] TEXT NOT NULL, [arp_min_version] TEXT, [arp_max_version] TEXT, [hash] BLOB);
CREATE TABLE [pfns2]([pfn] TEXT NOT NULL, [package] INT64 NOT NULL, PRIMARY KEY([pfn], [package])) WITHOUT ROWID;
CREATE TABLE [norm_publishers2]([norm_publisher] TEXT NOT NULL, [package] INT64 NOT NULL, PRIMARY KEY([norm_publisher], [package])) WITHOUT ROWID;''')
for n, (i, nm, mo, v, pubs, pf, h) in enumerate(sorted(PK, key=lambda p: p[0]), 1):
    c.execute('insert into packages values(?,?,?,?,?,null,null,?)', (n, i, nm, mo, v, h))
    for p in pubs: c.execute('insert into norm_publishers2 values(?,?)', (''.join(x for x in p.lower() if x.isalnum()).replace('corporation', '').replace('gmbh', ''), n))
    for p in pf: c.execute('insert into pfns2 values(?,?)', (p, n))
c.commit(); c.close()
def msix(b):
    f = io.BytesIO()
    with zipfile.ZipFile(f, 'w', zipfile.ZIP_DEFLATED) as z: z.writestr('AppxManifest.xml', '<x/>'); z.writestr('Public/index.db', b)
    return f.getvalue()
good = open(db, 'rb').read()
INDEX = {'good': msix(good), 'cut': msix(good[:len(good) // 3]), 'junk': b'not a package', 'noise': msix(good[:4096] + os.urandom(len(good) - 4096))}
# every page that has children points at page 2: goes round and round
loop = bytearray(good)
for p in range(0, len(good), 4096):
    o = 100 if p == 0 else 0
    if loop[p + o] in (2, 5) and p:
        loop[p + 8:p + 12] = struct.pack('>I', p // 4096 + 1)
        for k in range(struct.unpack('>H', loop[p + 3:p + 5])[0]):
            q = struct.unpack('>H', loop[p + 12 + 2 * k:p + 14 + 2 * k])[0]; loop[p + q:p + q + 4] = struct.pack('>I', p // 4096 + 1)
INDEX['loop'] = msix(bytes(loop))

# ---- the Store
NS = 'Microsoft.Marketplace.Storefront.StoreEdgeFD.BusinessLogic.Response.'
STORE = {}
def store(id, name, pub, pfn, installers):
    STORE[id] = {'PackageIdentifier': id, 'Versions': [{'$type': NS + 'V', 'PackageVersion': '3.0.23' if id[0] == 'X' else 'Unknown',
        'DefaultLocale': {'PackageLocale': 'en', 'Publisher': pub, 'PackageName': name, 'License': 'A "licence"\n with [brackets] {and} \\ more' * 40,
                          'Agreements': [{'AgreementLabel': 'Publisher', 'Agreement': 'x'}]},
        'Installers': installers}]}, pfn
def si(arch, path, body, type='exe', **m): u, s = file(path, body); return dict({'InstallerSha256': s, 'InstallerUrl': u, 'InstallerLocale': 'en', 'MinimumOSVersion': '10.0.0.0', 'Architecture': arch, 'InstallerType': type}, **m)
ms = lambda pfn: [{'MSStoreProductIdentifier': '9X', 'Architecture': a, 'InstallerType': 'msstore', 'PackageFamilyName': pfn} for a in ('x64', 'x86')]
store('XPDM1ZW6815MQM', 'VLC', 'VideoLAN', '{x}\\vlc', [si('x86', 'vlc-3.0.23-win32.exe', pe('vlc32')), si('x64', 'vlc-3.0.23-win64.exe', pe('vlc64')), si('arm64', 'vlc-arm.exe', pe('vlca'))])
store('9NBLGGH4VVNH', 'VLC UWP', 'VideoLAN', 'VideoLAN.VLC_paz6r1rewnh0a', ms('VideoLAN.VLC_paz6r1rewnh0a'))
store('9NBLGGH4Z1SP', 'ShareX', 'ShareX Team', '19568ShareX.ShareX_egrzcvs15399j', ms('19568ShareX.ShareX_egrzcvs15399j'))
store('9NZVDKPMR9RD', 'Mozilla Firefox', 'Mozilla', 'Mozilla.Firefox_n80bbvh6b1yt2', ms('Mozilla.Firefox_n80bbvh6b1yt2'))
store('9N8CJ4W95TBZ', 'ChatGPT (Beta)', 'OpenAI', 'OpenAI.Beta_x', ms('OpenAI.Beta_x'))
store('9NCHATGPTPRO', 'ChatGPT Tools', 'OpenAI', 'OpenAI.Tools_x', ms('OpenAI.Tools_x'))
store('9NCHATGPTDSH', 'ChatGPT - Chat, Images & More', 'OpenAI Inc.', 'OpenAI.Dash_x', ms('OpenAI.Dash_x'))
store('9N0DX20HK701', 'Terminal of Windows', 'Microsoft Corporation', 'Microsoft.WindowsTerminal_8wekyb3d8bbwe', ms('Microsoft.WindowsTerminal_8wekyb3d8bbwe'))
store('XPOTHERCPUONLY', 'Other CPU', 'Test', 'x', [si('arm64', 'other-arm.exe', pe('oa'))])          # the list has one for this PC
store('XPNOWHEREATALL', 'Nowhere', 'Test', 'x', [si('arm64', 'nowhere-arm.exe', pe('na'))])
store('XPBADBADBADBAD', 'Bad one', 'Test', 'x', [dict(si('x64', 'storebad.exe', pe('sb')), InstallerSha256='1' * 64)])

TRIES = {}
class R(http.server.BaseHTTPRequestHandler):
    def log_message(self, *a): pass
    def answer(self, b, code=200):
        with open(f'{T}/requests.log', 'a') as f: f.write(f'{self.command} {self.path} | {self.headers.get("User-Agent")} | {getattr(self, "body", b"").decode()}\n')
        self.send_response(code); self.send_header('Content-Length', str(len(b))); self.end_headers(); self.wfile.write(b)
    def do_GET(self):
        p = self.path.split('?')[0]
        if p.startswith('/store/packageManifests/'):
            s = STORE.get(p.rsplit('/', 1)[1])
            return self.answer(json.dumps({'$type': 'x', 'Data': s[0]}).encode() if s else b'{"code":"DataNotFound"}', 200 if s else 404)
        if p == '/winget/source2.msix': return self.answer(INDEX[open(f'{T}/which').read().strip()])
        if p == '/files/slow.exe':                                    # 1 MB, then nothing for a long time
            self.send_response(200); self.send_header('Content-Length', '3000000'); self.end_headers()
            try:
                self.wfile.write(b'x' * 1000000); self.wfile.flush(); time.sleep(60)
            except OSError: pass
            return
        if p in ('/files/cut.exe', '/files/cutwhole.exe', '/files/busy.exe', '/files/never.exe'):      # connections that break, a server that is busy
            b = FILES[p]; n = TRIES[p] = TRIES.get(p, 0) + 1; r = self.headers.get('Range'); at = 0
            with open(f'{T}/requests.log', 'a') as f: f.write(f'GET {p} | {self.headers.get("User-Agent")} | \n'); open(f'{T}/ranges.log', 'a').write(f'{p} {r}\n')
            if p == '/files/busy.exe' and n % 2: return self.answer(b'busy', 503)
            if r and p != '/files/cutwhole.exe': at = int(r[6:].split('-')[0])
            if p == '/files/never.exe': at = 0; end = 1000
            elif p == '/files/busy.exe' or (p == '/files/cutwhole.exe' and n % 2 == 0): end = len(b)
            else: end = min(len(b), at + len(b) // 3 + 1)
            self.send_response(206 if at else 200)
            if at: self.send_header('Content-Range', f'bytes {at}-{len(b) - 1}/{len(b)}')
            self.send_header('Content-Length', str(len(b) - at)); self.end_headers(); self.wfile.write(b[at:end]); self.close_connection = True
            return
        if self.path in FILES: return self.answer(FILES[self.path])
        self.answer(b'gone', 404)
    def do_POST(self):
        self.body = self.rfile.read(int(self.headers['Content-Length'])); q = json.loads(self.body)['Query']['KeyWord'].lower()
        d = [{'$type': NS + 'D', 'PackageIdentifier': i, 'PackageName': s['Versions'][0]['DefaultLocale']['PackageName'], 'Publisher': s['Versions'][0]['DefaultLocale']['Publisher'],
              'Versions': [{'PackageVersion': 'Unknown', 'PackageFamilyNames': [pfn]}]} for i, (s, pfn) in STORE.items() if q in s['Versions'][0]['DefaultLocale']['PackageName'].lower()]
        self.answer(json.dumps({'$type': 'x', 'Data': d}).encode())
open(f'{T}/files.json', 'w').write(json.dumps({k: sha(v) for k, v in FILES.items()}))
http.server.ThreadingHTTPServer(('127.0.0.1', PORT), R).serve_forever()
