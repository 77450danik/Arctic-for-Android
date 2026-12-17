"""Parts Arctic's .reg files: machine/ is imported with every update, user/ (HKEY_CURRENT_USER) only into a new C:."""
import os, re, sys
D = sys.argv[1]
for kind in ('machine', 'user'): os.makedirs(f'{D}/{kind}', exist_ok=True)
for name in sorted(os.listdir(D)):
    if not name.endswith('.reg'): continue
    raw = open(f'{D}/{name}', 'rb').read(); wide = raw[:2] == b'\xff\xfe'
    text = raw.decode('utf-16' if wide else 'utf-8', 'surrogateescape')
    head, *keys = re.split(r'(?m)^(?=\[)', text)
    for kind in ('machine', 'user'):
        own = [k for k in keys if k.lstrip('[-').upper().startswith(('HKEY_CURRENT_USER', 'HKEY_USERS')) == (kind == 'user')]
        own = [k for k in own if 'PowerShell' not in k.split(']')[0]]   # not on the phone
        own = [re.sub(r'(?m)^"PSModulePath"=.*\n', '', k) for k in own]
        if own:
            body = head + ''.join(own)
            open(f'{D}/{kind}/{name}', 'wb').write(body.encode('utf-16') if wide else body.encode('utf-8', 'surrogateescape'))
    os.remove(f'{D}/{name}')
