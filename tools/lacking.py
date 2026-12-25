#!/usr/bin/env python3
"""Writes src/vxno/lacking.txt: the functions these Windows lack and VistaExt has no code for, and how each says
that it is not supported.

    python3 -I tools/lacking.py <folder with lacks-vista.csv, lacks-7.csv, lacks-8.csv, lacks-8.1.csv> > src/vxno/lacking.txt

The .csv files are from "vxctl lacks" on real Windows with VistaExt. What VistaExt has code for by the time of a build
is left out then (tools/gen.py lacking). A function goes on the list only if a caller can see from its result that it
did not work: what a u32 means is decided here, by DLL, from Microsoft Learn. Not on the list, a program that imports it
does not start, as before.
"""
import csv
import re
import sys

SIGS = 'third_party/winsigs/winsigs.txt'
# kinds of result that say themselves what they are
SAME = {'hresult': 'hresult', 'error': 'error', 'bool': 'bool', 'u8': 'bool', 'ntstatus': 'ntstatus', 'cr': 'cr', 'rpc': 'rpc', 'pointer': 'null'}
# u32, i32: a Win32 error (ERROR_CALL_NOT_IMPLEMENTED) in these DLLs, as far as SPECIAL has nothing else
ERRORS = set('''clusapi fwpuclnt dhcpsapi wdspxe resutils peerdist wlanapi tdh wsmsvc wdstptc mprapi netapi32 iphlpapi winhttp
    firewallapi dnsapi wdsbp msi httpapi wcmapi sechost rasapi32 ntlanman cscapi ws2_32 eappprxy eapphost eappcfg wininet wnvapi
    api-ms-win-eventing-tdh-l1-1-2'''.split())
SPECIAL = {
    # a number of things: none ("0": 0, and the last error says why)
    'ClusterGetEnumCountEx': 'zero', 'ClusterGroupGetEnumCountEx': 'zero', 'ClusterGroupSetGetEnumCount': 'zero',
    'ClusterNodeGetEnumCountEx': 'zero', 'ClusterResourceGetEnumCountEx': 'zero',
    'GlobalAddAtomExA': 'zero', 'GlobalAddAtomExW': 'zero', 'GetSystemWow64Directory2A': 'zero', 'GetSystemWow64Directory2W': 'zero',
    'SetIoRateControlInformationJobObject': 'zero', 'QueryIoRateControlInformationJobObject': 'zero', 'WebAuthNGetApiVersionNumber': 'zero',
    # CF_PLACEHOLDER_STATE_NO_STATES: "not a placeholder", which is true of every file here
    'CfGetPlaceholderStateFromAttributeTag': 'zero', 'CfGetPlaceholderStateFromFileInfo': 'zero', 'CfGetPlaceholderStateFromFindData': 'zero',
    # INVALID_HANDLE_VALUE, INVALID_PROCESSTRACE_HANDLE
    'CreateFileFromAppW': 'minus1', 'FindFirstFileExFromAppW': 'minus1', 'OpenCommPort': 'minus1', 'OpenTraceFromBufferStream': 'minus1',
    'OpenTraceFromFile': 'minus1', 'OpenTraceFromRealTimeLogger': 'minus1', 'OpenTraceFromRealTimeLoggerWithAllocationOptions': 'minus1',
    'EnableThreadProfiling': 'error', 'DisableThreadProfiling': 'error', 'QueryThreadProfiling': 'error', 'ReadThreadProfilingData': 'error',
    'GetCommPorts': 'error', 'MsiGetComponentPathExA': None, 'MsiGetComponentPathExW': None, 'GetDefaultCompartmentId': None,
    'DnsServiceBrowse': 'error', 'DnsServiceResolve': 'error',
    'SCardGetDeviceTypeIdA': 'scard', 'SCardGetDeviceTypeIdW': 'scard', 'SCardGetReaderDeviceInstanceIdW': 'scard', 'SCardAudit': 'scard',
    # exported by another name only (SystemFunction036, 040, 041)
    'RtlGenRandom': None, 'RtlEncryptMemory': None, 'RtlDecryptMemory': None,
    # nothing can be wrong about it: it must work or not be there
    'RtlEthernetAddressToStringA': None, 'RtlEthernetAddressToStringW': None, 'SymFunctionTableAccess64AccessRoutines': None,
    'WebAuthNGetErrorName': None,
}
# no result: only what gives something back that nobody can have got here
GIVES_BACK = re.compile(r'Free|Close|Delete|Destroy|Release|Cancel|Unregister|Uninitialize|AbortHandle')
NOT_ISSUED = {'WSManCloseCommand', 'WebSocketDeleteHandle', 'WebSocketAbortHandle'}      # (they answer by a callback, or need real code)

sigs = {}
for line in open(SIGS, encoding='utf-8'):
    if line[0] != '#':
        name, dll, kind, size = line.rstrip('\n').split('\t')
        sigs[name] = kind, size
rows, out, why = {}, [], {}
for flag, v in zip('v781', ('vista', '7', '8', '8.1')):
    for r in csv.DictReader(open('%s/lacks-%s.csv' % (sys.argv[1], v), encoding='utf-8-sig')):
        rows.setdefault(r['function'], [r['DLL'].lower(), ''])[1] += flag
for name in sorted(rows):
    dll, on = rows[name]
    if name not in sigs or not re.match(r'^\w+$', name):
        continue
    kind, size = sigs[name]
    stem = dll.rsplit('.', 1)[0]
    if name in SPECIAL:
        a = SPECIAL[name]
    elif kind == 'void':
        a = 'nothing' if GIVES_BACK.search(name) and name not in NOT_ISSUED else None
    elif kind in ('u32', 'i32') or kind == 'other' and stem == 'fwpuclnt':
        a = 'error' if stem in ERRORS else None
    else:
        a = SAME.get(kind)
    if a:
        out.append((name, on, a, size))
    else:
        why[name] = stem
print('# What these Windows lack and VistaExt has no code for: function, where it is missing (v 7 8 1: Vista, 7, 8, 8.1), how it says')
print('# "not supported", bytes of arguments in a 32-bit program (c: cdecl; -1: not known). Made by tools/lacking.py.')
for r in out:
    print('\t'.join(r))
print('%d on the list; left out, result unclear: %s' % (len(out), ' '.join('%s/%s' % x for x in sorted(why.items()))), file=sys.stderr)
