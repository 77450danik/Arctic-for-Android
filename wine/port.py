#!/usr/bin/env python3
"""The Android changes Wine 11.18 with Arctic needs, written against this version. Run in the source tree."""
import re
def edit(path, *subs):
    s = open(path, encoding='utf-8', errors='surrogateescape').read()
    for old, new in subs:
        if s.count(old) < 1: raise SystemExit(f'{path}: not found: {old[:70]!r}')
        s = s.replace(old, new, 1)
    open(path, 'w', encoding='utf-8', errors='surrogateescape').write(s)

# Android kills an app for a system call it does not know: ntos and win32k are never asked for
edit('dlls/ntdll/unix/server.c',
     ('    if (win32k_unused) return;\n', '#ifdef __ANDROID__\n    win32k_unused = 1;\n#endif\n    if (win32k_unused) return;\n'),
     ('    if (syscall( __NR_nt_hello, &hello )) return -1;', '#ifdef __ANDROID__\n    errno = ENOSYS;\n    return -1;\n#endif\n    if (syscall( __NR_nt_hello, &hello )) return -1;'))
edit('dlls/win32u/winstation.c', ('    if ((fd = syscall( 0x1002', '#ifdef __ANDROID__\n    return NULL;\n#endif\n    if ((fd = syscall( 0x1002'))
s = open('server/win32k.c', encoding='utf-8').read()
s = s.replace('syscall( __NR_win32k_callout,', 'win32k_syscall(')
i = s.index('/', s.rindex('#include')) if '/' in s[s.rindex('#include'):] else len(s)
i = s.index('\n', s.rindex('#include')) + 1
s = s[:i] + '\n#ifdef __ANDROID__\n#define win32k_syscall(co) (errno = ENOSYS, -1)\n#else\n#define win32k_syscall(co) syscall( __NR_win32k_callout, co )\n#endif\n' + s[i:]
open('server/win32k.c', 'w', encoding='utf-8').write(s)

# the interfaces of the network: netlink is refused, getifaddrs is not
edit('dlls/nsiproxy.sys/ndis.c', ('static int do_not_update = -1;', 'static int do_not_update = 0;'), ('int wine_new_ndis = -1;', 'int wine_new_ndis = 1;'),
     ('    indices = if_nameindex();\n', """#ifdef __ANDROID__
    {
        struct ifaddrs *list, *addr;

        if (getifaddrs( &list )) return 0;
        for (addr = list; addr; addr = addr->ifa_next)
        {
            unsigned int index = if_nametoindex( addr->ifa_name );
            if (index && !find_entry_from_index( index ) && add_entry( index, addr->ifa_name )) ++append_count;
        }
        freeifaddrs( list );
        return append_count;
    }
#endif
    indices = if_nameindex();
"""))

# the address space of an Android process has 39 bits
s = open('server/mapping.c', encoding='utf-8').read()
m = re.search(r'^    free_(?:available_high_)?map_addr\( 0x600000000000, 0x100000000000 \);$', s, re.M)
if not m: raise SystemExit('server/mapping.c: no 64-bit pool:\n' + s[s.find('void init_memory'):][:500])
s = s.replace(m[0], '#ifdef __ANDROID__\n' + m[0].replace('0x600000000000', '0x5000000000').replace('0x100000000000', '0x1000000000') + '\n#else\n' + m[0] + '\n#endif', 1)
open('server/mapping.c', 'w', encoding='utf-8').write(s)

# bionic has no locale data, setlocale() answers C.UTF-8: the language comes from the variable itself
edit('dlls/ntdll/unix/env.c', ('    if (!unix_to_win_locale( setlocale( LC_MESSAGES, NULL ), user_locale )) user_locale[0] = 0;\n',
"""    if (!unix_to_win_locale( setlocale( LC_MESSAGES, NULL ), user_locale )) user_locale[0] = 0;
#ifdef __ANDROID__
    if ((p = getenv( "LC_ALL" )) && *p)
    {
        if (!unix_to_win_locale( p, system_locale )) system_locale[0] = 0;
        if (!unix_to_win_locale( p, user_locale )) user_locale[0] = 0;
    }
#endif
"""))

# userfaultfd is refused to an app
edit('dlls/ntdll/unix/virtual.c', ('#define USE_UFFD_WRITEWATCH\n', '#ifndef __ANDROID__\n#define USE_UFFD_WRITEWATCH\n#endif\n'))
