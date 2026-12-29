"""Generate .def files for VistaExt DLLs.

Companion DLLs (kernelvx, uservx, ...) export:
  * every vx_<Name> function compiled into them, as <Name>
  * every other name the original DLL is known to export, forwarded to the
    original Vista DLL. Name lists come from the real Windows Vista and 7 DLLs
    (third_party/winexports), Wine's builds of those DLLs and the names
    One-Core-API's api-set specs reference.
vxapi.dll forwards every function of every API set to the companion or
system DLL that has it on this Windows.
"""
import argparse, glob, os, re, subprocess, sys

sys.path.insert(0, os.path.dirname(__file__))
from peexp import PE

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SPECS = os.path.join(ROOT, 'third_party', 'oca-apisets')
WINEXPORTS = os.path.join(ROOT, 'third_party', 'winexports')
WINENAMES = os.path.join(ROOT, 'third_party', 'winenames')
WINEDIR = {'i686': '/usr/lib/wine/i386-windows', 'x86_64': '/usr/lib/wine/x86_64-windows'}
SPEC_ARCH = {'i686': 'i386', 'x86_64': 'x86_64'}

# where api-set forwards point on Vista
TARGET_MAP = {'kernel32': 'kernelvx', 'kernelex': 'kernelvx', 'kernelbase': 'kernelvx',
              'advapi32': 'advapivx', 'advapinew': 'advapivx',
              'user32': 'uservx', 'shell32': 'shellvx', 'd3dkmt': 'gdivx',
              'gdi32': 'gdivx', 'version': 'versvx', 'powrprof': 'powrvx', 'dwmapi': 'dwmvx', 'dcomp': 'dcvx',
              'mfplat': 'mfpvx', 'mf': 'mx', 'uxtheme': 'uxtvx',
              'ntdll': 'ntvx', 'ws2_32': 'ws2vx', 'cfgmgr32': 'cfgmgrvx', 'ole32': 'olevx'}
# functions One-Core-API's specs leave out of a contract
APISET_EXTRA = {
    'api-ms-win-core-winrt-l1-1-0': {'RoRevokeActivationFactories': 'combase', 'RoUnregisterForApartmentShutdown': 'combase',
                                     'RoRegisterForApartmentShutdown': 'combase'},
    # a program's own C runtime (ucrtbase of the Windows 11 SDK: Zoom, Java 21) imports it
    'api-ms-win-core-fibers-l1-1-1': {'IsThreadAFiber': 'kernelvx'},
    'api-ms-win-core-wow64-l1-1-1': {'IsWow64Process2': 'kernelvx'},
    'api-ms-win-core-com-l1-1-0': {'CoGetApartmentType': 'olevx'},
    'api-ms-win-core-processthreads-l1-1-2': {'GetThreadInformation': 'kernelvx'},
    'api-ms-win-core-processthreads-l1-1-3': {'GetProcessDefaultCpuSets': 'kernelvx', 'GetThreadSelectedCpuSets': 'kernelvx'},
    'api-ms-win-core-windowserrorreporting-l1-1-1': {'WerRegisterExcludedMemoryBlock': 'kernelvx', 'WerUnregisterExcludedMemoryBlock': 'kernelvx'},
}
# x64-only extra exports for existing API-set specs
APISET_EXTRA_X64 = {
    'api-ms-win-core-rtlsupport-l1-2-0': {'RtlAddGrowableFunctionTable': 'ntvx', 'RtlDeleteGrowableFunctionTable': 'ntvx', 'RtlGrowFunctionTable': 'ntvx'},
}
# Newer contracts One-Core-API has no spec for: (the contract it extends, added functions)
# Note: api-ms-win-core-memory-l1-1-5/6 (VirtualAlloc2/MapViewOfFile3/UnmapViewOfFile2)
# and api-ms-win-core-console-l1-2-1 (CreatePseudoConsole) are intentionally omitted:
# V8/Chromium/Electron probe for VirtualAlloc2/placeholder contracts and CHECK-crash on
# VirtualFree(MEM_RELEASE | MEM_PRESERVE_PLACEHOLDER), and terminals probe ConPTY.
APISET_NEW = {
    'api-ms-win-core-fibers-l1-1-2': ('api-ms-win-core-fibers-l1-1-1', {'FlsGetValue2': 'kernelvx'}),
    'api-ms-win-power-setting-l1-1-1': ('api-ms-win-power-setting-l1-1-0',
                                        {'PowerRegisterForEffectivePowerModeNotifications': 'kernelvx',
                                         'PowerUnregisterFromEffectivePowerModeNotifications': 'kernelvx'}),
    'api-ms-win-core-memory-l1-1-7': ('api-ms-win-core-memory-l1-1-4', {'CreateFileMapping2': 'kernelvx'}),
    'api-ms-win-core-sysinfo-l1-2-3': ('api-ms-win-core-sysinfo-l1-2-1', {
        'SetComputerNameA': 'kernelvx', 'SetComputerNameW': 'kernelvx', 'SetComputerNameExA': 'kernelvx'}),
    'api-ms-win-core-com-l1-1-2': ('api-ms-win-core-com-l1-1-1', {'CoFileTimeNow': 'olevx'}),
    'api-ms-win-shcore-scaling-l1-1-2': ('api-ms-win-shcore-scaling-l1-1-1', {'GetDpiForShellUIComponent': 'shcore'}),
    'api-ms-win-security-base-l1-2-2': ('api-ms-win-security-base-l1-2-0', {'DeriveCapabilitySidsFromName': 'advapivx'}),
    'api-ms-win-core-file-l1-2-4': ('api-ms-win-core-file-l1-2-2', {'GetTempPath2A': 'kernelvx', 'GetTempPath2W': 'kernelvx'}),
    'api-ms-win-core-processthreads-l1-1-7': ('api-ms-win-core-processthreads-l1-1-3', {'GetMachineTypeAttributes': 'kernelvx'}),
    'api-ms-win-core-processthreads-l1-1-8': ('api-ms-win-core-processthreads-l1-1-7', {'TlsGetValue2': 'kernelvx'}),
    'api-ms-win-core-processsnapshot-l1-1-0': (None, {
        'PssCaptureSnapshot': 'kernelvx', 'PssDuplicateSnapshot': 'kernelvx', 'PssFreeSnapshot': 'kernelvx',
        'PssQuerySnapshot': 'kernelvx', 'PssWalkMarkerCreate': 'kernelvx', 'PssWalkMarkerFree': 'kernelvx',
        'PssWalkSnapshot': 'kernelvx'}),
    'api-ms-win-core-xstate-l2-1-1': ('api-ms-win-core-xstate-l2-1-0', {'InitializeContext2': 'kernelvx'}),
    'api-ms-win-core-processtopology-obsolete-l1-1-1': ('api-ms-win-core-processtopology-obsolete-l1-1-0', {'GetActiveProcessorGroupCount': 'kernelvx'}),
    'api-ms-win-core-systemtopology-l1-1-1': ('api-ms-win-core-systemtopology-l1-1-0', {'GetNumaProximityNodeEx': 'kernelvx'}),
    'api-ms-win-core-localization-l1-2-3': ('api-ms-win-core-localization-l1-2-2', {'GetUserDefaultGeoName': 'kernelvx', 'GetGeoInfoEx': 'kernelvx'}),
    'api-ms-win-core-kernel32-legacy-l1-1-6': ('api-ms-win-core-kernel32-legacy-l1-1-5', {'GetMaximumProcessorCount': 'kernelvx'}),
    'api-ms-win-core-datetime-l1-1-2': ('api-ms-win-core-datetime-l1-1-1', {'GetDurationFormatEx': 'kernelvx'}),
    'api-ms-win-core-libraryloader-l1-2-3': ('api-ms-win-core-libraryloader-l1-2-2', {'EnumResourceNamesA': 'kernelvx'}),
    'api-ms-win-core-namedpipe-l1-2-1': ('api-ms-win-core-namedpipe-l1-2-0', {
        'GetNamedPipeHandleStateW': 'kernelvx', 'GetNamedPipeInfo': 'kernelvx'}),
    'api-ms-win-core-namedpipe-l1-2-2': ('api-ms-win-core-namedpipe-l1-2-1', {'CallNamedPipeW': 'kernelvx'}),
    'api-ms-win-core-registry-l1-1-1': ('api-ms-win-core-registry-l1-1-0', {
        'RegDeleteKeyValueA': 'advapivx', 'RegDeleteKeyValueW': 'advapivx',
        'RegSetKeyValueA': 'advapivx', 'RegSetKeyValueW': 'advapivx'}),
    'api-ms-win-core-registry-l1-1-2': ('api-ms-win-core-registry-l1-1-1', {
        'RegQueryMultipleValuesA': 'advapivx', 'RegQueryMultipleValuesW': 'advapivx'}),
    'api-ms-win-core-shutdown-l1-1-1': ('api-ms-win-core-shutdown-l1-1-0', {'InitiateShutdownW': 'advapivx'}),
    'api-ms-win-core-string-l2-1-1': ('api-ms-win-core-string-l2-1-0', {'SHLoadIndirectString': 'shlwapi'}),
    'api-ms-win-core-windowserrorreporting-l1-1-3': ('api-ms-win-core-windowserrorreporting-l1-1-1', {
        'RegisterApplicationRestart': 'kernelvx', 'UnregisterApplicationRestart': 'kernelvx'}),
    'api-ms-win-core-wow64-l1-1-3': ('api-ms-win-core-wow64-l1-1-1', {
        'Wow64GetThreadContext': 'kernelvx', 'Wow64SetThreadContext': 'kernelvx', 'Wow64SuspendThread': 'kernelvx'}),
    'api-ms-win-core-commandlinetoargv-l1-1-0': (None, {'CommandLineToArgvW': 'shellvx'}),
    'api-ms-win-core-debug-minidump-l1-1-0': (None, {'MiniDumpWriteDump': 'dbghelp'}),
    'api-ms-win-security-dpapi-l1-1-0': (None, {
        'CryptProtectData': 'crypt32', 'CryptUnprotectData': 'crypt32',
        'CryptProtectMemory': 'crypt32', 'CryptUnprotectMemory': 'crypt32'}),
}
# (One-Core-API has no spec of this one at all. These four are what
# advapi32 has in ANSI beside api-ms-win-security-sddl-l1-1-0.)
APISET_NEW['api-ms-win-security-sddl-ansi-l1-1-0'] = (None, {n: 'advapivx' for n in (
    'ConvertSidToStringSidA', 'ConvertStringSidToSidA', 'ConvertSecurityDescriptorToStringSecurityDescriptorA',
    'ConvertStringSecurityDescriptorToSecurityDescriptorA')})
APISET_EXTRA['api-ms-win-core-psm-appnotify-l1-1-0'] = {'RegisterAppStateChangeNotification': 'kernelvx',
                                                        'UnregisterAppStateChangeNotification': 'kernelvx'}
# functions a contract's spec sends to a DLL these Windows lack them in, which
# VistaExt has elsewhere (feature staging: SHCore of Windows 10)
APISET_OVERRIDE = {
    'api-ms-win-core-featurestaging-l1-1-0': {n: 'kernelvx' for n in (
        'GetFeatureEnabledState', 'RecordFeatureError', 'RecordFeatureUsage',
        'SubscribeFeatureStateChangeNotification', 'UnsubscribeFeatureStateChangeNotification')},
    'api-ms-win-core-apiquery-l1-1-0': {'ApiSetQueryApiSetPresence': 'ntvx'},
}
APISET_NEW['api-ms-win-core-featurestaging-l1-1-1'] = ('api-ms-win-core-featurestaging-l1-1-0', {'GetFeatureVariant': 'kernelvx'})
APISET_NEW['api-ms-win-devices-query-l1-1-0'] = (None, {n: 'cfgmgrvx' for n in ('DevGetObjectProperties', 'DevFreeObjectProperties')})
APISET_NEW['api-ms-win-core-apiquery-l2-1-0'] = (None, {'IsApiSetImplemented': 'kernelvx'})
_fromapp = [n + 'FromAppW' for n in ('CopyFile', 'CreateDirectory', 'CreateFile', 'DeleteFile', 'FindFirstFileEx', 'GetFileAttributesEx',
                                     'MoveFile', 'RemoveDirectory', 'ReplaceFile', 'SetFileAttributes')] + ['CreateFile2FromAppW']
APISET_NEW['api-ms-win-core-file-fromapp-l1-1-0'] = (None, {n: 'kernelvx' for n in _fromapp})
# Sets whose functions a DLL may import, but whose name is not given out: who asks for it
# has another way, which is better here (I/O rings: src/kernelvx/ioring.c)
APISET_IMPORT_ONLY = {n: 'kernelvx' for n in (
    'QueryIoRingCapabilities', 'IsIoRingOpSupported', 'CreateIoRing', 'GetIoRingInfo', 'SubmitIoRing', 'CloseIoRing',
    'PopIoRingCompletion', 'SetIoRingCompletionEvent', 'BuildIoRingCancelRequest', 'BuildIoRingReadFile',
    'BuildIoRingRegisterFileHandles', 'BuildIoRingRegisterBuffers',
    # and what sets of Windows 10 and 11 add to one that is there (src/kernelvx/new11.c, absent.c)
    'QueryVirtualMemoryInformation', 'SetProcessValidCallTargets', 'AllocateUserPhysicalPages2',
    'GetThreadEnabledXStateFeatures', 'EnableProcessOptionalXStateFeatures', 'GetNumaNodeProcessorMask2', 'SetSystemTimeAdjustmentPrecise',
    'QueryAuxiliaryCounterFrequency', 'ConvertAuxiliaryCounterToPerformanceCounter', 'ConvertPerformanceCounterToAuxiliaryCounter',
    'GetCommPorts', 'OpenCommPort', 'GetDeveloperDriveEnablementState', 'IsProcessInIsolatedContainer', 'IsProcessInWDAGContainer',
    'GetGamingDeviceModelInformation', 'GetSystemWow64Directory2A', 'GetSystemWow64Directory2W', 'GetCurrentPackagePath2',
    'GetCurrentPackageInfo2', 'GetPackageInfo2', 'GetPackagePathByFullName2', 'GetStagedPackagePathByFullName2',
    'GetApplicationUserModelIdFromToken', 'VerifyPackageRelativeApplicationId', 'VerifyApplicationUserModelId', 'VerifyPackageId')}
APISET_NEW['api-ms-win-core-file-l1-2-5'] = ('api-ms-win-core-file-l1-2-4', {n: 'kernelvx' for n in (
    'CreateDirectory2A', 'CreateDirectory2W', 'RemoveDirectory2A', 'RemoveDirectory2W', 'DeleteFile2A', 'DeleteFile2W',
    'CreateFile3', 'AreShortNamesEnabled')})
# what only VistaExt's companion for Vista and 7 has (Windows 8's own DLL has
# it: there the contract forwards to Windows, from the stub rule below)
APISET_EXTRA_OLD = {
    'api-ms-win-power-base-l1-1-0': {'PowerRegisterSuspendResumeNotification': 'powrvx',
                                     'PowerUnregisterSuspendResumeNotification': 'powrvx'},
}
SKIP_TARGETS = {'ole'}
COMPANIONS = set(TARGET_MAP.values()) | {'combase', 'shcore'}

# DLLs this Windows does not have, which VistaExt builds under names of its
# own (src/common/companions.h, VX_NEWDLLS): programs VistaExt does not run
# must never find a "shcore.dll" Windows lacks. Every forwarder to one of
# them, and its own library name, uses the private name. (Vista has no
# kernelbase: kernelvx is what VistaExt's kernelbase would forward to.)
PRIVATE = {
    'vista': {'combase': 'combvx', 'dcomp': 'dcvx', 'shcore': 'shcrvx', 'd3d12': 'd3dvx', 'dxcore': 'dxcrvx',
              'xinput1_4': 'xinpvx', 'icuuc': 'icuvx', 'kernelbase': 'kernelvx', 'bcryptprimitives': 'bcryptprimvx', 'dpapi': 'dpvx', 'websocket': 'websockvx'},
    'win7': {'combase': 'combvx', 'dcomp': 'dcvx', 'shcore': 'shcrvx', 'd3d12': 'd3dvx', 'dxcore': 'dxcrvx',
             'xinput1_4': 'xinpvx', 'icuuc': 'icuvx', 'dpapi': 'dpvx', 'websocket': 'websockvx'},
    'win8': {'shcore': 'shcrvx', 'dcomp': 'dcvx', 'd3d12': 'd3dvx', 'dxcore': 'dxcrvx', 'icuuc': 'icuvx'},
}
for _o in PRIVATE:      # Windows 8.1's
    PRIVATE[_o].update({'dbgcore': 'dbgcvx', 'xaudio2_9': 'xa2vx', 'atlthunk': 'atlvx', 'rtworkq': 'rtwqvx', 'mdmregistration': 'mdmvx', 'wldp': 'wlvx'})
    if _o != 'win8':
        PRIVATE[_o].update({'rometadata': 'romvx', 'ninput': 'ninvx'})
_OS = None      # this run's Windows (set from --os)


def private(dll):
    """The file name VistaExt gives <dll> on this build's Windows."""
    return PRIVATE.get(_OS, {}).get(dll.lower(), dll)


def private_fwd(target):
    """'combase.RoInitialize' -> 'combvx.RoInitialize' where combase is VistaExt's.
    '!dll.func': Windows' own DLL (tools/apicheck.py --fixes), kept as it is."""
    if target.startswith('!'):
        return target[1:]
    dll, _, func = target.partition('.')
    return '%s.%s' % (private(dll), func) if func else target


LINE = re.compile(r'^\s*(@|\d+)\s+(\w+)\s+(.*)$')


def spec_entries(path, arch):
    """Yield (export_name, target_dll, target_func) from a Wine-style .spec."""
    for raw in open(path, encoding='latin1'):
        line = raw.split('#')[0].split(';')[0].strip()
        m = LINE.match(line)
        if not m or m.group(2) in ('stub', 'extern', 'variable'):
            continue
        rest = m.group(3).split()
        flags = [r for r in rest if r.startswith('-')]
        rest = [r for r in rest if not r.startswith('-')]
        if any(f == '-noname' for f in flags):
            continue
        ok = True
        for f in flags:
            if f.startswith('-arch='):
                archs = f[6:].split(',')
                neg = [a[1:] for a in archs if a.startswith('!')]
                pos = [a for a in archs if not a.startswith('!')]
                sa = SPEC_ARCH[arch]
                aliases = {sa, 'win32' if arch == 'i686' else 'win64'}
                if neg and aliases & set(neg):
                    ok = False
                if pos and not aliases & set(pos):
                    ok = False
        if not ok or not rest:
            continue
        name = rest[0].split('(')[0]
        joined = ' '.join(rest)
        if ')' in joined:
            after = joined[joined.find(')') + 1:].strip()
        else:
            after = ''
        if not after or '.' not in after:
            continue
        dll, func = after.split('.', 1)
        yield name, dll.lower(), func


def spec_stubs(path, arch):
    """Names a .spec lists as "stub" (One-Core-API has no code for them),
    with the same -arch rules as spec_entries."""
    for raw in open(path, encoding='latin1'):
        line = raw.split('#')[0].split(';')[0].strip()
        m = LINE.match(line)
        if not m or m.group(2) != 'stub':
            continue
        rest = m.group(3).split()
        flags = [r for r in rest if r.startswith('-')]
        rest = [r for r in rest if not r.startswith('-')]
        if not rest or '-noname' in flags:
            continue
        ok = True
        for f in flags:
            if f.startswith('-arch='):
                archs = f[6:].split(',')
                sa = SPEC_ARCH[arch]
                aliases = {sa, 'win32' if arch == 'i686' else 'win64'}
                neg = {x[1:] for x in archs if x.startswith('!')}
                pos = {x for x in archs if not x.startswith('!')}
                if (neg and aliases & neg) or (pos and not aliases & pos):
                    ok = False
        if ok:
            yield rest[0].split('(')[0]


def oca_refs(dlls, arch):
    names = set()
    for p in glob.glob(os.path.join(SPECS, '*.spec')):
        for _, dll, func in spec_entries(p, arch):
            if dll in dlls:
                names.add(func)
    return names


def real_exports(dll, where=None):
    """Names the real Windows DLL exports; where = 'vista', 'win7', 'win8', 'win8-64', etc."""
    p = os.path.join(WINEXPORTS, dll + '.txt')
    out = set()
    bare = where.split('-', 1)[0] if where and '-' in where else None
    if os.path.exists(p):
        for line in open(p):
            if line.startswith('#') or not line.strip():
                continue
            parts = line.split()
            name, on = parts[0], parts[1].split(',') if len(parts) > 1 else []
            if not where:
                out.add(name)
            elif bare:
                if where in on or bare in on:
                    out.add(name)
            elif any(t == where or t.startswith(where + '-') for t in on):
                out.add(name)
    return out


def wine_exports(dll, arch):
    """The names Wine's build of a DLL exports, from the project's own copy of
    the list: the same source gives the same DLLs whatever Wine is installed."""
    out = set()
    p = os.path.join(WINENAMES, dll + '.txt')
    if os.path.exists(p):
        for line in open(p):
            if line.strip() and not line.startswith('#'):
                name, where = line.split()
                if arch in where.split(','):
                    out.add(name)
    return out


# DLLs whose names from Wine are used (python3 -I tools/gen.py winenames)
WINE_DLLS = ('kernel32', 'user32', 'advapi32', 'shell32', 'ntdll', 'ws2_32', 'cfgmgr32', 'ole32', 'version',
             'bcryptprimitives', 'combase', 'shcore', 'shlwapi')
# names newer Wine versions have and none of Vista, 7 and 8
WINE_SKIP = {'kernel32': {'IsEnclaveTypeSupported'}}


def cmd_winenames():
    """Write third_party/winenames from the Wine installed here. Only after a
    look at the difference: a new name becomes an export of a companion."""
    os.makedirs(WINENAMES, exist_ok=True)
    for dll in WINE_DLLS:
        names = {}
        for arch in sorted(WINEDIR):
            for n in PE(os.path.join(WINEDIR[arch], dll + '.dll')).exports():
                if not n.startswith(('wine_', '__wine', 'Wine')) and n not in WINE_SKIP.get(dll, ()):
                    names.setdefault(n, []).append(arch)
        with open(os.path.join(WINENAMES, dll + '.txt'), 'w') as o:
            o.write('# Names exported by Wine\'s %s.dll, and by which build (tools/gen.py winenames).\n' % dll)
            for n in sorted(names):
                o.write('%s %s\n' % (n, ','.join(names[n])))
        print('%s: %d names' % (dll, len(names)))


def impl_symbols(objs, arch):
    """vx_ (and vxc_) functions defined in the objects: {Name: linker symbol}."""
    out, cdecl = {}, {}
    nm = subprocess.run(['llvm-nm', '--defined-only', '-g'] + objs, capture_output=True, text=True, check=True).stdout
    for line in nm.splitlines():
        parts = line.split()
        if len(parts) < 3 or parts[1] not in ('T', 't'):
            continue
        sym = parts[2]
        # vxc_: a function under a C library's own name, called __cdecl (ICU's ucnv_open)
        m = re.match(r'^_?vxc_(\w+)$', sym)
        if m:
            cdecl[m.group(1)] = sym[1:] if arch == 'i686' else sym
            continue
        if arch == 'i686':
            m = re.match(r'^_vx_(\w+?)@(\d+)$', sym)
            if m:
                out[m.group(1)] = 'vx_%s@%s' % (m.group(1), m.group(2))
        else:
            m = re.match(r'^vx_(\w+)$', sym)
            if m:
                out[m.group(1)] = sym
    # what a DLL's files share among themselves must not be called vx_...: the
    # 64-bit builds exported eleven such helpers once (allow real BSD Winsock names)
    bsd = {'accept', 'bind', 'closesocket', 'connect', 'getpeername', 'getsockname', 'recv', 'setsockopt', 'socket'}
    helpers = sorted(n for n in out if n[0].islower() and n not in bsd)
    if helpers:
        sys.exit('exported by mistake (a helper called vx_...): ' + ', '.join(helpers))
    out.update(cdecl)
    return out


def other_os_only(dll, os_, arch=None):
    """Names the real DLL has only on another Windows or architecture (e.g.
    32-bit-only dbghelp exports like MapDebugInformation): the companion for
    this Windows/arch must not forward them (they'd point at nothing)."""
    if not os_:
        return set()
    tag = '%s-%s' % (os_, '32' if arch == 'i686' else '64') if arch else os_
    return real_exports(dll) - real_exports(dll, tag)


# companion -> the Windows DLL it stands in for
BASE = {'kernelvx': 'kernel32', 'uservx': 'user32', 'advapivx': 'advapi32', 'shellvx': 'shell32',
        'bcryptprimvx': 'bcryptprimitives', 'ntvx': 'ntdll', 'ws2vx': 'ws2_32', 'cfgmgrvx': 'cfgmgr32',
        'olevx': 'ole32', 'versvx': 'version',
        'dxvx': 'dxgi', 'dnsvx': 'dnsapi', 'winhtvx': 'winhttp', 'uenvvx': 'userenv',
        'wintrvx': 'wintrust', 'gdivx': 'gdi32', 'd11vx': 'd3d11', 'bcryvx': 'bcrypt', 'dwrvx': 'dwrite',
        'ncryvx': 'ncrypt', 'tbx': 'tbs', 'dbghvx': 'dbghelp', 'httpvx': 'httpapi', 'mvx': 'msi', 'dwmvx': 'dwmapi',
        'netvx': 'netapi32', 'uiavx': 'uiautomationcore', 'powrvx': 'powrprof', 'mmdvx': 'mmdevapi',
        'mfpvx': 'mfplat', 'mx': 'mf', 'uxtvx': 'uxtheme', 'shlwvx': 'shlwapi', 'dcvx': 'dcomp',
        'd2vx': 'd2d1', 'cryvx': 'crypt32', 'cabvx': 'cabinet'}
# companions of several DLLs (their names do not clash; svx: Vista's build only)
MULTI = {'svx': ('secur32', 'credui', 'propsys', 'wtsapi32', 'wsdapi', 'newdev', 'tdh'), 'netvx': ('netapi32', 'iphlpapi', 'secur32')}
# companions whose forwarders come only from the real export lists (no Wine
# or One-Core-API names: every name of these DLLs is in third_party/winexports)
REAL_ONLY = {'dxvx', 'dnsvx', 'winhtvx', 'uenvvx', 'wintrvx', 'gdivx', 'd11vx', 'bcryvx', 'dwrvx', 'ncryvx', 'tbx', 'dbghvx', 'httpvx', 'mvx', 'dwmvx', 'netvx', 'uiavx', 'powrvx', 'mmdvx', 'mfpvx', 'mx', 'uxtvx', 'shlwvx', 'd2vx', 'cryvx', 'cabvx'}
# the oldest Windows VistaExt supports: a function it implements that this
# Windows has too is a deliberate wrapper (version reporting, GetProcAddress,
# CreateProcess...), kept on every build
OLDEST = 'vista'


# newer than the oldest Windows, and wrapped all the same (bcryvx: they take a
# pseudo-handle, which none of these Windows knows; kernelvx: Windows 10's
# longer list of protections and their thread form, which 8 refuses and
# Chromium's sandbox must not see refused, process.c; CreateProcessAsUserW,
# kernel32's since 7: the child's jobs)
WRAPPED = {'bcryvx': {'BCryptDeriveKeyPBKDF2', 'BCryptDeriveKeyCapi', 'BCryptKeyDerivation'},
           'kernelvx': {'GetProcessMitigationPolicy', 'SetProcessMitigationPolicy', 'SetThreadInformation',
                        'GetThreadInformation', 'SetProcessInformation', 'GetProcessInformation',
                        'CreateFileMappingFromApp', 'CreateProcessAsUserW'},
           'versvx': {'GetFileVersionInfoExA'}, 'netvx': {'CancelMibChangeNotify2'},
           'uservx': {'SetWindowCompositionAttribute', 'GetWindowCompositionAttribute'}}


# Names newer Windows export from one DLL that VistaExt implements in another
# companion: Windows 10's advapi32 has EnumDynamicTimeZoneInformation (its
# documented DLL), VistaExt has it in kernelvx; kernel32 has
# CheckTokenMembershipEx, VistaExt has it in advapivx. Where this build's
# Windows DLL lacks the name, the companion forwards it to VistaExt's other
# DLL (by its private name on this Windows), so a program importing it from
# the documented DLL loads. Where Windows has it, Windows' own stays.
CROSS = {
    'kernelvx': {'CheckTokenMembershipEx': 'advapivx', 'CheckTokenCapability': 'advapivx',
                 'CreateProcessAsUserA': 'advapivx'},
    'advapivx': {'EnumDynamicTimeZoneInformation': 'kernelvx',
                 'GetDynamicTimeZoneInformationEffectiveYears': 'kernelvx'},
    'olevx': {'CoRegisterActivationFilter': 'combase'},
    'powrvx': {'PowerSettingRegisterNotification': 'kernelvx', 'PowerSettingUnregisterNotification': 'kernelvx',
               'PowerDeterminePlatformRoleEx': 'kernelvx'},
    # ncrypt.dll passes bcrypt's functions on; the Rockstar Games Launcher imports 21 of
    # them there, BCryptHash (Windows 10) among them
    'ncryvx': {n: 'bcryvx' for n in (
        'BCryptCloseAlgorithmProvider', 'BCryptCreateHash', 'BCryptDecrypt', 'BCryptDeriveKeyCapi',
        'BCryptDeriveKeyPBKDF2', 'BCryptDestroyHash', 'BCryptDestroyKey', 'BCryptDuplicateHash',
        'BCryptDuplicateKey', 'BCryptEncrypt', 'BCryptFinishHash', 'BCryptGenRandom',
        'BCryptGenerateKeyPair', 'BCryptGenerateSymmetricKey', 'BCryptGetProperty', 'BCryptHash',
        'BCryptHashData', 'BCryptImportKey', 'BCryptImportKeyPair', 'BCryptKeyDerivation',
        'BCryptOpenAlgorithmProvider', 'BCryptSetProperty')},
    'mfpvx': {'MFGetSupportedMimeTypes': 'mx', 'MFGetSupportedSchemes': 'mx', 'MFCreateSourceResolver': 'mx'},
}
# Functions that Windows moved: here they lie in another of Windows' own DLLs
# ("Library Changes in Windows 7", Microsoft Learn: Vista's evr.dll has what
# mfplat.dll has since). Forwarded there where this Windows' DLL lacks them.
MOVED = {
    'mfpvx': {n: 'evr' for n in (
        'MFConvertColorInfoFromDXVA', 'MFConvertColorInfoToDXVA', 'MFConvertFromFP16Array', 'MFConvertToFP16Array',
        'MFCopyImage', 'MFCreateVideoMediaType', 'MFCreateVideoMediaTypeFromBitMapInfoHeader',
        'MFCreateVideoMediaTypeFromSubtype', 'MFCreateVideoMediaTypeFromVideoInfoHeader',
        'MFCreateVideoMediaTypeFromVideoInfoHeader2', 'MFGetPlaneSize', 'MFGetStrideForBitmapInfoHeader',
        'MFGetUncompressedVideoFormat', 'MFInitVideoFormat', 'MFInitVideoFormat_RGB')},
    # Vista's setupapi.dll has these functions of Windows 7's cfgmgr32.dll
    'cfgmgrvx': {n: 'setupapi' for n in (
        'CMP_GetBlockedDriverInfo', 'CMP_GetServerSideDeviceInstallFlags', 'CM_Apply_PowerScheme',
        'CM_Delete_Device_Interface_KeyA', 'CM_Delete_Device_Interface_KeyW', 'CM_Delete_Device_Interface_Key_ExA',
        'CM_Delete_Device_Interface_Key_ExW', 'CM_Delete_PowerScheme', 'CM_Duplicate_PowerScheme',
        'CM_Get_DevNode_Custom_PropertyA', 'CM_Get_DevNode_Custom_PropertyW', 'CM_Get_DevNode_Custom_Property_ExA',
        'CM_Get_DevNode_Custom_Property_ExW', 'CM_Import_PowerScheme', 'CM_Install_DevNodeW',
        'CM_Install_DevNode_ExW', 'CM_Is_Version_Available', 'CM_Is_Version_Available_Ex',
        'CM_Open_Device_Interface_KeyA', 'CM_Open_Device_Interface_KeyW', 'CM_Open_Device_Interface_Key_ExA',
        'CM_Open_Device_Interface_Key_ExW', 'CM_Request_Device_EjectA', 'CM_Request_Device_EjectW',
        'CM_Request_Device_Eject_ExA', 'CM_Request_Device_Eject_ExW', 'CM_RestoreAll_DefaultPowerSchemes',
        'CM_Restore_DefaultPowerScheme', 'CM_Set_ActiveScheme', 'CM_Write_UserPowerKey')},
}


def cross_forwards(comp, arch, impl, fwd, os_):
    """CROSS for this build: only names this Windows' own DLL lacks. Returns
    the names added (forward_fixes, made from Windows' DLLs alone, would drop
    them: no Windows DLL resolves them, VistaExt's does)"""
    added = set()
    if comp not in CROSS or not os_ or comp not in BASE:
        return added
    tag = '%s-%s' % (os_, '32' if arch == 'i686' else '64')
    here = real_exports(BASE[comp], tag)
    if comp == 'kernelvx':
        here = here | real_exports('kernelbase', tag)
    if not here:
        return added
    for n, target in CROSS[comp].items():
        if n not in impl and (n not in here or comp == 'ncryvx'):
            fwd[n] = '%s.%s' % (private(target), n)
            added.add(n)
    for n, dll in MOVED.get(comp, {}).items():
        if n not in impl and n not in here:
            fwd[n] = '%s.%s' % (dll, n)
            added.add(n)
    return added


def has_os_data(os_):
    """third_party/winexports lists this Windows (read from an installation)."""
    return bool(real_exports('kernel32', os_))


def native_newer(comp, os_):
    """{name: 'dll.name'}: what this build's Windows has but the oldest lacks.
    The companion forwards these to Windows instead of exporting its own
    (which then is not linked in at all: --gc-sections)."""
    out = {}
    if not os_ or os_ == OLDEST or comp not in BASE:
        return out
    dlls = [BASE[comp]] + (['kernelbase'] if comp == 'kernelvx' else [])
    # "the oldest lacks it" means none of these DLLs has it there: Vista has
    # no kernelbase at all, and what Windows 8 moved into kernelbase
    # (GetProcAddress, GetVersionExW, CreateProcessW...) is in Vista's
    # kernel32. Counting those as new forwarded VistaExt's wrappers away.
    oldest = set()
    for dll in dlls:
        oldest |= real_exports(dll, OLDEST)
    for dll in dlls:
        for n in real_exports(dll, os_) - oldest - WRAPPED.get(comp, set()):
            out.setdefault(n, '%s.%s' % (dll, n))
    return out


def forwards_for(comp, arch, outdir, os_=None):
    """Return {name: 'dll.func'} forwarders for a component."""
    f = forwards_all(comp, arch, outdir)
    base = BASE.get(comp)
    if base:
        for n in other_os_only(base, os_, arch):
            if f.get(n, '').split('.', 1)[0] == base:
                del f[n]
    if comp == 'kernelvx' and os_:
        tag = '%s-%s' % (os_, '32' if arch == 'i686' else '64')
        # Newer Windows' kernel32 has functions this Windows keeps only in
        # advapi32 (Windows 7 moved OpenProcessToken, SetThreadToken and the
        # Reg* functions there) or kernelbase (Windows 8 EnumDynamicTimeZoneInformation):
        # a program looking them up through kernelvx finds them cleanly.
        here_k, here_a = real_exports('kernel32', tag), real_exports('advapi32', tag)
        here_kb = real_exports('kernelbase', tag)
        for n in (real_exports('kernel32') - here_k) & here_a:
            if n not in f or f[n].split('.', 1)[0] == 'kernel32':
                f[n] = 'advapi32.' + n
        if here_kb:
            for n, tgt in list(f.items()):
                if tgt == 'kernel32.' + n and n not in here_k and n in here_kb:
                    f[n] = 'kernelbase.' + n
    return f


def forwards_all(comp, arch, outdir):
    f = {}
    simple = {'ntvx': 'ntdll', 'ws2vx': 'ws2_32', 'cfgmgrvx': 'cfgmgr32', 'olevx': 'ole32', 'versvx': 'version'}
    if comp in MULTI:
        tag = '%s-%s' % (_OS, '32' if arch == 'i686' else '64')
        # svx is sechost.dll too, whose functions lie in advapi32 on Vista
        for n in real_exports('sechost', 'win7') & real_exports('advapi32', tag) if comp == 'svx' else ():
            f[n] = 'advapivx.' + n
        for dll in MULTI[comp]:
            for n in real_exports(dll, tag):
                if not n.startswith('Dll'):
                    f[n] = '%s.%s' % (dll, n)
    elif comp in REAL_ONLY:
        dll = BASE[comp]
        for n in real_exports(dll):
            f[n] = '%s.%s' % (dll, n)
    elif comp in simple:
        dll = simple[comp]
        for n in wine_exports(dll, arch) | real_exports(dll):
            f[n] = '%s.%s' % (dll, n)
        if comp == 'olevx' and _OS == 'win8':           # it stands in for combase too (companions.h)
            for n in real_exports('combase', _OS):
                f.setdefault(n, 'combase.' + n)
    elif comp == 'kernelvx':
        for n in wine_exports('kernel32', arch) | oca_refs({'kernel32', 'kernelex', 'kernelbase'}, arch) | real_exports('kernel32'):
            f[n] = 'kernel32.' + n
        for n in list(f):
            if n.startswith('K32'):
                f[n] = 'psapi.' + n[3:]
    elif comp == 'uservx':
        for n in wine_exports('user32', arch) | oca_refs({'user32'}, arch) | real_exports('user32'):
            f[n] = 'user32.' + n
    elif comp == 'advapivx':
        for n in wine_exports('advapi32', arch) | oca_refs({'advapi32', 'advapinew'}, arch) | real_exports('advapi32'):
            f[n] = 'advapi32.' + n
    elif comp == 'shellvx':
        for n in wine_exports('shell32', arch) | oca_refs({'shell32'}, arch) | real_exports('shell32'):
            f[n] = 'shell32.' + n
    elif comp == 'bcryptprimvx':
        for n in wine_exports('bcryptprimitives', arch) | real_exports('bcryptprimitives'):
            f[n] = 'bcryptprimitives.' + n
    elif comp == 'combase':
        ole = wine_exports('ole32', arch)
        for n in (wine_exports('combase', arch) | oca_refs({'combase'}, arch)) & ole:
            f[n] = 'ole32.' + n
    elif comp == 'shcore':
        shl = wine_exports('shlwapi', arch)
        for n in (wine_exports('shcore', arch) | oca_refs({'shcore'}, arch)) & shl:
            f[n] = 'shlwapi.' + n
        if _OS != 'win8':
            f['CommandLineToArgvW'] = 'shell32.CommandLineToArgvW'      # Windows 8's shcore has it too
        # Windows 8 has a shcore.dll: what that has comes from there ("!":
        # not from VistaExt's own file, which stands in for it by name)
        for n in real_exports('shcore', _OS) if _OS == 'win8' else ():
            f[n] = '!shcore.' + n
    elif comp == 'dcomp':
        for n in real_exports('dcomp', _OS) if _OS == 'win8' else ():
            f[n] = '!dcomp.' + n
    return f


def fixed_ordinals(dll):
    """{name: ordinal} a companion must keep (programs import these by number)."""
    p = os.path.join(WINEXPORTS, dll + '.ord')
    out = {}
    if os.path.exists(p):
        for line in open(p):
            if line.strip() and not line.startswith('#'):
                o, n = line.split()
                out[n] = int(o)
    return out


# companion -> the DLL whose export numbers it keeps (kernelvx stands in for
# both kernel32 and kernelbase, whose numbers differ; ws2vx has its own list)
ORDINAL_DLL = {'uservx': 'user32', 'shellvx': 'shell32', 'advapivx': 'advapi32', 'olevx': 'ole32',
               'versvx': 'version', 'mvx': 'msi', 'dwmvx': 'dwmapi', 'cfgmgrvx': 'cfgmgr32', 'ntvx': 'ntdll',
               'bcryptprimvx': 'bcryptprimitives', 'uxtvx': 'uxtheme', 'd2vx': 'd2d1', 'cabvx': 'cabinet'}


def system_ordinals(dll, arch, os_=None):
    """{ordinal: name, or None when the name differs between the Windows
    versions looked at or the export has no name} for one architecture and
    (os_ = 'vista' / 'win7') one Windows, from <dll>.ords."""
    p = os.path.join(WINEXPORTS, dll + '.ords')
    bits = '64' if arch == 'x86_64' else '32'
    out = {}
    if not os.path.exists(p):
        return out
    for line in open(p):
        if not line.strip() or line.startswith('#'):
            continue
        o, *where = line.split()
        names = {w.split(':', 1)[1] for w in where
                 if w.split(':', 1)[0].endswith('-' + bits) and (not os_ or w.startswith(os_ + '-'))}
        if names:
            out[int(o)] = names.pop() if len(names) == 1 and '-' not in names else None
    return out


FIXDIR = os.path.join(ROOT, 'third_party', 'forward-fixes')
_ARCH = None    # this run's architecture (set from --arch)
_FIXES = None


def forward_fixes(fname):
    """{export: new target or None}: forwarders that do not resolve on this
    Windows, measured on its real files (tools/apicheck.py --fixes)"""
    global _FIXES
    if _FIXES is None:
        _FIXES = {}
        arch = {'i686': 'x86', 'x86_64': 'x64'}.get(_ARCH)
        p = os.path.join(FIXDIR, '%s-%s.txt' % (_OS, arch))
        if _OS and arch and os.path.exists(p):
            for line in open(p):
                parts = line.split()
                if len(parts) == 3 and not line.startswith('#'):
                    _FIXES.setdefault(parts[0], {})[parts[1]] = None if parts[2] == '-' else parts[2]
    return _FIXES.get(fname.lower(), {})


def apply_forward_fixes(libname, impl, fwd, sure=()):
    base, ext = os.path.splitext(libname)
    fix = forward_fixes(private(base) + ext)
    if not fix:
        return fwd
    fwd = dict(fwd)
    for n, t in fix.items():
        if n in impl or n not in fwd or n in sure:
            continue
        if t is None:
            del fwd[n]
        else:
            fwd[n] = '!' + t             # Windows' own DLL: never VistaExt's private name
    return fwd


def write_def(path, libname, impl, fwd, ords=None, by_number=None, sure=()):
    """by_number: {ordinal: 'dll.#ordinal'} exported without a name.
    sure: forwarders that need no correcting (forward_fixes)."""
    ords = ords or {}
    base, ext = os.path.splitext(libname)
    fwd = apply_forward_fixes(libname, impl, fwd, sure)
    with open(path, 'w') as o:
        o.write('LIBRARY %s\nEXPORTS\n' % (private(base) + ext))
        for n in sorted(impl):
            o.write('  %s=%s%s\n' % ('"%s"' % n if '-' in n else n, impl[n], ' @%d' % ords[n] if n in ords else ''))
        for n in sorted(fwd):
            if n not in impl:
                o.write('  %s = %s%s\n' % (n, private_fwd(fwd[n]), ' @%d' % ords[n] if n in ords else ''))
        for num in sorted(by_number or {}):
            o.write('  __vxord_%d = %s @%d NONAME\n' % (num, private_fwd(by_number[num]), num))


def keep_ordinals(comp, arch, impl, fwd, os_=None):
    """Every ordinal of the original DLL: what it means on this build's Windows.
    A function the companion implements or forwards by name keeps its number
    there, so that a program gets the same one by name and by number (every
    program imports msi.dll by number); any other number is forwarded by
    number. Returns (ords, by_number)."""
    dll = ORDINAL_DLL.get(comp)
    if not dll:
        return {}, {}
    ords, by_number = {}, {}
    for num, name in system_ordinals(dll, arch, os_).items():
        if name and (name in impl or fwd.get(name) == '%s.%s' % (dll, name)):
            ords[name] = num
        else:
            by_number[num] = '%s.#%d' % (dll, num)
    # functions of newer Windows get the number they have there (d2d1.lib imports by number)
    ords.update({n: o for n, o in fixed_ordinals(dll).items() if n in impl and n not in ords and o not in by_number})
    if comp == 'uxtvx':
        # Never let lld auto-assign newly added exports into Win10's dark-mode
        # ordinal range (104, 106, 132..139; e.g. Win7 uxtheme ends at @138 so
        # auto-assignment would put OpenThemeDataForDpi at @139!).
        used = set(ords.values()) | set(by_number.keys())
        nxt = max(used | {199}) + 1
        for n in sorted(impl):
            if n not in ords:
                ords[n] = nxt
                nxt += 1
    return ords, by_number


def cmd_component(a):
    impl = impl_symbols(a.objs, a.arch) if a.objs else {}
    fwd = forwards_for(a.comp, a.arch, a.outdir, a.os)
    newer = native_newer(a.comp, a.os)
    native = sorted(n for n in impl if n in newer)
    for n in native:                    # Windows' own one wins
        del impl[n]
        fwd[n] = newer[n]
    ords = (fixed_ordinals('ws2_32') if a.comp == 'ws2vx' else
            fixed_ordinals('d3d12') if a.comp == 'd3d12' else
            fixed_ordinals('xinput1_4') if a.comp == 'xinput1_4' else
            fixed_ordinals('mmdevapi') if a.comp == 'mmdvx' else {})
    if a.comp == 'ws2vx':
        for n in ords:
            fwd.setdefault(n, 'ws2_32.' + n)
    fwd = apply_forward_fixes(a.comp + '.dll', impl, fwd)
    cross = cross_forwards(a.comp, a.arch, impl, fwd, a.os)
    by_number = {}
    if a.comp in ORDINAL_DLL:
        ords, by_number = keep_ordinals(a.comp, a.arch, impl, fwd, a.os)
    write_def(a.out, a.comp + '.dll', impl, fwd, ords, by_number, sure=cross)
    print('%s-%s/%s: %d implemented, %d forwarded (%d of them Windows\' own instead of VistaExt\'s), '
          '%d export numbers kept' % (a.os, a.arch, a.comp, len(impl), len(set(fwd) - set(impl)), len(native),
                                      len(ords) + len(by_number)))


def kernel_host(func, kvx, os_='vista'):
    """Where an api-set function that One-Core-API puts in kernel32/kernelbase
    really is on Vista: kernelvx implements it or kernel32 has it, else
    another system DLL (OpenProcessToken is advapi32's on Vista)."""
    if kvx.get(func, 'x') is None or func in real_exports('kernel32', os_):
        return 'kernelvx'
    for dll, comp in (('advapi32', 'advapivx'), ('user32', 'uservx'), ('ntdll', 'ntvx'), ('ole32', 'olevx'),
                      ('shlwapi', 'shlwapi'), ('ws2_32', 'ws2vx')):
        if func in real_exports(dll, os_):
            return comp
    return 'kernelvx'


_HOST_EXPORTS = {}


def host_exports(bindir, dll):
    """Export names of a DLL this build makes (a VistaExt companion), or of
    nothing for a system DLL that has none here."""
    if dll not in _HOST_EXPORTS:
        p = os.path.join(bindir, private(dll) + '.dll')
        _HOST_EXPORTS[dll] = set(PE(p).exports()) if os.path.exists(p) else set()
    return _HOST_EXPORTS[dll]


def own_code(bindir):
    """{function: the companion of this build that has code for it, not just a forwarder}"""
    out = {}
    for p in sorted(glob.glob(os.path.join(bindir, '*.dll'))):
        c = os.path.basename(p)[:-4]
        if c not in ('vxapi', 'vxload', 'vxno'):
            for exp, f in PE(p).exports().items():
                if f is None:
                    out.setdefault(exp, c)
    return out


SEEN = os.path.join(ROOT, 'third_party', 'apiset-imports.txt')
# where a function programs import through a set may be, after the DLLs the
# set's spec already forwards to (Windows DLLs with an export list here)
SEEN_HOSTS = ('kernel32', 'kernelbase', 'user32', 'ntdll', 'advapi32', 'shell32', 'shlwapi', 'shcore', 'gdi32',
              'combase', 'ole32', 'dwmapi', 'uiautomationcore', 'powrprof', 'ws2_32', 'userenv', 'version',
              'bcrypt', 'bcryptprimitives', 'ncrypt', 'dnsapi', 'winhttp', 'cfgmgr32', 'setupapi', 'wintrust',
              'dbghelp', 'dxgi', 'd3d11', 'dwrite', 'dcomp', 'mfplat', 'mf', 'uxtheme', 'netapi32', 'tbs', 'msi', 'wer')


def seen_pairs():
    """{set: [functions]}: what real programs import through API sets"""
    out = {}
    if os.path.exists(SEEN):
        for line in open(SEEN):
            if line.strip() and not line.startswith('#'):
                s, f = line.split()[:2]
                out.setdefault(s, []).append(f)
    return out


def seen_host(func, hosts, code, os_, bits, outbin):
    """Where this build's Windows or VistaExt has func: 'dll.func', or None.
    VistaExt's own code first (it is there for a reason on this Windows),
    then the set's own DLLs, then the others in SEEN_HOSTS. Windows' DLL must
    have it on this Windows and architecture ('win7-64'), and the companion
    that stands for it must export it too (kernelbase lists SHGetFileInfoW
    on 8; kernelvx does not pass it on)."""
    if func in code:
        return '%s.%s' % (code[func], func)
    for real in list(hosts) + [h for h in SEEN_HOSTS if h not in hosts]:
        real = BASE.get(real, real)
        if func in real_exports(real, '%s-%s' % (os_, bits)):
            target = TARGET_MAP.get(real, real)
            if target in COMPANIONS:
                if not os.path.exists(os.path.join(outbin, private(target) + '.dll')):
                    target = BASE.get(target, target)
                elif func not in host_exports(outbin, target):
                    continue
            return '%s.%s' % (target, func)
    return None


def set_family(name):
    """'api-ms-win-core-memory-l1-1-6' -> ('api-ms-win-core-memory', (1, 1, 6))"""
    m = re.match(r'^(.*)-l(\d+)-(\d+)-(\d+)$', name)
    return (m.group(1), tuple(int(x) for x in m.groups()[1:])) if m else (name, ())


def cmd_apisets(a):
    outbin = a.bindir
    code = own_code(outbin)
    kvx = PE(os.path.join(outbin, 'kernelvx.dll')).exports()
    sets = {}
    for p in sorted(glob.glob(os.path.join(SPECS, '*.spec'))):
        name = os.path.basename(p)[:-5].lower()
        if name.startswith('api-ms-win-crt-'):
            continue            # shipped by Microsoft's Universal CRT update (KB2999226)
        fwd = {}
        for exp, dll, func in spec_entries(p, a.arch):
            if dll in SKIP_TARGETS:
                continue
            target = TARGET_MAP.get(dll, dll)
            if target in COMPANIONS and not os.path.exists(os.path.join(outbin, private(target) + '.dll')):
                target = BASE.get(target, dll)
            if target == 'combase' and a.os == 'win8':
                target = 'olevx'        # Windows 8 has a combase: olevx is the companion of both
            if target == 'kernelvx':
                target = kernel_host(func, kvx, a.os)
            elif target in COMPANIONS and func not in host_exports(outbin, target):
                if func in code:
                    target = code[func]
                elif kvx.get(func, 'x') is None:
                    target = 'kernelvx'
            elif target not in COMPANIONS and func in code:
                target = code[func]     # a newer function of another system DLL that a companion adds
            elif target not in COMPANIONS and kvx.get(func, 'x') is None:
                target = 'kernelvx'     # a newer function of another system DLL (powrprof) that kernelvx adds
            fwd[exp] = '%s.%s' % (target, func)
        for exp, dll in APISET_EXTRA.get(name, {}).items():
            fwd.setdefault(exp, '%s.%s' % (dll, exp))
        if a.arch == 'x86_64':
            for exp, dll in APISET_EXTRA_X64.get(name, {}).items():
                fwd.setdefault(exp, '%s.%s' % (dll, exp))
        for exp, dll in APISET_OVERRIDE.get(name, {}).items():
            fwd[exp] = '%s.%s' % (dll, exp)
        if a.os in ('vista', 'win7'):
            for exp, dll in APISET_EXTRA_OLD.get(name, {}).items():
                fwd.setdefault(exp, '%s.%s' % (dll, exp))
        # A "stub" in the spec only means One-Core-API has no code for it.
        # When a DLL this contract already forwards to has the function on
        # this Windows (VistaExt implements it, or Windows' own DLL has it
        # and the companion forwards there), the contract forwards it too:
        # a program importing it through the contract would otherwise not
        # load (Edge: RoFailFastWithErrorContext in winrt-error).
        hosts = sorted({v.split('.', 1)[0] for v in fwd.values()})
        for exp in spec_stubs(p, a.arch):
            if exp in fwd:
                continue
            for h in hosts:
                has_comp = h in COMPANIONS and os.path.exists(os.path.join(outbin, private(h) + '.dll'))
                have = host_exports(outbin, h) if has_comp else real_exports(BASE.get(h, h), a.os)
                if exp in have:
                    fwd[exp] = '%s.%s' % (h if has_comp else BASE.get(h, h), exp)
                    break
        if not fwd:
            continue
        sets[name] = fwd
    for name, (base, extra) in APISET_NEW.items():
        fwd = dict(sets.get(base, {}))
        for exp, dll in extra.items():
            fwd[exp] = '%s.%s' % (dll, exp)
        sets[name] = fwd
    # What real programs import through a set (third_party/apiset-imports.txt)
    # and the set lacks: forwarded to where this Windows or VistaExt has it.
    # A set version with no spec starts as the newest lower version of its
    # family that VistaExt has (a newer version only adds functions).
    # A function another set already has keeps that set's target. A set with
    # no spec and no lower version gets no name of its own (unnamed below):
    # its name would tell programs that ask (IsApiSetImplemented, LoadLibrary)
    # that all of it is there, when only what the scans saw is; vxload
    # rewrites an import to vxapi by its functions, not by the set's name.
    bits = '64' if '64' in a.arch else '32'
    have = {}
    for fwd in sets.values():
        for exp, t in fwd.items():
            have.setdefault(exp, t)
    unnamed = {f: '%s.%s' % (dll, f) for f, dll in APISET_IMPORT_ONLY.items()}
    added = 0
    # Contracts whose names must NOT be advertised to IsApiSetImplemented/LoadLibrary/
    # PEB ApiSetMap (apps probe them and commit to unemulatable Win10+ kernel features
    # like VirtualAlloc2 placeholder splitting or ConPTY).
    no_named = {'api-ms-win-core-memory-l1-1-5', 'api-ms-win-core-memory-l1-1-6', 'api-ms-win-core-console-l1-2-1'}
    for name, funcs in sorted(seen_pairs().items()):
        fwd = sets.get(name)
        named = fwd is not None
        if fwd is None:
            fam, ver = set_family(name)
            # (a newer version of the same level only adds: l1-2-0 has all of l1-1-x; l2 is another set)
            lower = [(set_family(n)[1], n) for n in sets
                     if set_family(n)[0] == fam and ver and set_family(n)[1][0] == ver[0] and set_family(n)[1] < ver]
            fwd = dict(sets[max(lower)[1]]) if lower else {}
            named = bool(lower) and name not in no_named
        hosts = []
        for t in fwd.values():
            h = t.split('.', 1)[0]
            h = BASE.get(h, h)
            if h not in hosts:
                hosts.append(h)
        new = {}
        for f in funcs:
            if f not in fwd:
                t = have.get(f) or seen_host(f, hosts, code, a.os, bits, outbin)
                if t:
                    new[f] = t
        if new and named:
            fwd = dict(fwd)
            fwd.update(new)
            sets[name] = fwd
        elif new:
            unnamed.update((f, t) for f, t in new.items() if f not in unnamed)
        for f, t in new.items():
            have.setdefault(f, t)
        added += len(new)
    print('%s-%s/vxapi: %d functions programs import through sets, from where this Windows has them' % (a.os, a.arch, added))
    # One DLL for all of them: as on Windows, where an API set is only a name
    # for a DLL with far more in it. Each set's own name is exported as well
    # ("api-ms-win-core-synch-l1-2-0", an empty variable): that is the list of
    # the sets VistaExt has (vxload.c, kernelvx's LoadLibrary).
    one = {}
    for name, fwd in sets.items():
        for exp, target in fwd.items():
            one.setdefault(exp, {}).setdefault(target, set()).add(name)
    fwd = {exp: min(t, key=lambda x: rank(exp, x, t[x])) for exp, t in one.items()}
    for exp, t in unnamed.items():
        fwd.setdefault(exp, t)
    # What Windows was measured to lack, VistaExt may have written since: its
    # own code then, whichever companion has it. (CoGetApartmentType on Vista:
    # LocalSend's and Microsoft's sign-in DLLs did not load.)
    own = own_code(outbin)
    sure = {}
    for exp, t in forward_fixes('vxapi.dll').items():
        if t is None and exp in fwd and exp in own:
            fwd[exp] = sure[exp] = '%s.%s' % (own[exp], exp)
    write_def(a.out, 'vxapi.dll', {n: 'vx_apiset' for n in sets}, fwd, sure=sure)
    print('%s-%s/vxapi: %d API sets, %d functions' % (a.os, a.arch, len(sets), len(fwd)))


def sets_of(arch):
    """{function: [the API sets One-Core-API lists it in]} (tools/apicheck.py)"""
    out = {}
    for p in sorted(glob.glob(os.path.join(SPECS, '*.spec'))):
        name = os.path.basename(p)[:-5].lower()
        for exp in {e[0] for e in spec_entries(p, arch)} | set(spec_stubs(p, arch)):
            out.setdefault(exp, []).append(name + '.dll')
    return out


ANSWERS = ('hresult', 'error', 'bool', 'ntstatus', 'cr', 'rpc', 'null', 'minus1', 'zero', 'scard', 'nothing')     # as in src/vxno/vxno.c


def cmd_lacking(a):
    """vxno.dll's entry points: the functions of src/vxno/lacking.txt that this Windows lacks and this build has no
    code for. Each gives its number to vxno_answer and takes its arguments off the stack (32-bit)."""
    here, code = {'vista': 'v', 'win7': '7', 'win8': '81'}[a.os], own_code(a.bindir)
    rows = []
    for line in open(os.path.join(ROOT, 'src', 'vxno', 'lacking.txt'), encoding='utf-8'):
        if line[0] == '#':
            continue
        name, on, answer, size = line.rstrip('\n').split('\t')
        if set(on) & set(here) and name not in code and not (a.arch == 'i686' and size == '-1'):
            rows.append((name, ANSWERS.index(answer), 0 if size == 'c' else int(size)))
    rows.sort(key=lambda r: r[0].encode())
    x64 = a.arch != 'i686'
    u = '' if x64 else '_'
    with open(a.out + '.s', 'w') as f:
        f.write('.text\n')
        for i, (name, _, size) in enumerate(rows):
            if x64:
                f.write('.p2align 4\n.globl vn_%d\n.def vn_%d; .scl 2; .type 32; .endef\n.seh_proc vn_%d\nvn_%d:\n subq $40, %%rsp\n'
                        ' .seh_stackalloc 40\n .seh_endprologue\n movl $%d, %%ecx\n callq vxno_answer\n addq $40, %%rsp\n retq\n.seh_endproc\n' % (i, i, i, i, i))
            else:
                f.write('.p2align 4\n.globl _vn_%d\n_vn_%d:\n pushl $%d\n calll _vxno_answer@4\n retl $%d\n' % (i, i, i, size))
        ptr = '.quad' if x64 else '.long'
        f.write('.section .rdata,"dr"\n.p2align 3\n.globl %svxno_names\n%svxno_names:\n' % (u, u))
        f.writelines(' %s n%d\n' % (ptr, i) for i in range(len(rows)))
        f.write('.globl %svxno_count\n%svxno_count:\n .long %d\n.globl %svxno_kinds\n%svxno_kinds:\n' % (u, u, len(rows), u, u))
        f.writelines(' .byte %d\n' % r[1] for r in rows)
        f.writelines('n%d: .asciz "%s"\n' % (i, r[0]) for i, r in enumerate(rows))
    with open(a.out + '.def', 'w') as f:
        f.write('LIBRARY vxno.dll\nEXPORTS\n')
        f.writelines('  %s = vn_%d\n' % (r[0], i) for i, r in enumerate(rows))
    if len(rows) > 2048:
        sys.exit('vxno.c: said[] is too small')


def rank(exp, target, names):
    """Where a function goes that two sets have in two places (about 20 of
    2,700, each time one function reached by two ways): never to one of
    another name (a slip in One-Core-API's lists: OpenSCManagerA ->
    NotifyServiceStatusChangeA), not by way of the "downlevel" sets (names for
    Windows 7 of what newer Windows has elsewhere), to a DLL of VistaExt's."""
    dll, func = target.split('.', 1)
    return (func != exp, all('-downlevel-' in n for n in names), private(dll) == dll and not dll.endswith('vx'), target)


if __name__ == '__main__':
    ap = argparse.ArgumentParser()
    sub = ap.add_subparsers(dest='cmd', required=True)
    c = sub.add_parser('component')
    c.add_argument('--arch', required=True)
    c.add_argument('--comp', required=True)
    c.add_argument('--out', required=True)
    c.add_argument('--outdir', required=True)
    c.add_argument('--os', required=True, choices=('vista', 'win7', 'win8'))
    c.add_argument('objs', nargs='*')
    s = sub.add_parser('apisets')
    s.add_argument('--arch', required=True)
    s.add_argument('--out', required=True)
    s.add_argument('--os', required=True, choices=('vista', 'win7', 'win8'))
    s.add_argument('--bindir', required=True, help='this build\'s folder with kernelvx.dll')
    ln = sub.add_parser('lacking', help='the entry points of vxno.dll: <out>.s, <out>.def (build.sh)')
    ln.add_argument('--arch', required=True)
    ln.add_argument('--out', required=True)
    ln.add_argument('--os', required=True, choices=('vista', 'win7', 'win8'))
    ln.add_argument('--bindir', required=True)
    pv = sub.add_parser('private', help='print the file name VistaExt gives a DLL on this Windows (build.sh)')
    pv.add_argument('--os', required=True, choices=('vista', 'win7', 'win8'))
    pv.add_argument('dll')
    sub.add_parser('winenames', help='write third_party/winenames from the Wine installed here')
    a = ap.parse_args()
    if a.cmd == 'winenames':
        cmd_winenames()
        sys.exit()
    _OS = a.os
    _ARCH = getattr(a, 'arch', None)
    if a.cmd == 'private':
        print(private(a.dll))
    else:
        {'component': cmd_component, 'apisets': cmd_apisets, 'lacking': cmd_lacking}[a.cmd](a)
