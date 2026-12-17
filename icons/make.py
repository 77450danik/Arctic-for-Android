"""Makes the icon theme Win11 out of Win11-icon-theme (https://github.com/yeyushengfan258/Win11-icon-theme, GPL-3.0):
F:/projects/pixel6y-build/icons/Win11/<module>/<id>.ico, which user32 takes instead of the module's own icon.

A picture is "category/name" of the theme, its links followed; "a+b" is b small in the corner of a, "a^b" b above it.
`python make.py sheet` also draws all of them into shots/icons.png. Needs resvg-py (F:/projects/pixel6y-build/tools/py)."""
import importlib.util, io, os, shutil, struct, sys
B = 'F:/projects/pixel6y-build'; A = 'D:/WORK_YT/project arctic'
T = A + '/out/downloads/win11-icon-theme/x/Win11-icon-theme-main'; OUT = B + '/icons/Win11'
sys.dont_write_bytecode = True; sys.path.insert(0, B + '/tools/py')
import resvg_py
from PIL import Image, ImageDraw
HERE = os.path.dirname(os.path.abspath(__file__)); SIZES = (16, 20, 24, 32, 40, 48, 64, 96, 256)
CATEGORIES = ('apps', 'preferences', 'devices', 'places', 'mimes', 'status', 'actions', 'emblems', 'categories')

spec = importlib.util.spec_from_file_location('we10x', A + '/tools/make-we10x-icons.py')  # which picture each icon of the modules is
we10x = importlib.util.module_from_spec(spec); spec.loader.exec_module(we10x)


def find(name, depth=0):
    if name.startswith('own/'): return f'{HERE}/{name[4:]}.svg'
    category, base = name.split('/')
    for c in (category, *[x for x in CATEGORIES if x != category and category != 'emblems']):
        for size in ('scalable', '32', '24', '22', '16'):
            p = f'{T}/src/{c}/{size}/{base}.svg'
            if os.path.exists(p) and os.path.getsize(p) > 150: return p
            for q in (p, f'{T}/links/{c}/{size}/{base}.svg'):  # unpacked on Windows, a link is a file with its target
                if os.path.exists(q) and depth < 6:
                    target = open(q, encoding='utf-8').read().strip()
                    if target.endswith('.svg') and len(target) < 150:
                        f = find(f'{c}/{os.path.basename(target)[:-4]}', depth + 1)
                        if f: return f
    return None


cache = {}


def render(svg, size):
    if (svg, size) not in cache:
        data = resvg_py.svg_to_bytes(svg_string=open(svg, encoding='utf-8').read().replace('currentColor', '#1f1f1f'), width=size, height=size)
        im = Image.open(io.BytesIO(bytes(data))).convert('RGBA')
        if im.size != (size, size):
            full = Image.new('RGBA', (size, size)); full.paste(im, ((size - im.width) // 2, (size - im.height) // 2)); im = full
        cache[svg, size] = im
    return cache[svg, size]


def picture(name, size):
    name, _, top = name.partition('^'); base, _, badge = name.partition('+'); im = render(find(base), size).copy()
    if top:  # the drive Windows is on
        n = round(size * 0.3); im.alpha_composite(render(find(top), n), (round(size * 0.12), round(size * 0.08)))
    if badge:
        n = round(size * 0.5); im.alpha_composite(render(find(badge), n), (size - n, size - n))
    return im


def save(path, name):
    header, entries, data = struct.pack('<HHH', 0, 1, len(SIZES)), b'', b''
    for size in SIZES:
        f = io.BytesIO(); picture(name, size).save(f, 'PNG', optimize=True); png = f.getvalue()
        entries += struct.pack('<BBBBHHII', size % 256, size % 256, 0, 0, 1, 32, len(png), 6 + 16 * len(SIZES) + len(data)); data += png
    os.makedirs(os.path.dirname(path), exist_ok=True); open(path, 'wb').write(header + entries + data)


# what make-we10x-icons.py has no picture for, or what Windows 11 shows otherwise
from table import TABLE
modules = {m: {i: list(n) for i, n in t.items()} for m, t in we10x.MODULES.items()}
for (m, i), n in we10x.WIN11.items(): modules.setdefault(m, {})[i] = [n]
for m, t in TABLE.items():
    for i, n in t.items(): modules.setdefault(m, {})[i] = [n]

shutil.rmtree(OUT, ignore_errors=True); made = []; missing = 0
for m, t in sorted(modules.items()):
    for i, names in sorted(t.items()):
        names = [n.replace('special/', 'places/') for n in names]
        name = next((n for n in names if all(find(x) for x in n.replace('^', '+').split('+'))), None)
        if not name: print('no picture:', m, i, names); missing += 1; continue
        save(f'{OUT}/{m}/{i}.ico', name); made.append((m, i, name))
shutil.copy(T + '/COPYING', OUT + '/COPYING')
start = Image.new('RGBA', (256, 256)); start.alpha_composite(render(find('status/start-here'), 144), (56, 56)); start.save(OUT + '/start.png')  # the Start button, as high as the taskbar
for name, to in (('cmd/1', 'wine/modules/programs/cmd/wcmd'), ('notepad/768', 'wine/modules/programs/notepad/notepad'), ('control/1', 'settings/settings')):
    shutil.copy(f'{OUT}/{name}.ico', f'{HERE}/../{to}.ico')
print(len(made), 'icons,', missing, 'without a picture')
if 'sheet' in sys.argv:
    C = 24; s = Image.new('RGB', (C * 62, (len(made) + C - 1) // C * 66), (236, 238, 242)); d = ImageDraw.Draw(s)
    for k, (m, i, name) in enumerate(made):
        x, y = k % C * 62 + 7, k // C * 66 + 2; im = picture(name, 48); s.paste(im, (x, y), im); d.text((x - 4, y + 50), f'{m[:5]}{i}', fill=(0, 0, 0))
    s.save(B + '/shots/icons.png')
