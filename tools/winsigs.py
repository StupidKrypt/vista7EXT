#!/usr/bin/env python3
"""Writes third_party/winsigs/winsigs.txt: for each function of the Windows API the DLL, what kind of
result it has, and how many bytes of arguments a 32-bit program puts on the stack for it.

    python3 -I tools/winsigs.py <windows-sys crate, unpacked> <version> <commit> > third_party/winsigs/winsigs.txt

Used by tools/gen.py ("lacking"): the answer "not supported" of functions VistaExt has no code for.
Source: the crate windows-sys of Microsoft's windows-rs (MIT or Apache-2.0), made from Microsoft's metadata.
"""
import collections
import glob
import os
import re
import sys

root, version, commit = sys.argv[1:]
FN = re.compile(r'link!\("([^"]+)"\s+"(\w+)"\s*(?:"[^"]*")?\s*fn\s+(\w+)\s*\((.*?)\)\s*(?:->\s*([^;]+?))?\s*\);', re.S)
ALIAS = re.compile(r'pub type (\w+)\s*=\s*([^;]+);')
STRUCT = re.compile(r'((?:#\[[^\n]*\]\s*)*)pub (struct|union) (\w+)\s*(?:\{(.*?)\n\}|\(pub ([^)]*)\);)', re.S)
FIELD = re.compile(r'pub (?:r#)?\w+\s*:\s*([^\n]+?),?\n')
SIZE = {'u8': 1, 'i8': 1, 'bool': 1, 'u16': 2, 'i16': 2, 'u32': 4, 'i32': 4, 'f32': 4, 'u64': 8, 'i64': 8, 'f64': 8, 'usize': 4,
        'isize': 4, 'BOOL': 4, 'BOOLEAN': 1, 'HRESULT': 4, 'NTSTATUS': 4, 'GUID': 16, 'PCSTR': 4, 'PCWSTR': 4, 'PSTR': 4, 'PWSTR': 4, 'BSTR': 4, 'HSTRING': 4}

funcs, types = [], collections.defaultdict(set)
for path in glob.glob(root + '/**/*.rs', recursive=True):
    s = open(path, encoding='utf-8').read()
    funcs += FN.findall(s)
    for n, t in ALIAS.findall(s):
        types[n].add(('alias', t.strip()))
    for attr, kind, n, body, single in STRUCT.findall(s):
        if 'x86_64' in attr and 'target_arch = "x86"' not in attr:
            continue                        # (another shape on 64-bit Windows: the 32-bit one counts here)
        types[n].add((kind + (':packed' if 'packed' in attr else ''), body + '\n' if body else 'pub x: ' + single + '\n'))


def split(a):
    """'a : T, b : [u8; 4]' -> its types"""
    out, depth, cur = [], 0, ''
    for c in a:
        depth += c in '([<{'
        depth -= c in ')]}'
        depth -= c == '>' and not cur.endswith('-')
        if c == ',' and not depth:
            out.append(cur)
            cur = ''
        else:
            cur += c
    out.append(cur)
    return [x.split(':', 1)[1].strip() for x in out if ':' in x]


def size(t, seen=()):
    """(size, alignment) in a 32-bit program, or None: not known for certain"""
    t = t.strip()
    if t.startswith(('*', 'Option<', 'core::option::Option<', 'unsafe ', 'extern ')):
        return 4, 4
    m = re.match(r'^\[(.+);\s*(\d+)\]$', t)
    if m:
        e = size(m[1], seen)
        return e and (e[0] * int(m[2]), e[1])
    n = t.split('::')[-1]
    if n in SIZE:
        return SIZE[n], min(SIZE[n], 8) if n != 'GUID' else 4
    if n in seen:
        return None
    r = set()
    for kind, body in types.get(n, ()):
        if kind == 'alias':
            r.add(size(body, seen + (n,)))
            continue
        total, align = 0, 1
        for f in FIELD.findall(body):
            e = size(f, seen + (n,))
            if not e:
                total = None
                break
            a = 1 if 'packed' in kind else e[1]
            align = max(align, a)
            total = max(total, e[0]) if kind.startswith('union') else (total + a - 1) // a * a + e[0]
        r.add(total is not None and ((total + align - 1) // align * align, align) or None)
    return r.pop() if len(r) == 1 else None


KIND = {'BOOL': 'bool', 'BOOLEAN': 'bool', 'HRESULT': 'hresult', 'NTSTATUS': 'ntstatus', 'WIN32_ERROR': 'error', 'CONFIGRET': 'cr', 'RPC_STATUS': 'rpc'}


def kind(r):
    if not r or r == '!':
        return 'void'
    n = r.split('::')[-1]
    if n in KIND:
        return KIND[n]
    if r.startswith('*'):
        return 'pointer'
    if n == 'HANDLE' or re.match(r'^(PCW?STR|PW?STR|HSTRING|BSTR)$', n):
        return 'pointer'
    e = size(r)
    if {a for k, a in types.get(n, ()) if k == 'alias'} & {'*mut core::ffi::c_void', '*const core::ffi::c_void'}:
        return 'pointer'
    if n in SIZE:
        return n                            # u32, i32: a status, a count...: not known from this
    t = n
    while len(types.get(t, ())) == 1 and next(iter(types[t]))[0] == 'alias':
        t = next(iter(types[t]))[1]
    if t in ('isize', 'usize'):
        return 'pointer'                    # (a handle)
    return 'enum%d' % e[0] if t in SIZE and e else 'other'


rows = {}
for dll, conv, name, args, ret in funcs:
    sizes = [size(a) for a in split(args)] if '...' not in args else [None]
    n = sum((s[0] + 3) // 4 * 4 for s in sizes) if all(sizes) else -1
    row = (name, dll.lower(), kind(ret), str(n) if conv == 'system' else 'c')
    # (one function in two places with two shapes: nothing certain)
    rows[name] = row if name not in rows or rows[name][2:] == row[2:] else (name, dll.lower(), row[2] if rows[name][2] == row[2] else 'other', '-1')
print('# Functions of the Windows API: name, DLL, kind of result, bytes of arguments in a 32-bit program (c: cdecl, the caller\n# takes them off again; -1: not known).')
print('# Made by tools/winsigs.py from the crate windows-sys %s of https://github.com/microsoft/windows-rs (commit %s),' % (version, commit))
print('# (c) Microsoft Corporation, MIT licence (third_party/winsigs/LICENSE.txt).')
for n in sorted(rows):
    print('\t'.join(rows[n]))
