"""Builds the keyboard layouts (kbdus, kbdur, kbdru) for ARM64: win32u calls their KbdLayerDescriptor."""
import os
from build_shell import B, R, O, T, INCLUDE, DEFINES, run
out = O + '/obj/kbd'
os.makedirs(out, exist_ok=True)
for name in ('kbdus', 'kbdur', 'kbdru'):
    open(f'{out}/{name}.def', 'w').write(f'LIBRARY {name}.dll\nEXPORTS\n  KbdLayerDescriptor @1\n')
    rc, text = run([T + 'clang.exe', '-shared', '-O2', '-w', '-nostdlib', '-nostdinc', '-fms-extensions', *['-D' + d for d in DEFINES], '-D_WIN32_WINNT=0x600', '-DWINVER=0x600',
                    *['-I' + i for i in INCLUDE], f'{R}/dll/keyboard/{name}/{name}.c', f'{out}/{name}.def', '-Wl,-e,KbdLayerDescriptor', '-s', '-o', f'{O}/{name}.dll'])
    print(name, 'ok' if not rc else text[-1500:])
