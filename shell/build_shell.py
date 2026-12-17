"""Builds Arctic's shell (ReactOS with Arctic's patches) for Windows ARM64, natively on Windows.

usage: build_shell.py [module...]     module names from MODULES; none: all of them
Needs: the patched tree in B/reactos, import libraries of our Wine in B/implib (fetch_implib.sh).
Output: B/shell/<module>.dll|exe
SHELL_ARCH=i386: the same module for 32-bit programs (uxtheme is enough), in B/shell32
"""
import collections, os, re, shutil, subprocess, sys
from concurrent.futures import ThreadPoolExecutor

B = 'F:/projects/pixel6y-build'
R = B + '/reactos'
X86 = os.environ.get('SHELL_ARCH') == 'i386'
O = B + ('/shell32' if X86 else '/shell')
GEN = O + '/gen'
IMP = B + ('/implib/i386' if X86 else '/implib')
HERE = os.path.dirname(os.path.abspath(__file__)).replace('\\', '/')
LM = 'D:/WORK_YT/project arctic/tools/llvm-mingw/bin/'   # read only
CPU = 'i686' if X86 else 'aarch64'
T = LM + CPU + '-w64-mingw32-'
JOBS = int(os.environ.get('JOBS', '6'))

# name: (path, output, delay-loaded, linked, extra source directories)
MODULES = {
    'comctl32': ('dll/win32/comctl32', 'comctl32.dll', 'winmm uxtheme', 'user32 gdi32 advapi32 usp10 imm32', []),
    'uxtheme': ('dll/win32/uxtheme', 'uxtheme.dll', 'msimg32', 'user32 advapi32 gdi32 dwmapi gdiplus shlwapi ole32', []),
    'shlwapi': ('dll/win32/shlwapi', 'shlwapi.dll', 'userenv oleaut32 ole32 comctl32 comdlg32 mpr mlang urlmon shell32 winmm version',
                'shcore user32 gdi32 advapi32 wininet kernelbase', []),
    'shdocvw': ('dll/win32/shdocvw', 'shdocvw.dll', 'shell32 user32 gdi32 ole32 oleaut32 ieframe', 'shlwapi advapi32 comctl32', []),
    'browseui': ('dll/win32/browseui', 'browseui.dll', 'shdocvw shell32', 'uxtheme shlwapi comctl32 gdi32 ole32 oleaut32 user32 advapi32 mpr dwmapi msimg32', []),
    'shell32': ('dll/win32/shell32', 'shell32.dll',
                'powrprof shdocvw devmgr winspool.drv winmm mpr uxtheme ole32 oleaut32 userenv browseui version fmifs netapi32 secur32 comdlg32 dwmapi msimg32',
                'advapi32 gdi32 user32 comctl32 shlwapi shcore kernelbase', []),
    'explorer': ('base/shell/explorer', 'explorer.exe', '',
                 'setupapi cfgmgr32 advapi32 gdi32 user32 comctl32 ole32 oleaut32 shell32 browseui shlwapi shdocvw version uxtheme dwmapi msimg32', []),
}
OURS = {m: MODULES[m][0] for m in MODULES if m != 'explorer'}   # import libraries made from ReactOS's spec files

DEFINES = '''_WINE _WIN32_IE=0x603 _WIN32_WINDOWS=0x502 _SETUPAPI_VER=0x502 _ARM64_ _M_ARM64=1 __arm64__ _WIN64 WIN32 _WINDOWS
__REACTOS__ _NEW_DELETE_OPERATORS_ USE_COMPILER_EXCEPTIONS MINGW_HAS_SECURE_API=1 DLL_EXPORT_VERSION=0x600 DBG=0 NDEBUG
_USE_NATIVE_SEH=1'''.split()
if X86:
    DEFINES = [d for d in DEFINES if d not in ('_ARM64_', '_M_ARM64=1', '__arm64__', '_WIN64', '_USE_NATIVE_SEH=1')] + ['_X86_', '_M_IX86=600', '__i386__', '_USE_DUMMY_PSEH']
INCLUDE = [f'{GEN}/sdk/include', f'{GEN}/sdk/include/psdk', f'{GEN}/sdk/include/ddk', f'{GEN}/sdk/include/reactos'] + [f'{R}/{d}' for d in
    '''sdk/include sdk/include/crt sdk/include/ddk sdk/include/ndk sdk/include/psdk sdk/include/reactos sdk/include/reactos/libs
    sdk/include/vcruntime sdk/include/winrt sdk/include/reactos/wine sdk/lib/pseh/include'''.split()]

if X86:  # ReactOS's MMX headers are for another clang, and nothing here needs them
    os.makedirs(GEN + '/nommx', exist_ok=True)
    for f in ('immintrin.h', 'xmmintrin.h', 'emmintrin.h', 'mmintrin.h'):
        open(f'{GEN}/nommx/{f}', 'w').close()
    INCLUDE.insert(0, GEN + '/nommx')


def run(cmd, cwd=None):
    r = subprocess.run(cmd, cwd=cwd, capture_output=True, text=True, errors='replace')
    return r.returncode, r.stdout + r.stderr


def newer(out, *sources):
    return os.path.exists(out) and all(os.path.getmtime(out) >= os.path.getmtime(s) for s in sources if os.path.exists(s))


def write(path, text):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    if not os.path.exists(path) or open(path, encoding='utf-8', errors='replace').read() != text:
        open(path, 'w', encoding='utf-8', newline='\n').write(text)


def pmap(f, items):
    with ThreadPoolExecutor(JOBS) as ex:
        return list(ex.map(f, items))


def report(title, failed, limit=14):
    if not failed:
        return
    count = collections.Counter()
    for _, text in failed:
        count.update(set(re.findall(r'error: (.*)', text)) or {text.strip()[-300:]})
    print(f'  {title}: {len(failed)} failed')
    for message, n in count.most_common(limit):
        print(f'    {n:3} {message[:230]}')


def tool(name, sources):
    exe = f'{O}/host/{name}.exe'
    if not newer(exe, *sources):
        os.makedirs(f'{O}/host', exist_ok=True)
        rc, text = run([LM + 'x86_64-w64-mingw32-clang.exe', '-O1', '-w', *sources, '-o', exe])
        if rc:
            sys.exit(f'{name}: {text[-800:]}')
    return exe


def widl(source, *args):
    return run([T + 'widl.exe', '-nostdinc', '-Oicf', '-D__REACTOS__', '-D_WIN32_WINNT=0x600', '-I', GEN + '/sdk/include/psdk', '-I', R + '/sdk/include/psdk',
                '-I', R + '/sdk/include/reactos', '-I', R + '/sdk/include', '-L', IMP, *args, source])


def headers():
    hpp = tool('hpp', [R + '/sdk/tools/hpp/hpp.c'])
    for d in ('psdk', 'ddk', 'reactos'):
        os.makedirs(f'{GEN}/sdk/include/{d}', exist_ok=True)
    for name, d in (('wdm', 'ddk'), ('ntddk', 'ddk'), ('ntifs', 'ddk'), ('devioctl', 'psdk'), ('ntdef', 'psdk'), ('winnt', 'psdk')):
        out = f'{GEN}/sdk/include/{d}/{name}.h'
        if not os.path.exists(out):
            run([hpp, name + '.template.h', out], cwd=R + '/sdk/include/xdk')
    version = open(R + '/sdk/include/reactos/version.h.cmake', encoding='latin-1').read()
    for key, value in (('KERNEL_VERSION_MAJOR', '0'), ('KERNEL_VERSION_MINOR', '4'), ('KERNEL_VERSION_PATCH_LEVEL', '16'), ('COPYRIGHT_YEAR', '2026')):
        version = version.replace(f'@{key}@', value)
    write(GEN + '/sdk/include/reactos/version.h', version)
    write(GEN + '/sdk/include/reactos/buildno.h', '''#ifndef _INC_REACTOS_BUILDNO
#define _INC_REACTOS_BUILDNO
#define KERNEL_VERSION_BUILD 22000
#define KERNEL_VERSION_BUILD_HEX 0x55f0
#define KERNEL_VERSION_BUILD_STR "22000"
#define KERNEL_VERSION_BUILD_RC "22000\\0"
#define KERNEL_VERSION_REVISION_RC "arm64\\0"
#define KERNEL_VERSION_RC "0.4.16\\0"
#define KERNEL_VERSION_STR "0.4.16"
#define KERNEL_VERSION 0
#define KERNEL_VERSION_COMMIT_HASH "arm64"
#define REACTOS_DLL_VERSION_MAJOR 10
#define REACTOS_DLL_VERSION_STR "10.0.22000.1"
#define REACTOS_DLL_VERSION_RC "10.0.22000.1\\0"
#define REACTOS_COMPILER_NAME "Clang"
#define REACTOS_COMPILER_VERSION "23"
#endif
''')
    jobs = []
    for d in ('psdk', 'reactos'):
        path = f'{R}/sdk/include/{d}/CMakeLists.txt'
        for name in re.findall(r'^\s+([\w.]+)\.idl', open(path).read(), re.M) if os.path.exists(path) else []:
            jobs.append((f'{R}/sdk/include/{d}/{name}.idl', f'{GEN}/sdk/include/{d}/{name}'))
    jobs += [(f'{R}/sdk/include/psdk/wincodec.idl', f'{GEN}/sdk/include/psdk/wincodec')]
    bad = []

    def one(job):
        source, base = job
        if not os.path.exists(source):
            return
        if not newer(base + '.h', source):
            rc, text = widl(source, '-h', '-o', base + '.h')
            if rc:
                bad.append((source, text))
        if not newer(base + '_i.c', source):
            widl(source, '-u', '-o', base + '_i.c')
    pmap(one, jobs)
    report('idl', [b for b in bad if 'axcore' not in b[1]])
    # the interface ids of all of them, as ReactOS's uuid library
    uuids = [j[1] + '_i.c' for j in jobs if os.path.exists(j[1] + '_i.c')]
    uuids += [p for d in ('sdk/lib/uuid', 'sdk/lib/sdk/uuid') for p in ([f'{R}/{d}/{f}' for f in os.listdir(f'{R}/{d}') if f.endswith('.c')] if os.path.isdir(f'{R}/{d}') else [])]
    return uuids


def defines(name):
    """What the module's CMakeLists.txt sets."""
    path = f'{R}/{MODULES[name][0]}/CMakeLists.txt'
    cm = open(path, encoding='latin-1').read()
    d = ['-D' + x for x in DEFINES]
    version = '0x600' if '-D_WIN32_WINNT=0x600' in cm or name == 'explorer' else '0x502'
    d += [f'-D_WIN32_WINNT={version}', f'-DWINVER={version}']
    for block in re.findall(r'^add_definitions\(([^)]*)\)', cm, re.M):
        d += [x for x in block.split() if x.startswith('-D') and 'WIN32_WINNT' not in x and 'WINVER' not in x]
    if re.search(r'set_module_type\([^)]*UNICODE', cm):
        d += ['-DUNICODE', '-D_UNICODE']
    if 'set_wine_module_FIXME' in cm and '__WINESRC__' not in cm:
        d += ['-D__WINESRC__']
    wine = 'set_wine_module' in cm or 'sdk/include/wine' in cm
    return cm, d, wine


def sources(name, cm):
    base = MODULES[name][0]
    listed = set()
    for block in re.findall(r'(?:list\(APPEND \w*SOURCE|add_library\([\w]+ (?:OBJECT|MODULE|SHARED)?)([^)]*)\)', cm):
        listed.update(x for x in block.split() if x.endswith(('.c', '.cpp')) and not x.startswith('$'))
    result = [f'{base}/{x}' for x in sorted(listed) if os.path.exists(f'{R}/{base}/{x}')]
    for root, dirs, files in os.walk(f'{R}/{base}'):   # the static libraries in subdirectories
        rel = os.path.relpath(root, R).replace('\\', '/')
        if rel == base or 'CMakeLists.txt' not in files or 'notifyhook' in rel or 'test' in rel:
            continue
        sub = open(root + '/CMakeLists.txt', encoding='latin-1').read()
        result += [f'{rel}/{f}' for f in sorted(set(re.findall(r'[\w./-]+\.c(?:pp)?\b', sub))) if os.path.exists(f'{root}/{f}')]
    return sorted(set(result))


def compile_all(name):
    cm, defs, wine = defines(name)
    out = f'{O}/obj/{name}'
    os.makedirs(out, exist_ok=True)
    generated = [(f'{out}/{name}_stubs.c', f'{out}/stubs.o')] if name != 'explorer' else []
    base = f'{R}/{MODULES[name][0]}'

    def one(job):
        source, obj = job
        if newer(obj, source, os.path.abspath(__file__)):
            return source, 0, '', obj
        cxx = source.endswith('.cpp')
        include = ([f'{R}/sdk/include/wine'] if wine and not cxx else []) + INCLUDE
        if cxx:
            include += [f'{R}/sdk/lib/atl', f'{R}/sdk/lib/cicero']
        c = [T + ('clang++.exe' if cxx else 'clang.exe'), '-c', '-O2', '-fms-extensions', '-fno-strict-aliasing', '-Wno-everything', '-ferror-limit=40',
             '-Wimplicit-function-declaration', '-Wno-error=implicit-function-declaration', '-Wno-int-conversion', '-Wno-incompatible-pointer-types', '-ffunction-sections', '-fdata-sections']
        if cxx:
            c += ['-std=gnu++17', '-D_ATL_NO_EXCEPTIONS', '-fno-exceptions', '-fno-rtti', '-fno-threadsafe-statics', '-include', HERE + '/compat.h']
            if name == 'shlwapi' or re.search(r'#\s*include\s*<(new|cstd\w+)>', open(source, encoding='latin-1').read()):
                include = [f'{HERE}/cxx'] + include
        else:
            c += ['-std=gnu99', '-nostdinc', '-include', HERE + '/compat.h']
        c += defs + ['-I' + i for i in include + [f'{GEN}/{name}', base, os.path.dirname(source)]]
        rc, text = run(c + [source, '-o', obj])
        return source, rc, text, obj
    jobs = [(f'{R}/{s}', f'{out}/{s[len(MODULES[name][0]) + 1:].replace("/", "_")}.o') for s in sources(name, cm)] + generated
    result = pmap(one, jobs)
    failed = [(s, text) for s, rc, text, _ in result if rc]
    print(f'{name}: {len(result) - len(failed)}/{len(result)} compiled')
    # a function nobody declared returns an int: a pointer loses its upper half
    undeclared = sorted({(m, os.path.basename(x)) for x, _, text, _ in result for m in re.findall(r"undeclared (?:library )?function '(\w+)'", text)})
    if undeclared:
        print('  undeclared:', ', '.join(f'{f} ({x})' for f, x in undeclared))
    open(f'{O}/{name}.log', 'w', encoding='utf-8').write('\n'.join(f'### {s}\n{t}' for s, t in failed))
    report('compile', failed)
    return [o for _, rc, _, o in result if not rc], not failed


def spec(name):
    """The module's exports, and the library others link to it with."""
    s2d = tool('spec2def', [R + '/sdk/tools/spec2def/spec2def.c'])
    source, out, dll = f'{R}/{OURS[name]}/{name}.spec', f'{O}/obj/{name}', MODULES[name][1]
    os.makedirs(out, exist_ok=True)
    os.makedirs(O + '/implib', exist_ok=True)
    if not newer(f'{O}/implib/lib{name}.a', source):
        rc, text = run([s2d, f'-n={dll}', '-a=' + ('i386' if X86 else 'arm64'), f'-d={out}/{name}.def', f'-s={out}/{name}_stubs.c', '--version=0x600', source])
        if rc:
            sys.exit(f'{name}.spec: {text}')
        run([s2d, f'-n={dll}', '-a=' + ('i386' if X86 else 'arm64'), '--implib', f'-d={out}/{name}_implib.def', '--version=0x600', source])
        rc, text = run([T + 'dlltool.exe', *(['-m', 'i386', '-k'] if X86 else ['-m', 'arm64']), '-d', f'{out}/{name}_implib.def', '-l', f'{O}/implib/lib{name}.a', '-D', dll])
        if rc:
            sys.exit(f'{name} import library: {text}')


def resources(name):
    cm, defs, wine = defines(name)
    base, out = f'{R}/{MODULES[name][0]}', f'{O}/obj/{name}/resources.o'
    gen = f'{GEN}/{name}'
    os.makedirs(gen, exist_ok=True)
    for idl in re.findall(r'add_typelib\(([^)]*)\)', cm):
        for f in idl.split():
            target = f'{gen}/{os.path.basename(f)[:-4]}.tlb'
            if not newer(target, f'{base}/{f}'):
                rc, text = widl(f'{base}/{f}', '-t', '-o', target)
                if rc:
                    print(f'  {f}: {text[:400]}')
    rc_file = next((f for f in (f'{name}.rc', 'rsrc.rc') if os.path.exists(f'{base}/{f}')), None)
    if not rc_file:
        return []
    include = [gen, base, f'{R}/sdk/include/wine'] + INCLUDE + [f'{R}/sdk/include/reactos/wine']
    languages = ['-DLANGUAGE_EN_US', '-DLANGUAGE_UK_UA']
    c = [T + 'windres.exe', '-O', 'coff', '-c', '65001'] + ['-I' + i for i in include] + languages + [d for d in defs if '"' not in d] + \
        ['-DRC_INVOKED', '-D__WIN32__=1', '-D__FLAT__=1', f'{base}/{rc_file}', out]
    rc, text = run(c, cwd=base)
    if rc:
        print(f'  resources: {text[-1500:]}')
        return []
    return [out]


def support(uuids):
    """Start-up code, new and delete, the Wine debug channel functions, interface ids."""
    out = O + '/obj/support'
    os.makedirs(out, exist_ok=True)
    include = ['-I' + i for i in INCLUDE]
    defs = ['-D' + d for d in DEFINES] + ['-D_WIN32_WINNT=0x600', '-DWINVER=0x600']
    wine = ['-D__WINESRC__', f'-I{R}/sdk/include/wine']
    jobs = [(HERE + '/startup.c', out + '/startup.o', []), (HERE + '/startup_exe.c', out + '/startup_exe.o', [])]
    jobs += [(u, f'{out}/{os.path.basename(os.path.dirname(u))}_{os.path.basename(u)}.o', ['-fdata-sections']) for u in uuids]

    jobs += [(f'{R}/sdk/lib/3rdparty/libwine/{f}.c', f'{out}/wine_{f}.o', wine) for f in ('config', 'debug_ros', 'isinf', 'isfinite', 'isnan', 'loader', 'path', 'register')]

    def one(job):
        source, obj, extra = job
        if newer(obj, source):
            return source, 0, '', obj
        rc, text = run([T + 'clang.exe', '-c', '-O2', '-w', '-fms-extensions', '-std=gnu99', '-nostdinc', '-ffunction-sections', *extra[:1], *defs, *extra[1:], *include, source, '-o', obj])
        return source, rc, text, obj
    result = pmap(one, jobs)
    report('support', [(s, t) for s, rc, t, _ in result if rc])
    library = out + '/libros_uuid.a'
    if os.path.exists(library):
        os.remove(library)
    members = [o for s, rc, _, o in result[2:] if not rc]
    write(out + '/members.rsp', '\n'.join(f'"{m}"' for m in members))
    run([T + 'ar.exe', 'rcs', library, '@' + out + '/members.rsp'])


def link(name, objects):
    path, output, delay, libs, _ = MODULES[name]
    exe = output.endswith('.exe')
    S = O + '/obj/support'

    def library(lib):
        own = f'{O}/implib/lib{lib}.a'
        if lib in ('devmgr', 'cfgmgr32'):
            return f'{O}/implib/lib{lib}_extra.a'
        if lib in OURS and lib != name:
            return own
        for f in (f'{IMP}/lib{lib}.a', f'{IMP}/lib{lib.split(".")[0]}.a', f'{LM}../{CPU}-w64-mingw32/lib/lib{lib.split(".")[0]}.a'):
            if os.path.exists(f):
                return f
        print(f'  no import library of {lib}')
        return None
    objects = list(objects) + resources(name) + [S + ('/startup_exe.o' if exe else '/startup.o')]
    write(f'{O}/obj/{name}/objects.rsp', '\n'.join(f'"{o}"' for o in objects))
    wanted = [library(x) for x in (libs + ' ' + delay).split()]
    tail = [f'{IMP}/lib{x}.a' for x in ('msvcrt', 'kernel32', 'ntdll')]
    c = [T + 'clang.exe', '-nostdlib', '-o', f'{O}/{output}', '@' + f'{O}/obj/{name}/objects.rsp', '-Wl,--gc-sections', '-Wl,--error-limit=0', '-Wl,--disable-auto-import', '-s']
    c += ['-mwindows', '-municode', '-Wl,-e,ArcticExeStartup'] if exe else ['-shared', '-Wl,-e,_ArcticDllStartup@12' if X86 else '-Wl,-e,ArcticDllStartup', *(['-Wl,--kill-at,--enable-stdcall-fixup'] if X86 else []), f'{O}/obj/{name}/{name}.def']
    c += [x for x in wanted if x] + tail + [S + '/libros_uuid.a', f'{IMP}/libuuid.a', f'{IMP}/libwinecrt0.a', f'{IMP}/libkernel32.a', f'{IMP}/libmsvcrt.a', '-lclang_rt.builtins-aarch64']
    c += [f'-Wl,-delayload,{x if "." in x else x + ".dll"}' for x in delay.split()]
    builtins = run([T + 'clang.exe', '--print-libgcc-file-name', '-rtlib=compiler-rt'])[1].strip().splitlines()[-1]
    c = [builtins if x.startswith('-lclang_rt') else x for x in c]
    rc, text = run(c)
    missing = collections.Counter(re.findall(r'undefined symbol: (.*)', text))
    if rc:
        print(f'  link: {len(missing)} undefined' + ('' if missing else '\n' + text[-1500:]))
        for symbol in list(missing)[:60]:
            print('     ', symbol[:150])
        others = [line for line in text.splitlines() if 'error:' in line and 'undefined symbol' not in line]
        print('\n'.join(others[:10]))
        return False
    run([sys.executable, '-B', 'D:/WORK_YT/project arctic/ci/fix-reactos-imports.py', f'{O}/{output}'])  # kernelbase_ros is kernelbase
    print(f'  {output}: {os.path.getsize(f"{O}/{output}") // 1024} KB')
    return True


def main():
    names = sys.argv[1:] or list(MODULES)
    uuids = headers()
    support(uuids)
    for m in OURS:
        spec(m)
    # called if present: the Device Manager's old library, undocking
    for dll, exports in (('devmgr.dll', ['DeviceCreateHardwarePageEx']), ('cfgmgr32.dll', ['CM_Request_Eject_PC'])):
        write(f'{O}/obj/{dll}.def', f'LIBRARY {dll}\nEXPORTS\n' + '\n'.join(exports) + '\n')
        run([T + 'dlltool.exe', *(['-m', 'i386', '-k'] if X86 else ['-m', 'arm64']), '-d', f'{O}/obj/{dll}.def', '-l', f'{O}/implib/lib{dll[:-4]}_extra.a', '-D', dll])
    ok = [link(n, compile_all(n)[0]) for n in names]
    print(f'{sum(ok)} of {len(names)} modules linked')


if __name__ == '__main__':
    main()
