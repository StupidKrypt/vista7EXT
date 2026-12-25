#!/usr/bin/env python3
"""The functions of the Windows API, from Microsoft's documentation.

    python3 -I tools/winapi.py <unpacked sdk-api repository> <commit> <out.txt>

Source: https://github.com/MicrosoftDocs/sdk-api (Creative Commons Attribution 4.0,
(c) Microsoft Corporation). Kept of each function's page: its name, the first Windows
that has it, its DLL, its header, and the first sentence of its description, shortened.
Output, one line each, sorted by name:
    name <TAB> version <TAB> dll[,dll...] <TAB> header <TAB> description [<TAB> 64 or 32: Windows has it for such programs only]
version: "" Vista or older or not said, "7", "8", "8.1", "10", "10.<build>", "11"
"""
import os
import re
import sys

BUILDS = {'1507': '10240', '1511': '10586', '1607': '14393', '1703': '15063', '1709': '16299', '1803': '17134',
          '1809': '17763', '1903': '18362', '1909': '18363', '2004': '19041', '20h2': '19042', '21h1': '19043', '21h2': '19044'}


REAL = {'Interlocked' + n for n in ('Increment', 'Decrement', 'Exchange', 'ExchangeAdd', 'CompareExchange', 'CompareExchange64')}      # kernel32's, 32-bit


def version(text):
    t = re.sub(r'\s+', ' ', text.replace('\\', '')).split('[')[0].strip().lower()
    m = re.search(r'(?:build|10\.0\.)\s*(\d{5})', t)
    if m:
        b = int(m.group(1))
        return '11' if b >= 22000 else '10' if b <= 10240 else '10.%d' % b
    if 'windows 11' in t or 'server 2022' in t:
        return '11'
    m = re.search(r'version (\w{4})\b', t)
    if m and 'windows 10' in t:
        b = BUILDS.get(m.group(1), '')
        return '10' if b in ('', '10240') else '10.' + b
    for words, v in (('windows 10', '10'), ('windows 8.1', '8.1'), ('windows 8', '8'), ('windows 7', '7')):
        if words in t:
            return v
    return ''


def page(path):
    text = open(path, encoding='utf-8-sig', errors='replace').read()
    if not text.startswith('---'):
        return None
    head = text[3:text.find('\n---', 3)]
    one = dict(re.findall(r'^([\w.\-]+): ?(.*)$', head, re.M))
    many = {k: re.findall(r'^ - (.+)$', v, re.M) for k, v in re.findall(r'^(\w+):\n((?: - .*\n?)+)', head, re.M)}
    uid = one.get('UID', '')
    if not uid.startswith('NF:') or uid.count('.') != 1 or 'COM' in many.get('api_type', []):
        return None                                   # (a method of an interface: NF:header.Interface.Method)
    dlls = [d.strip().lower() for d in re.split(r'[;,]', one.get('req.dll', '')) + many.get('api_location', [])]
    dlls = [re.sub(r'\s.*', '', d) for d in dlls if re.match(r'[\w.\-]+\.(dll|drv|cpl|ocx)\b', d)]
    if not dlls:
        return None                                   # (a macro or an inline function)
    if re.fullmatch(r'(d2d1\w*helpers?|versionhelpers|gdiplus\w*)\.h', one.get('req.header', '').lower().strip()):
        return None                                   # (C++ code in the header, though the page names a DLL)
    plain = [d for d in dict.fromkeys(dlls) if not d.startswith(('api-ms-', 'ext-ms-')) and d != 'kernel.dll'] or dlls[:1]
    plain.sort(key=lambda d: d in ('kernelbase.dll', 'kernel.appcore.dll', 'ntdll.dll'))      # where programs look for it first
    name = uid.split('.')[1]
    names = {name} | {n for n in many.get('api_name', []) if n.rstrip('AW') == name.rstrip('AW') and '.' not in n}
    d = re.sub(r'\[([^]]*)\]\([^)]*\)', r'\1', one.get('description', '')).strip('"\' ')
    d = re.sub(r'\s+', ' ', re.sub(r'<[^>]*>|[`*\\]', '', d))
    d = re.split(r'(?<=[a-z)])\. ', d)[0].rstrip('.')
    if len(d) > 150:
        d = d[:147].rsplit(' ', 1)[0] + '...'
    return names, version(one.get('req.target-min-winverclnt', '')), ','.join(plain[:4]), one.get('req.header', '').lower().strip(), d


def one_kind():
    """{name: '64' or '32'}: real Windows (third_party/winexports) has it for one kind of program only"""
    folder = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), 'third_party', 'winexports')
    where = {}
    for f in os.listdir(folder):
        if f.endswith('.txt'):
            for line in open(os.path.join(folder, f), encoding='utf-8', errors='replace'):
                p = line.split()
                if len(p) == 2 and p[0] != '#':
                    where.setdefault(p[0], set()).update(p[1].split(','))
    return {n: b for n, w in where.items() for b in ('64', '32') if all(x.endswith('-' + b) for x in w)}


def main():
    src, commit, out = sys.argv[1:4]
    rows = {}
    for folder, _, files in os.walk(os.path.join(src, 'sdk-api-src', 'content')):
        for f in sorted(files):
            if not f.startswith('nf-') or not f.endswith('.md'):
                continue
            p = page(os.path.join(folder, f))
            if not p:
                continue
            for n in p[0]:
                if re.fullmatch(r'[A-Za-z_]\w*', n) and n not in rows:
                    rows[n] = p[1:]
    for n in list(rows):
        if n + 'A' in rows and n + 'W' in rows:       # a macro of the header: CreateFile is CreateFileA or CreateFileW
            del rows[n]
        elif n.startswith('Interlocked') and 'SList' not in n and n not in REAL:
            del rows[n]                               # (made by the compiler, in no DLL)
    kind = one_kind()
    with open(out, 'w', encoding='utf-8', newline='\n') as o:
        o.write('# Functions of the Windows API. From https://github.com/MicrosoftDocs/sdk-api, commit %s,\n'
                '# (c) Microsoft Corporation, Creative Commons Attribution 4.0 International\n'
                '# (https://creativecommons.org/licenses/by/4.0/). Shortened by tools/winapi.py.\n' % commit)
        for n in sorted(rows):
            o.write('\t'.join((n,) + rows[n] + ((kind[n],) if n in kind else ())) + '\n')
    print(len(rows), 'functions')


main()
