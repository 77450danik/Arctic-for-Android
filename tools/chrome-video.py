"""Where chrome.dll calls its video decoders: writes wine/modules/dlls/arcticvideo/places.h for the Chrome in
F:/projects/pixel6y-build/chrome (tools/chrome.sh get). Google publishes the symbols: 1 GB, 5.6 unpacked, deleted after."""
import bisect, glob, os, re, struct, subprocess, sys
import numpy as np
W = 'F:/projects/pixel6y-build/chrome/'
OUT = 'F:/projects/pixel 6y/windows-arm64/wine/modules/dlls/arcticvideo/places.h'
PDBUTIL = 'D:/WORK_YT/project arctic/tools/llvm-mingw/bin/llvm-pdbutil.exe'
dll = glob.glob(W + 'dl/chrome/Chrome-bin/*/chrome.dll')[0]
version = os.path.basename(os.path.dirname(dll))

d = open(dll, 'rb').read()
u32 = lambda at: struct.unpack_from('<I', d, at)[0]
pe = u32(60); opt = struct.unpack_from('<H', d, pe + 20)[0]
stamp, image = u32(pe + 8), u32(pe + 24 + 56)
secs = [struct.unpack_from('<8sIIII', d, pe + 24 + opt + 40 * i) for i in range(struct.unpack_from('<H', d, pe + 6)[0])]
text = secs[0]
raw = lambda rva: next(s[4] + rva - s[2] for s in secs if s[2] <= rva < s[2] + s[3])

publics = W + f'publics-{version}.txt'
if not os.path.exists(publics):
    rva, size = struct.unpack_from('<II', d, pe + 24 + 112 + 48); t = raw(rva)
    at = next(u32(t + i + 24) for i in range(0, size, 28) if u32(t + i + 12) == 2)
    a, b, c = struct.unpack_from('<IHH', d, at + 4)
    key = '%08X%04X%04X%s%X' % (a, b, c, d[at + 12:at + 20].hex().upper(), u32(at + 20))
    pdb = W + 'chrome.dll.pdb'
    if not os.path.exists(pdb):
        subprocess.run(['curl', '-fL', '--compressed', '-o', pdb,
                        f'https://chromium-browser-symsrv.commondatastorage.googleapis.com/chrome.dll.pdb/{key}/chrome.dll.pdb'], check=True)
    with open(publics, 'w') as f:
        subprocess.run([PDBUTIL, 'dump', '--publics', pdb], stdout=f, check=True)
    os.remove(pdb)

t = open(publics, encoding='utf-8', errors='replace').read()
funcs = sorted((text[2] + int(a), n) for n, a in re.findall(r'`([^`]+)`\s+flags = function[^,]*, addr = 0001:(\d+)', t))
keys = [a for a, _ in funcs]
code = np.frombuffer(d, '<u4', text[3] // 4, text[4])
branch = (code >> 26 == 0x25) | (code >> 26 == 5)
to = np.arange(len(code)) + ((code << 6).astype('<i4') >> 6).astype(np.int64)


def find(name):
    return next(a for a, n in funcs if n == name or n.startswith(name + '.llvm'))


def calls(function, owner):
    hits = [int(h) * 4 + text[2] for h in np.nonzero(branch & (to == (find(function) - text[2]) // 4))[0]]
    return [h for h in hits if funcs[bisect.bisect_right(keys, h) - 1][1].startswith(owner)]


def one(function, owner):
    r = calls(function, owner)
    return r[0] if len(r) == 1 else sys.exit(f'{function} from {owner}: {[hex(x) for x in r]}')


AV1, VP9 = '?DecodeBuffer@Dav1dVideoDecoder@media@@', '?Decode@VpxVideoDecoder@media@@'
p = {
    'dav1d_open': find('dav1d_open'), 'dav1d_close': find('dav1d_close'), 'dav1d_close_internal': find('close_internal'),
    'dav1d_flush': find('dav1d_flush'), 'dav1d_send_data': find('dav1d_send_data'), 'dav1d_get_picture': find('dav1d_get_picture'),
    'dav1d_picture_unref': find('dav1d_picture_unref'), 'vpx_set_buffers': find('vpx_codec_set_frame_buffer_functions'),
    'vpx_decode': find('vpx_codec_decode'), 'vpx_get_frame': find('vpx_codec_get_frame'), 'vpx_destroy': find('vpx_codec_destroy'),
    'call_open': one('dav1d_open', '?OpenDecoder@Dav1dVideoDecoder'), 'call_close': one('dav1d_close', '?OpenDecoder@Dav1dVideoDecoder'),
    'call_flush': one('dav1d_flush', '?FlushCodec@Dav1dVideoDecoder'), 'call_send': one('dav1d_send_data', AV1),
    'call_picture': one('dav1d_get_picture', AV1), 'call_unref': one('dav1d_picture_unref', AV1),
    'call_decode': one('vpx_codec_decode', VP9), 'call_frame': one('vpx_codec_get_frame', VP9),
    'call_destroy': one('vpx_codec_destroy', '?FreeCodecCtx@'),
}
buffers = calls('vpx_codec_set_frame_buffer_functions', '?Initialize@VpxVideoDecoder@media@@')
assert len(buffers) == 2
# once the picture is wrapped: ldr x9, [x21, #0x20] (the DecoderBuffer's time), str x9, [frame, ...]
near = code[(p['call_frame'] - text[2]) // 4:][:200]
assert 0xf94012a9 in near, 'the DecoderBuffer is no longer in x21, or its time is elsewhere'

with open(OUT, 'w', newline='\n') as f:
    f.write('/* tools/chrome-video.py wrote this: places of chrome.dll, by its build */\nstatic const struct places\n{\n'
            '    UINT stamp, size;\n    UINT buffer_time;  /* media::DecoderBuffer: its time, in microseconds */\n')
    for k in p: f.write(f'    UINT {k};\n')
    f.write('    UINT call_buffers[2];\n} builds[] =\n{\n' f'    {{  /* {version} */\n'
            f'        .stamp = {stamp:#x}, .size = {image:#x}, .buffer_time = 0x20,\n')
    for k, v in p.items(): f.write(f'        .{k} = {v:#x},\n')
    f.write(f'        .call_buffers = {{ {buffers[0]:#x}, {buffers[1]:#x} }},\n    }},\n}};\n')
print(open(OUT).read())
