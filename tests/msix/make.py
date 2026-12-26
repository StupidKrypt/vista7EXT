#!/usr/bin/env python3
"""make.py <folder> <program.exe>: a test certificate, and packages signed with it: good, damaged and hostile ones.
The signature's form is checked against a real package too (run.sh, VX_MSIX)."""
import base64, hashlib, os, struct, subprocess, sys, zipfile, zlib
T, EXE = sys.argv[1], open(sys.argv[2], 'rb').read()
PUB = 'CN="Test, Maker", O=VistaExt tests, C=US'
sha = lambda b: hashlib.sha256(b).digest()
def run(*a, **k): return subprocess.run(a, check=True, capture_output=True, **k).stdout
def der(tag, b):
    n = len(b)
    return bytes([tag]) + (bytes([n]) if n < 128 else bytes([0x80 + (n.bit_length() + 7) // 8]) + n.to_bytes((n.bit_length() + 7) // 8, 'big')) + b
def oid(s):
    p = [int(x) for x in s.split('.')]; out = bytes([p[0] * 40 + p[1]])
    for v in p[2:]:
        q = [v & 127]
        while v > 127: v >>= 7; q.insert(0, v & 127 | 128)
        out += bytes(q)
    return der(6, out)

def cert(name, days=3650, subj='/C=US/O=VistaExt tests/CN=Test, Maker'):
    run('openssl', 'req', '-x509', '-newkey', 'rsa:2048', '-nodes', '-sha256', '-days', str(days), '-subj', subj, '-addext', 'extendedKeyUsage=codeSigning',
        '-keyout', f'{T}/{name}.key', '-out', f'{T}/{name}.pem')
    d = run('openssl', 'x509', '-in', f'{T}/{name}.pem', '-outform', 'DER'); open(f'{T}/{name}.cer', 'wb').write(d); return d

def sign(who, digests):
    """PKCS #7 with SpcIndirectDataContent, as signtool makes it for packages"""
    c = open(f'{T}/{who}.cer', 'rb').read()
    alg = der(0x30, oid('2.16.840.1.101.3.4.2.1') + der(5, b''))
    spc = der(0x30, der(0x30, oid('1.3.6.1.4.1.311.2.1.30') + der(0x30, der(2, b'\x01\x01\x00\x00'))) + der(0x30, alg + der(4, digests)))
    inner = spc[4:] if spc[1] == 0x82 else spc[3:] if spc[1] == 0x81 else spc[2:]
    attrs = der(0x30, oid('1.2.840.113549.1.9.3') + der(0x31, oid('1.3.6.1.4.1.311.2.1.4'))) + der(0x30, oid('1.2.840.113549.1.9.4') + der(0x31, der(4, sha(inner))))
    open(f'{T}/attrs', 'wb').write(der(0x31, attrs))
    sig = run('openssl', 'dgst', '-sha256', '-sign', f'{T}/{who}.key', f'{T}/attrs')
    open(f'{T}/sig', 'wb').write(sig)
    def body(b):            # the content of a DER value, and what follows
        n, h = b[1], 2
        if n & 0x80: h = 2 + (n & 0x7F); n = int.from_bytes(b[2:h], 'big')
        return b[h:h + n], b[h + n:], b[:h + n]
    tbs = body(body(c)[0])[0]; parts = []
    while tbs: _, rest, whole = body(tbs); parts.append(whole); tbs = rest
    serial, issuer = parts[1], parts[3]
    si = der(0x30, der(2, b'\1') + der(0x30, issuer + serial) + alg + der(0xA0, attrs) + der(0x30, oid('1.2.840.113549.1.1.1') + der(5, b'')) + der(4, sig))
    sd = der(0x30, der(2, b'\1') + der(0x31, alg) + der(0x30, oid('1.3.6.1.4.1.311.2.1.4') + der(0xA0, spc)) + der(0xA0, c) + der(0x31, si))
    return b'PKCX' + der(0x30, oid('1.2.840.113549.1.7.2') + der(0xA0, sd))

def package(out, files, who='maker', bundle=False, packed=True, change=None, last=None, drop_map=(), extra=(), block=65536, p7x=None, absent=(), sigpacked=False):
    """files: {name: bytes}. change(name, bytes): what is really stored (not what the block map says); last(raw): the finished file"""
    esc = lambda n: ''.join('%%%02X' % ord(c) if c in ' %@#' else c for c in n)
    bm = '<?xml version="1.0" encoding="UTF-8" standalone="no"?>\r\n<BlockMap xmlns="http://schemas.microsoft.com/appx/2010/blockmap" HashMethod="http://www.w3.org/2001/04/xmlenc#sha256">'
    for n, d in files.items():
        if n in drop_map: continue
        bm += '<File Name="%s" Size="%d" LfhSize="%d">' % (n.replace('/', '\\').replace('&', '&amp;'), len(d), 30 + len(esc(n)))
        bm += ''.join('<Block Hash="%s"/>' % base64.b64encode(sha(d[i:i + block])).decode() for i in range(0, len(d), block)) + '</File>'
    bm = (bm + '</BlockMap>').encode()
    ct = b'<?xml version="1.0" encoding="UTF-8"?>\r\n<Types xmlns="http://schemas.openxmlformats.org/package/2006/content-types"><Default Extension="exe" ContentType="application/x-msdownload"/></Types>'
    z = zipfile.ZipFile(out, 'w')
    def add(n, d, m):
        i = zipfile.ZipInfo(esc(n) if n[0] != '[' else n, (2024, 1, 1, 0, 0, 0)); i.compress_type = m
        with z.open(i, 'w', force_zip64=len(n) % 2 == 0) as f: f.write(change(n, d) if change else d)
    for k, (n, d) in enumerate((n, d) for n, d in files.items() if n not in absent): add(n, d, 8 if packed and k % 3 != 1 else 0)
    for n, d in extra: add(n, d, 0)
    add('AppxBlockMap.xml', bm, 8); add('[Content_Types].xml', ct, 8)
    z.close()
    if who:
        raw = open(out, 'rb').read(); cd = struct.unpack('<I', raw[-6:-2])[0]       # as it is without its signature
        s = sign(who, b'APPX' + b'AXPC' + sha(raw[:cd]) + b'AXCD' + sha(raw[cd:]) + b'AXCT' + sha(ct) + b'AXBM' + sha(bm))
        z = zipfile.ZipFile(out, 'a'); add('AppxSignature.p7x', p7x(s, sha(bm)) if p7x else s, 8 if sigpacked else 0); z.close()
    if last: raw = open(out, 'rb').read(); open(out, 'wb').write(last(raw))

NS = ' '.join(f'xmlns:{p}="http://schemas.microsoft.com/appx/manifest/{u}"' for p, u in (('uap', 'uap/windows10'), ('uap3', 'uap/windows10/3'), ('uap5', 'uap/windows10/5'), ('uap10', 'uap/windows10/10'), ('desktop', 'desktop/windows10'), ('desktop6', 'desktop/windows10/6')))
def manifest(name='Test.Maker', version='1.0.0.0', arch='x64', pub=PUB, exe='bin\\my prog.exe', entry='EntryPoint="Windows.FullTrustApplication"', display='Test &amp; Program', ext='', props='', more='', deps=''):
    p = pub.replace('"', '&quot;')
    return f'''\ufeff<?xml version="1.0" encoding="utf-8"?>
<Package xmlns="http://schemas.microsoft.com/appx/manifest/foundation/windows10" {NS} IgnorableNamespaces="uap uap3">
  <Identity Name="{name}" ProcessorArchitecture="{arch}" Publisher="{p}" Version="{version}"/>
  <Properties><DisplayName>{display}</DisplayName><PublisherDisplayName>Test Maker</PublisherDisplayName><Logo>a.png</Logo>{props}</Properties>
  <Dependencies><TargetDeviceFamily Name="Windows.Desktop" MinVersion="10.0.19041.0" MaxVersionTested="10.0.22621.0"/>{deps}</Dependencies>
  <Applications><Application Id="App" Executable="{exe}" {entry}>
    <uap:VisualElements DisplayName="{display}" Description="x" BackgroundColor="transparent"/>
    <Extensions>{ext}</Extensions></Application>{more}</Applications>
</Package>'''.encode()
EXT = '''<uap3:Extension Category="windows.protocol"><uap3:Protocol Name="vxtestlink" Parameters="-- &quot;%1&quot;"/></uap3:Extension>
<uap:Extension Category="windows.protocol"><uap:Protocol Name="taken"/></uap:Extension>
<uap3:Extension Category="windows.fileTypeAssociation"><uap3:FileTypeAssociation Name="doc" Parameters="/open &quot;%1&quot;"><uap:SupportedFileTypes><uap:FileType>.vxtest</uap:FileType><uap:FileType>.txt</uap:FileType></uap:SupportedFileTypes></uap3:FileTypeAssociation></uap3:Extension>
<uap5:Extension Category="windows.appExecutionAlias" Executable="bin\\my prog.exe"><uap5:AppExecutionAlias><uap5:ExecutionAlias Alias="vxalias.exe"/><uap5:ExecutionAlias Alias="notepad.exe"/></uap5:AppExecutionAlias></uap5:Extension>
<desktop:Extension Category="windows.startupTask" Executable="bin\\my prog.exe"><desktop:StartupTask TaskId="Off" Enabled="false" DisplayName="x"/></desktop:Extension>
<desktop:Extension Category="windows.startupTask" Executable="bin\\my prog.exe" uap10:Parameters="--startup"><desktop:StartupTask TaskId="On" Enabled="true" DisplayName="x"/></desktop:Extension>
<desktop6:Extension Category="windows.service" Executable="bin\\my prog.exe"><desktop6:Service Name="VxTestService" StartupType="auto" StartAccount="localSystem"/></desktop6:Extension>'''
MORE = '''<Application Id="Hidden" Executable="bin\\my prog.exe" EntryPoint="Windows.FullTrustApplication"><uap:VisualElements DisplayName="Hidden one" AppListEntry="none"/></Application>'''

def files(**k):
    text = b''.join(b'line %d of a text that packs well\r\n' % i for i in range(9000))     # several blocks
    return {'bin/my prog.exe': EXE, 'data/text @ 100%.txt': text, 'data/noise.bin': b''.join(sha(b'%d' % i) for i in range(6000)), 'empty.txt': b'', 'exact.bin': text[:65536],
            'AppxManifest.xml': manifest(**k)}
os.makedirs(T, exist_ok=True)
cert('maker'); cert('stranger'); cert('other', subj='/C=US/O=VistaExt tests/CN=Somebody else')
P = lambda n, f, **k: package(f'{T}/{n}', f, **k)
P('good.msix', files(ext=EXT, more=MORE))
new = files(version='1.1.0.0'); del new['empty.txt']; new['new.txt'] = b'new'
P('newer.msix', new)
P('stored.msix', files(name='Test.Stored', arch='x86' if len(sys.argv) > 3 else 'neutral', display='ms-resource:AppName'), packed=False)
P('unsigned.msix', files(), who=None)
P('stranger.msix', files(name='Test.Stranger'), who='stranger')
P('wrongpub.msix', files(name='Test.Wrong'), who='other')
P('taken.msix', files(pub='CN=Somebody else, O=VistaExt tests, C=US'), who='other')     # Test.Maker, which another publisher's is
P('changed.msix', files(), change=lambda n, d: d.replace(b'line 8000 ', b'line 8001 ') if n.startswith('data/text') else d)
P('mapchanged.msix', files(), change=lambda n, d: d.replace(b'Size="0"', b'Size="1"') if n == 'AppxBlockMap.xml' else d)
P('short.msix', files(), last=lambda r: r[:len(r) // 2])
P('missing.msix', files(), change=lambda n, d: b'' if n == 'data/noise.bin' else d)
P('absent.msix', files(name='Test.Absent'), absent=('data/noise.bin',))
# somebody changes the program and the list of hashes with it, but cannot sign that: the old signature stays ...
swap = files(name='Test.Forged'); swap['bin/my prog.exe'] = b'MZ something else'
real = zipfile.ZipFile(f'{T}/good.msix').read('AppxSignature.p7x')
P('oldsign.msix', swap, p7x=lambda s, h: real)
# ... or the new hashes are written into it
oldmap = sha(zipfile.ZipFile(f'{T}/good.msix').read('AppxBlockMap.xml'))
assert real.count(oldmap) == 1
P('forged.msix', swap, p7x=lambda s, h: real.replace(oldmap, h))
# ... and the hash of that in it, too: only the signature itself is wrong
def forged(s, h):
    i = s.index(open(f'{T}/sig', 'rb').read()); return s[:i + 40] + bytes([s[i + 40] ^ 1]) + s[i + 41:]
P('forged2.msix', swap, p7x=forged)
P('unlisted.msix', files(name='Test.Unlisted'), extra=[('bin/evil.dll', b'not in the block map')])
P('nomanifest.msix', files(), drop_map=('AppxManifest.xml',))
for k, n in enumerate(('../../up.txt', 'a/../../up.txt', 'C:/up.txt', '/up.txt', 'a/con.txt', 'a/name. ', 'a:stream')):
    f = files(name='Test.Up'); f[n] = b'up'; P(f'up{k}.msix', f)
P('exeout.msix', files(name='Test.Up', exe='..\\..\\windows\\system32\\cmd.exe'))
P('badname.msix', files(name='..\\Test'))
P('store.msix', files(entry='EntryPoint="App.App"'))
P('arm.msix', files(arch='arm64'))
P('framework.msix', files(props='<Framework>true</Framework>'))
# for WinVerifyTrust (src/wintrvx/appx.c): one byte changed where only one of the signature's hashes sees it
W = files(name='Test.Trust')
cdir = lambda r: struct.unpack('<I', r[-6:-2])[0]
flip = lambda r, i: r[:i] + bytes([r[i] ^ 1]) + r[i + 1:]
P('w_good.msix', W); P('w_packed.msix', W, sigpacked=True)
P('w_local.msix', W, last=lambda r: flip(r, 10)); P('w_dir.msix', W, last=lambda r: flip(r, cdir(r) + 12))
P('w_note.msix', W, last=lambda r: r[:-2] + b'\1\0x'); P('w_after.msix', W, last=lambda r: r + b'x')
P('w_gap.msix', W, last=lambda r: r[:cdir(r)] + b'evil' + r[cdir(r):-6] + struct.pack('<IH', cdir(r) + 4, 0))
P('w_map.msix', W, p7x=lambda s, h: s.replace(h, sha(b'x'))); P('w_unsigned.msix', W, who=None)
bad = files()['data/text @ 100%.txt']
def broken(r):             # the packed data of the first text, not its header
    i = r.index(b'data/text'); i = r.index(b'data/noise') if i < 0 else i
    j = i + 3000; return r[:j] + bytes([r[j] ^ 0x55]) + r[j + 1:]
P('broken.msix', files(), last=broken)
# a bundle: packages for several processors, each signed too
def bundle(out, which):
    f = {}; l = ''
    for a, d in which:
        package(f'{T}/part', files(name='Test.Bundle', arch=a, display=d)); f[f'app_{a}.msix'] = open(f'{T}/part', 'rb').read(); l += f'<Package Type="application" Version="1.0.0.0" Architecture="{a}" FileName="app_{a}.msix"/>'
    f['AppxMetadata/AppxBundleManifest.xml'] = f'<?xml version="1.0"?><Bundle xmlns="http://schemas.microsoft.com/appx/2013/bundle" SchemaVersion="4.0"><Identity Name="Test.Bundle" Publisher="x" Version="1.0.0.0"/><Packages>{l}<Package Type="resource" Version="1.0.0.0" FileName="no.msix"/></Packages></Bundle>'.encode()
    package(f'{T}/{out}', f, packed=False)
bundle('all.msixbundle', (('arm64', 'For ARM'), ('x86', 'For x86'), ('x64', 'For x64')))
bundle('arm.msixbundle', (('arm64', 'For ARM'),))
