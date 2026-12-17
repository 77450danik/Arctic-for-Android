"""Every import of the shell against the exports of the DLLs it will run with. Runs in WSL."""
import glob, os, struct, sys
N = '/root/pixel6y/out/nt'
class PE:
    def __init__(s, path):
        s.d = d = open(path, 'rb').read(); pe = struct.unpack_from('<I', d, 60)[0]; n, opt = struct.unpack_from('<H', d, pe + 6)[0], struct.unpack_from('<H', d, pe + 20)[0]
        s.machine = struct.unpack_from('<H', d, pe + 4)[0]; o = pe + 24; s.dir = [struct.unpack_from('<II', d, o + 112 + 8 * i) for i in range(16)]
        s.sec = [struct.unpack_from('<IIII', d, o + opt + 40 * i + 8) for i in range(n)]
    def off(s, rva):
        for vs, va, rs, ro in s.sec:
            if va <= rva < va + max(vs, rs): return rva - va + ro
    def str(s, rva): o = s.off(rva); return s.d[o:s.d.index(b'\0', o)].decode('latin-1')
    def exports(s):
        if not s.dir[0][0]: return set(), set()
        o = s.off(s.dir[0][0]); base, nf, nn, f, names, ords = struct.unpack_from('<IIIIII', s.d, o + 16)
        fo = s.off(f); ordinals = {base + i for i in range(nf) if struct.unpack_from('<I', s.d, fo + 4 * i)[0]}
        return {s.str(struct.unpack_from('<I', s.d, s.off(names) + 4 * i)[0]) for i in range(nn)}, ordinals
    def thunks(s, rva):
        o = s.off(rva)
        while (v := struct.unpack_from('<Q', s.d, o)[0]):
            yield v & 0xffff if v >> 63 else s.str((v & 0x7fffffff) + 2); o += 8
    def imports(s):
        if s.dir[1][0]:
            o = s.off(s.dir[1][0])
            while True:
                a, _, _, name, b = struct.unpack_from('<IIIII', s.d, o); o += 20
                if not name: break
                yield s.str(name), list(s.thunks(a or b)), False
        if s.dir[13][0]:
            o = s.off(s.dir[13][0])
            while True:
                _, name, _, _, names, *_ = struct.unpack_from('<IIIIIIII', s.d, o); o += 32
                if not name: break
                yield s.str(name), list(s.thunks(names)), True
def forwards(p):
    rva, size = p.dir[0]
    if not rva: return
    o = p.off(rva); nf, f = struct.unpack_from('<I', p.d, o + 20)[0], p.off(struct.unpack_from('<I', p.d, o + 28)[0])
    for i in range(nf):
        t = struct.unpack_from('<I', p.d, f + 4 * i)[0]
        if rva <= t < rva + size: yield p.str(t).rsplit('.', 1)
cache = {}
def exports(dll):
    dll = dll.lower()
    if dll not in cache:
        for d in (N + '/c/windows/system32/', N + '/usr/lib/nt/aarch64-windows/'):
            if os.path.exists(d + dll): cache[dll] = PE(d + dll).exports(); break
        else: cache[dll] = None
    return cache[dll]
total = 0
for f in sorted(glob.glob(N + '/c/windows/*.exe') + glob.glob(N + '/c/windows/system32/*.dll')):
    p = PE(f); out = []
    for dll, names, delayed in p.imports():
        e = exports(dll)
        if e is None: out.append(f'{dll}: NO SUCH DLL ({len(names)}{", delayed" if delayed else ""})'); continue
        miss = [str(x) for x in names if x not in e[0] and x not in e[1]]; total += len(miss)
        if miss: out.append(f'{dll}{" (delayed)" if delayed else ""}: {" ".join(miss)}')
    for dll, name in forwards(p):
        e = exports(dll + '.dll')
        if e is None or (name not in e[0] and not name.startswith('#')): out.append(f'forward {dll}.{name}'); total += 1
    print(os.path.basename(f), hex(p.machine), 'ok' if not out else ''); [print('   ', x) for x in out]
print('missing:', total)
