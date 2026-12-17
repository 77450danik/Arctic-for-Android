#!/usr/bin/env python3
"""Lays the Android modules over the patched Wine tree. Run in the source tree; may be run again."""
import glob, os, shutil, sys
M = '/f/projects/pixel 6y/windows-arm64/wine/modules'
def copy(src, dst):
    if os.path.exists(dst) and open(src, 'rb').read() == open(dst, 'rb').read(): return
    os.makedirs(os.path.dirname(dst), exist_ok=True); shutil.copyfile(src, dst); print('  ', dst)
for root, _, files in os.walk(M):
    for f in files:
        p = os.path.join(root, f); copy(p, os.path.relpath(p, M))
for f in glob.glob('dlls/dwmcore/*'):  # KMS, Wayland and Vulkan parts of the PC
    if os.path.basename(f) not in ('Makefile.in', 'acrylic_noise.h', 'android.c', 'compositor.h', 'dwmcore.c', 'dwmcore.spec', 'scene.c', 'shaders', 'unixlib.h', 'vk.c', 'vk_shaders.h'):
        shutil.rmtree(f) if os.path.isdir(f) else os.remove(f)
if os.path.exists('dlls/winsrv/libinput.c'): os.remove('dlls/winsrv/libinput.c')
def once(path, old, new):
    s = open(path, encoding='utf-8', errors='surrogateescape').read()
    if new in s: return
    if old not in s: sys.exit(f'{path}: not found: {old[:60]!r}')
    open(path, 'w', encoding='utf-8', errors='surrogateescape').write(s.replace(old, new, 1)); print('  ', path)
once('dlls/ntdll/unix/server.c', '#else\nstatic int ntos_hello(', '#else\nenum nt_hello_kind { NT_HELLO_CONNECT = 1, NT_HELLO_PROCESS, NT_HELLO_THREAD };\nstatic int ntos_hello(')
once('dlls/mscoree/shim.c', '#else\n#error "mscoree shim: no jump for this architecture"', '''#elif defined(__aarch64__)
#define SHIM_THUNK(name) \\
    __ASM_GLOBAL_FUNC( shim_##name, "adrp x16, " __ASM_NAME("shim_to_" #name) "\\n\\t" \\
                       "ldr x16, [x16, :lo12:" __ASM_NAME("shim_to_" #name) "]\\n\\t" \\
                       "br x16" )
#else
#error "mscoree shim: no jump for this architecture"''')
once('dlls/netcenter/Makefile.in', 'UNIX_LIBS = -lsystemd\n', 'UNIX_LIBS =\n')
once('dlls/wlanapi/Makefile.in', 'UNIX_LIBS = -lsystemd\n', 'UNIX_LIBS =\n')
once('programs/winlogon/watchdog.c', '''            frame.AddrFrame.Offset = context.Rbp;
#else''', '''            frame.AddrFrame.Offset = context.Rbp;
#elif defined(__aarch64__)
            machine = IMAGE_FILE_MACHINE_ARM64;
            frame.AddrPC.Offset = context.Pc;
            frame.AddrStack.Offset = context.Sp;
            frame.AddrFrame.Offset = context.Fp;
#else''')
# the display may become another laptop's while the session lives (ARCTIC_INPUT_DISPLAY)
once('dlls/winsrv/unixlib.h', "    RIT_HWHEEL,           /* value: 120 per notch, positive to the right */\n", """    RIT_HWHEEL,           /* value: 120 per notch, positive to the right */
    RIT_DISPLAY = 0x100,  /* Android: the display has another size or scale (wine/arctic_surface.h) */
""")
once('dlls/winsrv/rit.c', """            case RIT_HWHEEL:
                send_mouse( MOUSEEVENTF_HWHEEL, 0, 0, event->value );
                break;
""", """            case RIT_HWHEEL:
                send_mouse( MOUSEEVENTF_HWHEEL, 0, 0, event->value );
                break;
            case RIT_DISPLAY:
            {
                HANDLE thread = CreateThread( NULL, 0, display_thread, NULL, 0, NULL );
                if (thread) CloseHandle( thread );
                break;
            }
""")
once('dlls/winsrv/rit.c', "/* The modifiers as the keys themselves say,", """/* Android: the session is shown on another laptop now; the keys do not wait for the programs to hear of it */
static DWORD WINAPI display_thread( void *arg )
{
    MESSAGE( "csrss: the display changed\\n" );
    NtUserCallNoParam( NtUserCallNoParam_DisplayModeChanged );
    return 0;
}

/* The modifiers as the keys themselves say,""")
P = 'dlls/win32u/sysparams.c'
once(P, """    case NtUserCallNoParam_DisplayModeChanged:
        display_mode_changed( FALSE );""", """    case NtUserCallNoParam_DisplayModeChanged:
        display_mode_changed( TRUE );  /* Android: no program asked for it, and all of them are told here */""")
once(P, """    DEVMODEW current_mode = {.dmSize = sizeof(DEVMODEW)};

    /* A screen of another size""", """    DEVMODEW current_mode = {.dmSize = sizeof(DEVMODEW)};
    UINT old_dpi = primary_source_dpi(), new_dpi;

    /* A screen of another size""")
once(P, """static void display_mode_changed( BOOL broadcast )
{""", """static UINT primary_source_dpi(void)
{
    struct source *primary = find_source( NULL );
    UINT dpi = primary ? primary->dpi : 0;

    if (primary) source_release( primary );
    return dpi;
}

static void display_mode_changed( BOOL broadcast )
{""")
once(P, """        NtUserPostMessage( NtUserGetForegroundWindow(), WM_WINE_CLIPCURSOR, SET_CURSOR_FSCLIP, 0 );
    }
    remaximize_windows();""", """        NtUserPostMessage( NtUserGetForegroundWindow(), WM_WINE_CLIPCURSOR, SET_CURSOR_FSCLIP, 0 );
    }
    /* Android: the new display may have another scale too */
    new_dpi = primary_source_dpi();
    if (old_dpi && new_dpi && old_dpi != new_dpi) arctic_tell_windows_dpi_changed( old_dpi, new_dpi );
    remaximize_windows();""")
# the one mode of the display is the laptop's: what the registry keeps of the last laptop's does not count
once(P, """    if (read_source_mode( source->key, ENUM_REGISTRY_SETTINGS, &saved ) &&
        saved.dmPelsWidth""", """    if (0 /* Android: the display has one mode, kept maybe from another laptop */ &&
        read_source_mode( source->key, ENUM_REGISTRY_SETTINGS, &saved ) && saved.dmPelsWidth""")
once(P, """        if (!read_source_mode( source->key, ENUM_CURRENT_SETTINGS, &virtual ) || is_detached_mode( &virtual ))
            virtual = physical;
""", """        DEVMODEW last = {.dmSize = sizeof(last)};

        another = !read_source_mode( source->key, WINE_ENUM_PHYSICAL_SETTINGS, &last ) ||
                  last.dmPelsWidth != physical.dmPelsWidth || last.dmPelsHeight != physical.dmPelsHeight;
        if (another || !read_source_mode( source->key, ENUM_CURRENT_SETTINGS, &virtual ) || is_detached_mode( &virtual ))
            virtual = physical;
""")
once(P, """    if (current == &detached || !read_source_mode( source->key, ENUM_REGISTRY_SETTINGS, &dummy ))""",
        """    if (current == &detached || another || !read_source_mode( source->key, ENUM_REGISTRY_SETTINGS, &dummy ))""")
once(P, """    physical = modes_count == 1 ? *modes : *current;
    if (ctx->is_primary)""", """    BOOL another = FALSE;  /* Android: another laptop's screen */

    physical = modes_count == 1 ? *modes : *current;
    if (ctx->is_primary)""")
# C: is on /sdcard: FUSE, where every call costs 0.1-0.4 ms and reading system32 120 ms. Android looks names up
# there without regard to case, as NTFS with nocase does on the PC: a name that is not found at once is not there.
F = 'dlls/ntdll/unix/file.c'
once(F, """            if (strcmp( fstype, "ntfs" ) && strcmp( fstype, "ntfs3" )) break;
""", """            if (!strcmp( fstype, "fuse" ))
            {
                /* Android's shared storage: the mount point is the fifth field */
                char *point = line;
                for (i = 0; i < 4 && point; i++) if ((point = strchr( point, ' ' ))) point++;
                nocase = point && !strncmp( point, "/storage/", 9 );
                break;
            }
            if (strcmp( fstype, "ntfs" ) && strcmp( fstype, "ntfs3" )) break;
""")
once(F, "        looked_up = (errno == ENOENT);\n", "        looked_up = (errno == ENOENT || errno == EINVAL || errno == EPERM);  /* Android: names it does not allow */\n")
once(F, """static BOOLEAN get_dir_case_sensitivity( int root_fd, const char *dir )
{
#if""", """static BOOLEAN is_nocase_mount( int root_fd, const char *dir );
static BOOLEAN has_tilde( const WCHAR *name, int length );

static BOOLEAN get_dir_case_sensitivity( int root_fd, const char *dir )
{
#ifdef __ANDROID__
    if (is_nocase_mount( root_fd, dir )) return FALSE;
#endif
#if""")
once(F, """            unix_name[ret] = 0;
#ifdef HAVE_GETATTRLIST
            if (!(status = read_directory_data_getattrlist""", """            unix_name[ret] = 0;
#ifdef __ANDROID__
            if (!has_tilde( mask->Buffer, mask->Length / sizeof(WCHAR) ) && is_nocase_mount( AT_FDCWD, "." ))
                return read_directory_data_nocase( data, unix_name, mask );
#endif
#ifdef HAVE_GETATTRLIST
            if (!(status = read_directory_data_getattrlist""")
once(F, """/***********************************************************************
 *           read_directory_data
 *
 * Read the full""", """/* one name where the kernel ignores case: the directory is read only as far as the name, for its real case */
static NTSTATUS read_directory_data_nocase( struct dir_data *data, const char *unix_name, const UNICODE_STRING *mask )
{
    WCHAR buffer[MAX_DIR_ENTRY_LEN];
    NTSTATUS status = STATUS_SUCCESS;
    struct dirent *de;
    struct stat st;
    DIR *dir;

    if (stat( unix_name, &st ) == -1) return STATUS_SUCCESS;  /* no entries: it is not there */
    if (!(dir = opendir( "." ))) return STATUS_NO_SUCH_FILE;
    while ((de = readdir( dir )))
    {
        int ret = ntdll_umbstowcs( de->d_name, strlen( de->d_name ), buffer, MAX_DIR_ENTRY_LEN );
        if (ret != mask->Length / sizeof(WCHAR) || wcsnicmp( buffer, mask->Buffer, ret )) continue;
        if (!append_entry( data, de->d_name, NULL, NULL )) status = STATUS_NO_MEMORY;
        break;
    }
    closedir( dir );
    return status;
}


/***********************************************************************
 *           read_directory_data
 *
 * Read the full""")
# a file system without extended attributes (Android's shared storage) is asked for them once, not twice a file
once(F, "static int fd_get_file_info( HANDLE handle,", """static dev_t no_xattr_dev;  /* the last device that answered so */

static int fd_get_file_info( HANDLE handle,""")
once(F, """    attr_len = xattr_fget( fd, XATTR_REPARSE, buffer, sizeof(buffer) );
    if (attr_len >= 0 && attr_len >= sizeof(ULONG))
    {
        *attr |= FILE""", """    if (no_xattr_dev && st->st_dev == no_xattr_dev) return ret;
    attr_len = xattr_fget( fd, XATTR_REPARSE, buffer, sizeof(buffer) );
    if (attr_len == -1 && errno == ENOTSUP && (S_ISREG( st->st_mode ) || S_ISDIR( st->st_mode ))) no_xattr_dev = st->st_dev;
    if (attr_len >= 0 && attr_len >= sizeof(ULONG))
    {
        *attr |= FILE""")
once(F, """    *attr |= get_file_attributes( st );

    attr_len = xattr_get( path, XATTR_REPARSE, buffer, sizeof(buffer) );
""", """    *attr |= get_file_attributes( st );

    if (no_xattr_dev && st->st_dev == no_xattr_dev)
    {
        if (is_hidden_file( path )) *attr |= FILE_ATTRIBUTE_HIDDEN;
        return ret;
    }
    attr_len = xattr_get( path, XATTR_REPARSE, buffer, sizeof(buffer) );
    if (attr_len == -1 && errno == ENOTSUP && (S_ISREG( st->st_mode ) || S_ISDIR( st->st_mode ))) no_xattr_dev = st->st_dev;
""")
# Start and search read every folder of shortcuts and every icon anew each time they open: 10 ms on the PC, most of
# a second here. What was read is kept until one of those folders changes, and is read once before it is asked for.
I = 'dlls/startui/items.c'
once(I, """/* the shortcuts and folders of one folder, added to a list;""", """/* the folders All programs was read from, and when each last changed */
static struct { WCHAR path[MAX_PATH]; FILETIME time; } read_folders[64];
static UINT read_folder_count;
static BOOL read_folders_all;          /* they fit */

static FILETIME folder_time( const WCHAR *dir )
{
    WIN32_FILE_ATTRIBUTE_DATA data;

    if (!GetFileAttributesExW( dir, GetFileExInfoStandard, &data )) memset( &data, 0, sizeof(data) );
    return data.ftLastWriteTime;
}

static void remember_folder( const WCHAR *dir )
{
    for (UINT i = 0; i < read_folder_count; i++) if (!wcsicmp( read_folders[i].path, dir )) return;
    if (read_folder_count == ARRAY_SIZE(read_folders))
    {
        read_folders_all = FALSE;
        return;
    }
    lstrcpynW( read_folders[read_folder_count].path, dir, MAX_PATH );
    read_folders[read_folder_count++].time = folder_time( dir );
}

static BOOL folders_unchanged(void)
{
    if (!root || !read_folders_all || !read_folder_count || external_count > ARRAY_SIZE(external_items) / 2) return FALSE;
    for (UINT i = 0; i < read_folder_count; i++)
    {
        FILETIME now = folder_time( read_folders[i].path );
        if (CompareFileTime( &now, &read_folders[i].time )) return FALSE;
    }
    return TRUE;
}

static void collapse( struct item *items, UINT count )
{
    for (UINT i = 0; i < count; i++)
    {
        items[i].expanded = FALSE;
        if (items[i].children) collapse( items[i].children, items[i].child_count );
    }
}

/* the shortcuts and folders of one folder, added to a list;""")
once(I, """    if (!dir[0]) return;
    swprintf( pattern, ARRAY_SIZE(pattern), L"%s\\\\*", dir );""", """    if (!dir[0]) return;
    remember_folder( dir );
    swprintf( pattern, ARRAY_SIZE(pattern), L"%s\\\\*", dir );""")
once(I, """    struct item *accessories;

    if (root) free_items( root, root_count );""", """    struct item *accessories;

    if (folders_unchanged())
    {
        collapse( root, root_count );
        return;
    }
    read_folder_count = 0;
    read_folders_all = TRUE;
    if (root) free_items( root, root_count );""")
once(I, """    item->added = data.ftCreationTime;
    return item;
}

static struct item *find_item(""", """    item->added = data.ftCreationTime;
    /* kept with the rest until its folder changes */
    {
        WCHAR dir[MAX_PATH];

        lstrcpynW( dir, key, ARRAY_SIZE(dir) );
        if ((slash = wcsrchr( dir, '\\\\' ))) *slash = 0;
        remember_folder( dir );
    }
    return item;
}

static struct item *find_item(""")
once('dlls/startui/startui.h', "void menu11_hide(void);\n", "void menu11_hide(void);\nvoid menu11_warm(void);\n")
once('dlls/startui/menu11.c', "void menu11_toggle( HWND tray_window,", """/* a few seconds after the taskbar is there: what the menu needs is read and drawn once, out of sight, so that the
 * first time it opens is as quick as the next */
void menu11_warm(void)
{
    HDC screen, hdc;
    HBITMAP bitmap;

    if (menu11_visible() || !create_menu()) return;
    items_reload();
    modern_settings_load( STYLE_WIN11, &settings );
    load_recommended();
    place();
    set_mode( MODE_HOME );
    start_look_load( STYLE_WIN11, &look );
    palette_init( &pal, look_apply( menu, &look ) );
    screen = GetDC( NULL );
    hdc = CreateCompatibleDC( screen );
    bitmap = SelectObject( hdc, CreateCompatibleBitmap( screen, WIDTH, height ) );
    paint_pins( hdc );
    DeleteObject( SelectObject( hdc, bitmap ) );
    DeleteDC( hdc );
    ReleaseDC( NULL, screen );
    free_recommended();
}

void menu11_toggle( HWND tray_window,""")
once('dlls/startui/search.c', """HWND WINAPI ArcticSearchCreate( HWND tray_window )
{
    if (search_button) return search_button;
""", """static void CALLBACK warm_menus( HWND hwnd, UINT msg, UINT_PTR id, DWORD time )
{
    KillTimer( NULL, id );
    if (start_style_load() == STYLE_WIN11) menu11_warm();
}

HWND WINAPI ArcticSearchCreate( HWND tray_window )
{
    if (search_button) return search_button;
    SetTimer( NULL, 0, 3000, warm_menus );
""")
# every program waits for the server: it goes before them, as Android's own service threads do
once('server/main.c', "    init_registry();\n", "    setpriority( PRIO_PROCESS, 0, -8 );\n    init_registry();\n")
once('server/main.c', "#include <sys/time.h>\n", "#include <sys/time.h>\n#include <sys/resource.h>\n")
# the phone has no PowerShell and no Control Panel: Settings (programs/settings) stands in for control.exe
once(I, """    { IDS_POWERSHELL,    L"%ProgramFiles%\\\\PowerShell\\\\7\\\\pwsh.exe", NULL, L"powershell pwsh terminal" },
""", "")
once(I, 'IDS_CONTROL_PANEL, L"%SystemRoot%\\\\system32\\\\control.exe", NULL, L"control panel settings"',
        'IDS_SETTINGS,      L"%SystemRoot%\\\\system32\\\\control.exe", NULL, L"settings control panel"')
once(I, 'L"builtin:notepad.exe", L"builtin:pwsh.exe", L"builtin:snippingtool.exe" };',
        'L"builtin:notepad.exe", L"builtin:cmd.exe", L"builtin:control.exe" };')
once(I, """    if (!find_item( L"builtin:pwsh.exe" )) keys[7] = L"builtin:cmd.exe";
""", "")
once(I, """static const struct builtin applets[] =
{
    { IDS_CPL_DISPLAY,  L"desk.cpl", NULL, L"display screen resolution scale monitor" },
""", """static const struct builtin applets[] =
{
#if 0  /* Android: pages of Settings */
""")
once(I, """L"power options battery sleep" },
};""", """L"power options battery sleep" },
#endif
    { 0 }
};""")
once(I, """    for (UINT i = 0; i < ARRAY_SIZE(applets); i++)
    {""", """    for (UINT i = 0; i < ARRAY_SIZE(applets) && applets[i].path; i++)
    {""")
# the classic menu's copies of the pins: there is no classic menu, and they came back as pins, "(2)", "(3)"
once(I, """    if (busy || FAILED(SHGetFolderPathW( NULL, CSIDL_STARTMENU,""", """    if (1 || busy || FAILED(SHGetFolderPathW( NULL, CSIDL_STARTMENU,""")
once('dlls/startui/common.c', "case FOLDER_SETTINGS:  open_folder_id( CSIDL_CONTROLS ); break;",
     "case FOLDER_SETTINGS:  ShellExecuteW( NULL, NULL, L\"control.exe\", NULL, NULL, SW_SHOWNORMAL ); break;")
# tracert: who answered that the packet did not get through, not where it was going
once('dlls/nsiproxy.sys/icmp_echo.c', """            icmp_h->type = e->ee_type;
            icmp_h->code = e->ee_code;
            TRACE( "got error packet type %d, code %d.\\n", icmp_h->type, icmp_h->code );
            break;
        }
#endif
        }
    }
    return TRUE;
}
#endif

static int ipv4_parse""", """            icmp_h->type = e->ee_type;
            icmp_h->code = e->ee_code;
            TRACE( "got error packet type %d, code %d.\\n", icmp_h->type, icmp_h->code );
            if (SO_EE_OFFENDER( e )->sa_family == AF_INET)
                memcpy( msg->msg_name, SO_EE_OFFENDER( e ), sizeof(struct sockaddr_in) );
            break;
        }
#endif
        }
    }
    return TRUE;
}
#endif

static int ipv4_parse""")
once('dlls/taskbarcpl/main.c', '#include "commctrl.h"\n', '#include "shellapi.h"\n#include "commctrl.h"\n')
once('dlls/taskbarcpl/main.c', """    return cp_open( page < PAGE_COUNT ? page : 0, 0 );""",
     """    return (INT_PTR)ShellExecuteW( NULL, NULL, L"control.exe", L"taskbar", NULL, SW_SHOWNORMAL ) > 32;  /* Android: Settings */""")
# ports: in Arctic the kernel's ntos serves them; not carried over to the server yet
s = open('server/alpc.c', encoding='utf-8').read()
if 'DECL_HANDLER(alpc_connect_port)' not in s:
    for name in ('connect_port', 'accept_connect', 'send_message', 'receive_message', 'disconnect_port'):
        s += f'\nDECL_HANDLER(alpc_{name})\n{{\n    set_error( STATUS_NOT_IMPLEMENTED );\n}}\n'
    open('server/alpc.c', 'w', encoding='utf-8').write(s); print('   server/alpc.c')
# the icons of Windows 11 (icons/make.py) where nothing else was chosen, and its logo on Start
s = open('dlls/user32/exticon.c', encoding='utf-8', errors='surrogateescape').read()
if 'L"We10X"' in s: open('dlls/user32/exticon.c', 'w', encoding='utf-8', errors='surrogateescape').write(s.replace('L"We10X"', 'L"Win11"')); print('   dlls/user32/exticon.c')
once('dlls/startui/taskbtn.c', '''    RegGetValueW( HKEY_CURRENT_USER, REG_KEY, L"StartImage", RRF_RT_REG_SZ, NULL, path, &size );
    if (!path[0])''', '''    if (RegGetValueW( HKEY_CURRENT_USER, REG_KEY, L"StartImage", RRF_RT_REG_SZ, NULL, path, &size ) || !path[0])
        lstrcpyW( path, L"C:\\\\windows\\\\Resources\\\\Icons\\\\Win11\\\\start.png" );
    if (!path[0])''')
# D: is the phone's storage (session.sh): its name in This PC, "Телефон"
once('dlls/mountmgr.sys/device.c', '''    volume->label[0] = 0;
    if (!volume->unix_mount) return;
    if (MOUNTMGR_CALL( read_volume_file, &params )) return;

    p = buffer + size;''', '''    volume->label[0] = 0;
    if (!volume->unix_mount) return;
    if (!strcmp( volume->unix_mount, "/sdcard" )) wcscpy( volume->label, L"\\x0422\\x0435\\x043b\\x0435\\x0444\\x043e\\x043d" );
    if (MOUNTMGR_CALL( read_volume_file, &params )) return;

    p = buffer + size;''')
# as the display changes there is no monitor for a moment, and the clock of the desktop went to its corner
once('dlls/startui/gadgets.c', """    case WM_DISPLAYCHANGE:
        for (int i = 0; i < W_KINDS; i++) if (gadgets[i].hwnd) gadget_place( i );
        return 0;""", """    case WM_DISPLAYCHANGE:
        SetTimer( hwnd, TIMER_PLACE, 400, NULL );
        return 0;""")
once('dlls/startui/gadgets.c', "#define TIMER_CARET 3\n", "#define TIMER_CARET 3\n#define TIMER_PLACE 4\n")
once('dlls/startui/gadgets.c', """        if (wparam == TIMER_ICONS)
        {""", """        if (wparam == TIMER_PLACE)
        {
            KillTimer( hwnd, TIMER_PLACE );
            for (int i = 0; i < W_KINDS; i++) if (gadgets[i].hwnd) gadget_place( i );
            return 0;
        }
        if (wparam == TIMER_ICONS)
        {""")
# fc /b; options that change only how a text is compared (/l, /n, /w, /t...) are no reason to refuse
once('programs/fc/fc.c', "int __cdecl wmain(int argc, WCHAR *argv[])\n{", r"""static int compare_binary( const WCHAR *filename1, const WCHAR *filename2 )
{
    FILE *file1 = _wfopen( filename1, L"rb" ), *file2 = _wfopen( filename2, L"rb" );
    unsigned long long at = 0;
    int a, b, ret = 0;

    if (!file1 || !file2)
    {
        wprintf( L"FC: cannot open %s - No such file or folder\n", file1 ? filename2 : filename1 );
        return 2;
    }
    wprintf( L"Comparing files %s and %s\n", filename1, filename2 );
    while ((a = getc( file1 )) != EOF & (b = getc( file2 )) != EOF)
    {
        if (a != b) { wprintf( L"%08I64X: %02X %02X\n", at, a, b ); ret = 1; }
        at++;
    }
    if (a != b)
    {
        wprintf( L"FC: %s longer than %s\n", a == EOF ? filename2 : filename1, a == EOF ? filename1 : filename2 );
        ret = 1;
    }
    else if (!ret) wprintf( L"FC: no differences encountered\n\n" );
    return ret;
}

int __cdecl wmain(int argc, WCHAR *argv[])
{
    BOOL binary = FALSE;""")
once('programs/fc/fc.c', """            if (!wcsicmp( argv[i] + 1, L"c" )) option_case_insensitive = TRUE;
""", """            if (!wcsicmp( argv[i] + 1, L"c" )) option_case_insensitive = TRUE;
            else if (!wcsicmp( argv[i] + 1, L"b" )) binary = TRUE;
            else if (wcschr( L"aAlLnNtTwWuU0123456789", argv[i][1] )) {}
""")
once('programs/fc/fc.c', "    return compare_files( filename1, filename2 );\n}", "    if (binary) return compare_binary( filename1, filename2 );\n    return compare_files( filename1, filename2 );\n}")
# GDI drawing into a window of another process, as a browser's GPU process does: a surface of its own, which dwm.exe
# lays over the window's (ARCTIC_SURFACE_FOREIGN). Wine draws nothing there
once('dlls/win32u/dce.c', """static void update_visible_region( struct dce *dce )
{""", """#define FOREIGN_SURFACES 16
static struct { HWND hwnd; RECT rect; struct window_surface *surface; } foreign_surfaces[FOREIGN_SURFACES];
static pthread_mutex_t foreign_lock = PTHREAD_MUTEX_INITIALIZER;

/* the surface of a toplevel of another process, top_rect big; with a reference */
static struct window_surface *get_foreign_surface( HWND hwnd, const RECT *top_rect )
{
    RECT rect = { 0, 0, top_rect->right - top_rect->left, top_rect->bottom - top_rect->top };
    struct window_surface *surface = NULL, *old = NULL;
    struct ratio raw_dpi;
    int slot = -1;

    if (IsRectEmpty( &rect ) || rect.right > 16384 || rect.bottom > 16384) return NULL;
    if (get_window_long( hwnd, GWL_EXSTYLE ) & WS_EX_LAYERED) return NULL;
    rect = get_surface_rect( rect );

    pthread_mutex_lock( &foreign_lock );
    for (int i = 0; i < FOREIGN_SURFACES; i++)
    {
        if (foreign_surfaces[i].hwnd == hwnd) { slot = i; break; }
        if (foreign_surfaces[i].hwnd && !is_window( foreign_surfaces[i].hwnd ))
        {
            window_surface_release( foreign_surfaces[i].surface );
            memset( &foreign_surfaces[i], 0, sizeof(foreign_surfaces[i]) );
        }
        if (slot == -1 && !foreign_surfaces[i].hwnd) slot = i;
    }
    if (slot != -1 && foreign_surfaces[slot].hwnd && !EqualRect( &foreign_surfaces[slot].rect, &rect ))
    {
        old = foreign_surfaces[slot].surface;
        memset( &foreign_surfaces[slot], 0, sizeof(foreign_surfaces[slot]) );
    }
    if (slot != -1 && !foreign_surfaces[slot].hwnd)
    {
        get_win_monitor_dpi( hwnd, &raw_dpi );
        create_window_surface( hwnd, FALSE, &rect, raw_dpi, &surface );
        if (surface == &dummy_surface) surface = NULL;
        if (surface)
        {
            foreign_surfaces[slot].hwnd = hwnd;
            foreign_surfaces[slot].rect = rect;
            foreign_surfaces[slot].surface = surface;
        }
    }
    else if (slot != -1) surface = foreign_surfaces[slot].surface;
    if (surface) window_surface_add_ref( surface );
    pthread_mutex_unlock( &foreign_lock );
    if (old) window_surface_release( old );
    return surface;
}

/* nobody waits for messages in the threads that draw so: each drawing goes out as its DC is released */
static void flush_foreign_surfaces(void)
{
    struct window_surface *surface;

    for (int i = 0; i < FOREIGN_SURFACES; i++)
    {
        if (!foreign_surfaces[i].hwnd) continue;
        pthread_mutex_lock( &foreign_lock );
        if ((surface = foreign_surfaces[i].surface)) window_surface_add_ref( surface );
        pthread_mutex_unlock( &foreign_lock );
        if (!surface) continue;
        window_surface_flush( surface );
        window_surface_release( surface );
    }
}

static void update_visible_region( struct dce *dce )
{""")
once('dlls/win32u/dce.c', """            if (surface) window_surface_add_ref( surface );
            release_win_ptr( win );
        }
    }

    if (!surface) SetRectEmpty( &top_rect );""", """            if (surface) window_surface_add_ref( surface );
            release_win_ptr( win );
        }
        else if (win == WND_OTHER_PROCESS) surface = get_foreign_surface( top_win, &top_rect );
    }

    if (!surface) SetRectEmpty( &top_rect );""")
once('dlls/win32u/dce.c', """    release_opengl_drawables( &drawables );
    return ret;
}

/***********************************************************************
 *           NtUserGetDCEx (win32u.@)""", """    release_opengl_drawables( &drawables );
    flush_foreign_surfaces();
    return ret;
}

/***********************************************************************
 *           NtUserGetDCEx (win32u.@)""")
# Start shows a program's own icon, without the arrow of its shortcut
once('dlls/startui/items.c', "HBITMAP items_icon( struct item *item, BOOL large )\n{", """static void icon_of_target( struct item *item )
{
    WCHAR target[MAX_PATH];

    if (item->kind != ITEM_PROGRAM || item->icon_path[0] || wcsicmp( path_extension( item->path ), L".lnk" )) return;
    if (link_target( item->path, target, ARRAY_SIZE(target) ) && !wcsicmp( path_extension( target ), L".exe" ))
        lstrcpynW( item->icon_path, target, ARRAY_SIZE(item->icon_path) );
}

HBITMAP items_icon( struct item *item, BOOL large )
{""")
once('dlls/startui/items.c', """    if (*cache || item->kind == ITEM_HEADER) return *cache;
""", """    if (*cache || item->kind == ITEM_HEADER) return *cache;
    icon_of_target( item );
""")
once('dlls/startui/items.c', """    item->icon_other = NULL;
    if (item->icon_path[0] && item->kind == ITEM_PROGRAM)
        PrivateExtractIconsW(""", """    item->icon_other = NULL;
    icon_of_target( item );
    if (item->icon_path[0] && item->kind == ITEM_PROGRAM)
        PrivateExtractIconsW(""")
# a shared mapping the system refuses: what it was of, for the log
once('dlls/ntdll/unix/virtual.c', """        case EPERM:  /* access error, fall back to read() */
            if (vprot & VPROT_WRITE) return STATUS_ACCESS_DENIED;""", """        case EPERM:  /* access error, fall back to read() */
            if (vprot & VPROT_WRITE)
            {
                char link[64], name[256];
                int error = errno, len;

                snprintf( link, sizeof(link), "/proc/self/fd/%d", fd );
                len = readlink( link, name, sizeof(name) - 1 );
                name[max( len, 0 )] = 0;
                ERR( "shared mapping of fd %d (%s, flags %#x) at %s: %s\\n", fd, name, fcntl( fd, F_GETFL ),
                     wine_dbgstr_longlong(offset), strerror( error ) );
                return STATUS_ACCESS_DENIED;
            }""")
# Vulkan windows: Android's surfaces are not in Wine's lists; the bit of Wayland's, which is not here, stands for them
once('dlls/win32u/vulkan.c', "static VkResult convert_instance_create_info(", """static const char *host_extension( const char *name )
{
    return strcmp( name, "VK_KHR_wayland_surface" ) ? name : "VK_KHR_android_surface";
}

static VkResult convert_instance_create_info(""")
once('dlls/win32u/vulkan.c', """#define USE_VK_EXT(x) if (instance->obj.extensions.has_ ## x) extensions[count++] = #x;
    ALL_VK_INSTANCE_EXTS""", """#define USE_VK_EXT(x) if (instance->obj.extensions.has_ ## x) extensions[count++] = host_extension( #x );
    ALL_VK_INSTANCE_EXTS""")
once('dlls/win32u/vulkan.c', """        const char *extension = properties[i].extensionName;
#define USE_VK_EXT(x)                           \\
        if (!strcmp( extension, #x ))           \\
        {                                       \\
            extensions.has_ ## x = 1;           \\
            TRACE( "  - %s\\n", extension );     \\
        } else
        ALL_VK_INSTANCE_EXTS""", """        const char *extension = properties[i].extensionName;
#define USE_VK_EXT(x)                           \\
        if (!strcmp( extension, host_extension( #x ) )) \\
        {                                       \\
            extensions.has_ ## x = 1;           \\
            TRACE( "  - %s\\n", extension );     \\
        } else
        ALL_VK_INSTANCE_EXTS""")
# Windows' windows are BGRA, and ANGLE and DXVK ask for nothing else; Android's are RGBA. A BGRA swapchain is an RGBA one
# whose images are seen as BGRA: red and blue have changed places in it, which dwm.exe puts right as it shows them
once('include/wine/gdi_driver.h', """    BOOL                               raw;            /* use the raw physical position and size for the host client surface */
};""", """    BOOL                               raw;            /* use the raw physical position and size for the host client surface */
    BOOL                               bgra;           /* Android: the pixels of its RGBA buffers are BGRA */
};""")
V = 'dlls/win32u/vulkan.c'
once(V, "static VkResult win32u_vkGetPhysicalDeviceSurfaceFormatsKHR(", """/* BGRA after the formats of the host; used: how many the host has given, and room for */
static VkResult add_bgra_format( VkResult res, uint32_t *count, uint32_t room, VkSurfaceFormatKHR *format )
{
    if (res < 0) return res;
    if (!format)
    {
        ++*count;
        return res;
    }
    if (*count >= room) return VK_INCOMPLETE;
    format->format = VK_FORMAT_B8G8R8A8_UNORM;
    format->colorSpace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
    ++*count;
    return res;
}

static VkResult win32u_vkGetPhysicalDeviceSurfaceFormatsKHR(""")
s = open(V, encoding='utf-8').read()
if 'add_bgra_format( res, format_count' not in s:
    import re
    a = re.search(r"    return instance->p_vkGetPhysicalDeviceSurfaceFormatsKHR\(([^;]*)\);\n", s)
    b = re.search(r"    return instance->p_vkGetPhysicalDeviceSurfaceFormats2KHR\(([^;]*)\);\n", s)
    if not a or not b: sys.exit('vulkan.c: the surface formats are elsewhere')
    s = s.replace(a.group(0), """    {
        uint32_t room = *format_count;
        VkResult res = instance->p_vkGetPhysicalDeviceSurfaceFormatsKHR(%s);
        return add_bgra_format( res, format_count, room, formats && *format_count < room ? &formats[*format_count] : formats );
    }
""" % a.group(1)).replace(b.group(0), """    {
        uint32_t room = *format_count;
        VkResult res = instance->p_vkGetPhysicalDeviceSurfaceFormats2KHR(%s);
        return add_bgra_format( res, format_count, room, !formats ? NULL :
                                *format_count < room ? &formats[*format_count].surfaceFormat : &formats->surfaceFormat );
    }
""" % b.group(1))
    open(V, 'w', encoding='utf-8').write(s); print('  ', V, 'formats')
once(V, """    if (!(swapchain = calloc( 1, sizeof(*swapchain) ))) return VK_ERROR_OUT_OF_HOST_MEMORY;

    if ((res = device->p_vkCreateSwapchainKHR(""", """    static const VkFormat both[] = { VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_B8G8R8A8_UNORM, VK_FORMAT_R8G8B8A8_SRGB, VK_FORMAT_B8G8R8A8_SRGB };
    VkImageFormatListCreateInfo format_list = {.sType = VK_STRUCTURE_TYPE_IMAGE_FORMAT_LIST_CREATE_INFO, .viewFormatCount = 4, .pViewFormats = both};

    if ((surface->client->bgra = create_info->imageFormat == VK_FORMAT_B8G8R8A8_UNORM))
    {
        VkBaseOutStructure *list = find_next_struct( create_info_host.pNext, VK_STRUCTURE_TYPE_IMAGE_FORMAT_LIST_CREATE_INFO );

        create_info_host.imageFormat = VK_FORMAT_R8G8B8A8_UNORM;
        create_info_host.flags |= VK_SWAPCHAIN_CREATE_MUTABLE_FORMAT_BIT_KHR;
        if (list)  /* the program's own, a copy of the thunks */
        {
            ((VkImageFormatListCreateInfo *)list)->viewFormatCount = 4;
            ((VkImageFormatListCreateInfo *)list)->pViewFormats = both;
        }
        else
        {
            format_list.pNext = create_info_host.pNext;
            create_info_host.pNext = &format_list;
        }
    }

    if (!(swapchain = calloc( 1, sizeof(*swapchain) ))) return VK_ERROR_OUT_OF_HOST_MEMORY;

    if ((res = device->p_vkCreateSwapchainKHR(""")
# sound goes to the laptop (winephone.drv)
once('dlls/mmdevapi/main.c', 'L"pulse,alsa,oss,coreaudio"', 'L"phone"')
once('dlls/mmdevapi/audiovolume.c', "entry->level = flow == eCapture ? 1.f : 0.5f;", "entry->level = 1.f;  /* Android: the laptop has the knob */")
# the pages of Chrome get the phone's video decoders (dlls/arcticvideo)
once('dlls/ntdll/loader.c', """    if (path_name != search_path) RtlReleasePath( path_name );
    return nts;
}


/******************************************************************
 *\t\tLdrGetDllFullName (NTDLL.@)""", """    if (path_name != search_path) RtlReleasePath( path_name );
    if (nts == STATUS_SUCCESS && wm && !wcsicmp( wm->ldr.BaseDllName.Buffer, L"chrome.dll" ) &&
        wcsstr( NtCurrentTeb()->Peb->ProcessParameters->CommandLine.Buffer, L"--type=renderer" ))
    {
        static const UNICODE_STRING video = RTL_CONSTANT_STRING( L"arcticvideo.dll" );
        static BOOL done;
        HMODULE module;

        if (!done)
        {
            done = TRUE;
            LdrLoadDll( NULL, NULL, &video, &module );
        }
    }
    return nts;
}


/******************************************************************
 *\t\tLdrGetDllFullName (NTDLL.@)""")
# the layout files (kbdur.dll...) are of the machine's own kind here; their code is called
once('dlls/win32u/input.c', """    if (nt->Signature != IMAGE_NT_SIGNATURE || nt->FileHeader.Machine != IMAGE_FILE_MACHINE_AMD64 ||
""", """#ifdef __aarch64__
#define LAYOUT_FILE_MACHINE IMAGE_FILE_MACHINE_ARM64
#else
#define LAYOUT_FILE_MACHINE IMAGE_FILE_MACHINE_AMD64
#endif
    if (nt->Signature != IMAGE_NT_SIGNATURE || nt->FileHeader.Machine != LAYOUT_FILE_MACHINE ||
""")
once('dlls/win32u/input.c', """    if (!descriptor || mprotect( image, len, PROT_READ | PROT_EXEC )) goto fail;
""", """    __builtin___clear_cache( (char *)image, (char *)image + len );
    if (!descriptor || mprotect( image, len, PROT_READ | PROT_EXEC )) goto fail;
""")
# Chrome's video decoding is in ARM64 Chrome alone
once('configure.ac', "enable_conhost=${enable_conhost:-$HOST_ARCH}\n", "enable_conhost=${enable_conhost:-$HOST_ARCH}\nenable_arcticvideo=${enable_arcticvideo:-$HOST_ARCH}\n")
# AltGr is Ctrl+Alt for the layouts that have it, as win32k makes it
once('dlls/winsrv/rit.c', "static void send_mouse( DWORD flags, LONG x, LONG y, DWORD data )\n", """static BOOL layout_has_altgr( HKL layout )
{
    static HKL last;
    static BOOL ret;
    BYTE state[256] = { 0 };
    WCHAR str[4];

    if (layout == last) return ret;
    last = layout;
    ret = FALSE;
    state[VK_CONTROL] = state[VK_LCONTROL] = state[VK_MENU] = state[VK_RMENU] = 0x80;
    for (UINT vkey = '0'; vkey <= VK_OEM_102 && !ret; vkey++)
        if (ToUnicodeEx( vkey, 0, state, str, ARRAY_SIZE(str), 4 /* the state stays */, layout ) > 0) ret = TRUE;
    return ret;
}

static void send_altgr_control( BOOL pressed )
{
    static BOOL sent;

    if (pressed ? sent || !layout_has_altgr( GetKeyboardLayout( 0 ) ) : !sent) return;
    sent = pressed;
    send_key( 29 /* KEY_LEFTCTRL */, pressed );
}

static void send_mouse( DWORD flags, LONG x, LONG y, DWORD data )
""")
once('dlls/winsrv/rit.c', "                send_key( event->code, event->value );\n                if (language_chord(", "                if (event->code == 100 /* KEY_RIGHTALT */) send_altgr_control( event->value != 0 );\n                send_key( event->code, event->value );\n                if (language_chord(")
# an icon's handle means the same in every process here (cursoricon.c), so the taskbar may ask another program's window for its icon
p = 'dlls/win32u/message.c'; s = open(p, encoding='utf-8', errors='surrogateescape').read(); icons = '''    /* these contain HICON */
    case WM_GETICON:
    case WM_SETICON:
    case WM_QUERYDRAGICON:
    case WM_QUERYPARKICON:
'''
if icons in s: open(p, 'w', encoding='utf-8', errors='surrogateescape').write(s.replace(icons, '')); print('  ', p)
once('dlls/win32u/class.c', "    if (offset == GCLP_HICONSM && !ret && (class = get_class_ptr( hwnd, FALSE )))", "    if (offset == GCLP_HICONSM && !ret && (class = get_class_ptr( hwnd, FALSE )) && class != OBJ_OTHER_PROCESS)")
# Windows' dark mode leaves the system colours light, and browsers paint the fields of pages with them: the dark ones gave
# white letters on white
once('dlls/win32u/sysparams.c', """COLORREF get_sys_color( int index )
{
    COLORREF ret = 0;

""", """/* a browser on Chromium's or Firefox' engine */
static BOOL wants_light_colors(void)
{
    static const char names[][12] = { "chrome.exe", "chromium.exe", "msedge.exe", "brave.exe", "opera.exe", "vivaldi.exe", "firefox.exe" };
    static int ret = -1;
    const WCHAR *app, *p;

    if (ret != -1) return ret;
    if (!(app = NtCurrentTeb()->Peb->ProcessParameters->ImagePathName.Buffer)) return FALSE;
    if ((p = wcsrchr( app, '\\\\' ))) app = p + 1;
    for (unsigned int i = 0; i < ARRAY_SIZE(names); i++)
    {
        WCHAR nameW[12];
        asciiz_to_unicode( nameW, names[i] );
        if (!wcsicmp( app, nameW )) return ret = TRUE;
    }
    return ret = FALSE;
}

COLORREF get_sys_color( int index )
{
    static const COLORREF light[] =  /* Windows 10 and 11, in the order of COLOR_* */
    {
        RGB(200,200,200), RGB(0,0,0), RGB(153,180,209), RGB(191,205,219), RGB(240,240,240), RGB(255,255,255), RGB(100,100,100), RGB(0,0,0),
        RGB(0,0,0), RGB(0,0,0), RGB(180,180,180), RGB(244,247,252), RGB(171,171,171), RGB(0,120,215), RGB(255,255,255), RGB(240,240,240),
        RGB(160,160,160), RGB(109,109,109), RGB(0,0,0), RGB(0,0,0), RGB(255,255,255), RGB(105,105,105), RGB(227,227,227), RGB(0,0,0),
        RGB(255,255,225), RGB(0,0,0), RGB(0,102,204), RGB(185,209,234), RGB(215,228,242), RGB(0,120,215), RGB(240,240,240),
    };
    COLORREF ret = 0;

    if (index >= 0 && index < ARRAY_SIZE( light ) && wants_light_colors()) return light[index];
""")
# x64 programs (ARM64EC): the system call Arctic has added, and no .NET shim, whose jumps know no ARM64EC
once('dlls/win32u/main.c', """ALL_SYSCALL_STUBS

#else /*  __arm64ec__ */""", """ALL_SYSCALL_STUBS

BOOL SYSCALL_API NtUserRegisterShellHookWindow( HWND hwnd, BOOL register_window )
{
    SYSCALL_FUNC( NtUserRegisterShellHookWindow );
}

#else /*  __arm64ec__ */""")
once('configure.ac', "enable_arcticvideo=${enable_arcticvideo:-$HOST_ARCH}\n", "enable_arcticvideo=${enable_arcticvideo:-$HOST_ARCH}\nenable_mscoree=${enable_mscoree:-$HOST_ARCH,i386,x86_64}\n")
p = 'dlls/ntdll/unix/loader.c'; t = open(p, encoding='utf-8', errors='surrogateescape').read(); was = "        !pe_mapping->image.wine_builtin) loadorder = LO_BUILTIN;\n\n"
if was in t:  # an earlier form of the next one
    i = t.index("    if (is_arm64ec() && search_machine == IMAGE_FILE_MACHINE_ARM64 && !pe_mapping"); open(p, 'w', encoding='utf-8', errors='surrogateescape').write(t[:i] + t[t.index(was) + len(was):])
# the shell's own DLLs are ARM64 alone: an x64 program gets Wine's, which are both
once('dlls/ntdll/unix/loader.c', """    if (current_machine == IMAGE_FILE_MACHINE_ARM64 && search_machine == IMAGE_FILE_MACHINE_AMD64)
""", """    if (is_arm64ec() && search_machine == IMAGE_FILE_MACHINE_ARM64 && !pe_mapping->image.is_hybrid &&
        !pe_mapping->image.wine_builtin)
    {
        static const WCHAR comctl32W[] = {'\\\\','c','o','m','c','t','l','3','2','.','d','l','l'}, sxsW[] = {'w','i','n','s','x','s'};
        const UNICODE_STRING *name = &pe_mapping->nt_name;
        ANSI_STRING v6 = { sizeof("comctl32_v6.dll") - 1, sizeof("comctl32_v6.dll"), (char *)"comctl32_v6.dll" };

        /* \\??\\C:\\windows\\winsxs\\...\\comctl32.dll: the common controls of version 6 */
        if (name->Length > 15 * sizeof(WCHAR) + sizeof(sxsW) + sizeof(comctl32W) && !wcsnicmp( name->Buffer + 15, sxsW, ARRAY_SIZE(sxsW) ) &&
            !wcsnicmp( name->Buffer + (name->Length - sizeof(comctl32W)) / sizeof(WCHAR), comctl32W, ARRAY_SIZE(comctl32W) ))
            return find_builtin_dll( &pe_mapping->nt_name, &v6, module, size, info,
                                     limit_low, limit_high, search_machine, machine, FALSE, offset );
        loadorder = LO_BUILTIN;
    }

    if (current_machine == IMAGE_FILE_MACHINE_ARM64 && search_machine == IMAGE_FILE_MACHINE_AMD64)
""")
once('dlls/ntdll/loader.c', "        if (!is_valid_binary( handle, image_info ))\n", """        if (!is_valid_binary( handle, image_info )
#ifdef __arm64ec__
            /* ARM64 alone, of the shell: the Unix side maps Wine's own, which is both (load_builtin) */
            && !(image_info->Machine == IMAGE_FILE_MACHINE_ARM64 && nt_name->Length > 15 * sizeof(WCHAR) &&
                 (!wcsnicmp( nt_name->Buffer, L"\\\\??\\\\C:\\\\windows\\\\system32\\\\", 24 ) ||
                  !wcsnicmp( nt_name->Buffer, L"\\\\??\\\\C:\\\\windows\\\\winsxs\\\\", 22 )))
#endif
            )
""")
# the browser inside Steam: on the phone's GPU through Vulkan, as Chrome is here (there is no Direct3D for it)
once('dlls/kernelbase/process.c', """    static const WCHAR flag[] = L" --in-process-gpu";
""", """    WCHAR flag[1024] = L" --in-process-gpu --use-angle=vulkan --ignore-gpu-blocklist --enable-gpu-rasterization";
""")
once('dlls/kernelbase/process.c', """    len = lstrlenW( cmd_line ) + ARRAY_SIZE(flag);
""", """    GetEnvironmentVariableW( L"ARCTIC_CEF_FLAGS", flag, ARRAY_SIZE(flag) );  /* for tests; begins with a space */
    len = lstrlenW( cmd_line ) + lstrlenW( flag ) + 1;
""")
# C: is on Android's shared storage, which is mounted noexec: a program whose sections could be mapped from its own file
# (page aligned in it, as Bun's and Go's) goes through the copy in NT_IMAGE_CACHE as well
once('dlls/ntdll/unix/virtual.c', "static int open_image_cache( int fd, const struct stat *st,", """static BOOL is_noexec_file( int fd )
{
#ifdef ST_NOEXEC
    struct statvfs vfs;
    return !fstatvfs( fd, &vfs ) && (vfs.f_flag & ST_NOEXEC);
#else
    return FALSE;
#endif
}

static int open_image_cache( int fd, const struct stat *st,""")
once('dlls/ntdll/unix/virtual.c', "        if (removable || ((sec[i].PointerToRawData & ~0x1ff) & page_mask) || (sec[i].VirtualAddress & page_mask))", """        if (removable || ((sec[i].PointerToRawData & ~0x1ff) & page_mask) || (sec[i].VirtualAddress & page_mask) ||
            ((sec[i].Characteristics & IMAGE_SCN_MEM_EXECUTE) && is_noexec_file( fd )))""")
once('dlls/ntdll/unix/virtual.c', "#include <sys/types.h>\n", "#include <sys/types.h>\n#include <sys/statvfs.h>\n")
# what Android hides from applications (the load of the whole phone, its battery, its network) comes through the host application: wine/arctic_phone.h
F = 'dlls/ntdll/unix/system.c'
once(F, '#include "unix_private.h"\n#include "wine/debug.h"\n', '#include "unix_private.h"\n#include "wine/debug.h"\n#include "wine/arctic_phone.h"\n')
once(F, '    if (!(f = fopen( "/proc/stat", "r" ))) return;\n', '    if (!(f = arctic_phone_file( "stat" ))) return;\n')
once(F, 'FILE *cpuinfo = fopen("/proc/stat", "r");', 'FILE *cpuinfo = arctic_phone_file( "stat" );')
once(F, """static const char * get_sys_str(const char *dirname, const char *basename, char *s)
{
    char path[64];""", """static const char * get_sys_str(const char *dirname, const char *basename, char *s)
{
    char path[256];""")
once(F, """    DIR *d = opendir("/sys/class/power_supply");
    struct dirent *de;
    char s[16], path[64];""", """    DIR *d = opendir( arctic_phone_power() );
    struct dirent *de;
    char s[16], path[192];""")
once(F, 'if (snprintf(path, sizeof(path), "/sys/class/power_supply/%s", de->d_name) >= sizeof(path)) continue;',
        'if (snprintf(path, sizeof(path), "%s/%s", arctic_phone_power(), de->d_name) >= sizeof(path)) continue;')
F = 'dlls/powrprof/unix.c'
once(F, '#include "unixlib.h"\n#include "wine/debug.h"\n', '#include "unixlib.h"\n#include "wine/debug.h"\n#include "wine/arctic_phone.h"\n')
once(F, '    if ((d = opendir( POWER_SUPPLY )))\n', '    if ((d = opendir( arctic_phone_power() )))\n')
once(F, 'snprintf( dir, sizeof(dir), POWER_SUPPLY "/%s", de->d_name );', 'snprintf( dir, sizeof(dir), "%s/%s", arctic_phone_power(), de->d_name );')
once(F, "static NTSTATUS gpu_list( void *args )\n{", """/* the phone's graphics chip: its busy time as Android counts it, the memory of the phone as its own */
static NTSTATUS phone_gpu( struct arctic_gpu_list *list )
{
    static long long last_busy, last_time;
    static UINT32 percent;
    struct arctic_gpu *gpu = &list->gpus[0];
    char *text = arctic_phone_text( "gpu" ), value[128];
    long long busy, time, memory;

    memset( list, 0, sizeof(*list) );
    if (!text) return STATUS_SUCCESS;
    list->count = 1;
    to_wide( gpu->name, ARRAY_SIZE(gpu->name), arctic_phone_value( text, "name", value, sizeof(value) ) ? value : "GPU" );
    if (arctic_phone_value( text, "driver", value, sizeof(value) )) to_wide( gpu->driver, ARRAY_SIZE(gpu->driver), value );
    gpu->vendor = ARCTIC_GPU_OTHER;
    gpu->integrated = gpu->active = gpu->display = TRUE;
    gpu->power_mw = gpu->temperature_mc = gpu->busy_percent = gpu->memory_used_mb = ARCTIC_UNKNOWN;
    /* half of the memory, as Windows lets a chip without its own use */
    gpu->memory_total_mb = ((long long)sysconf( _SC_PHYS_PAGES ) * sysconf( _SC_PAGESIZE )) >> 21;
    if ((memory = arctic_phone_number( text, "memory", -1 )) >= 0) gpu->memory_used_mb = clamp_u32( memory >> 20 );
    busy = arctic_phone_number( text, "busy", -1 );
    time = arctic_phone_number( text, "time", -1 );
    if (busy >= 0 && time > 0)
    {
        if (last_time && time > last_time) percent = min( 100, max( 0, busy - last_busy ) * 100 / (time - last_time) );
        last_busy = busy;
        last_time = time;
        gpu->busy_percent = percent;
    }
    free( text );
    return STATUS_SUCCESS;
}

static NTSTATUS gpu_list( void *args )
{
    if (getenv( "ARCTIC_HOST_SOCKET" )) return phone_gpu( ((struct gpu_list_params *)args)->list );
    return pc_gpu_list( args );
}

static NTSTATUS pc_gpu_list( void *args )
{""")
once(F, "/* the phone's graphics chip: its busy time", "static NTSTATUS pc_gpu_list( void *args );\n\n/* the phone's graphics chip: its busy time")
# the disk under C: and D:, whose files come through FUSE: the one that has done the most, the phone's own storage
F = 'dlls/mountmgr.sys/arctic.c'
once(F, '#include "unixlib.h"\n#include "wine/debug.h"\n', '#include "unixlib.h"\n#include "wine/debug.h"\n#include "wine/arctic_phone.h"\n')
once(F, "NTSTATUS arctic_disk_info( void *args )\n{", """static NTSTATUS phone_disk_info( struct arctic_disk_info *info )
{
    unsigned long long rd, rd_sectors, rd_ms, wr, wr_sectors, wr_ms, busy, most = 0;
    char line[512], name[32], *text;
    struct timespec ts;
    unsigned int queue;
    FILE *f;

    if (!(f = arctic_phone_file( "diskstats" ))) return STATUS_NOT_FOUND;
    while (fgets( line, sizeof(line), f ))
    {
        if (sscanf( line, "%*u %*u %31s %llu %*u %llu %llu %llu %*u %llu %llu %u %llu", name, &rd, &rd_sectors, &rd_ms,
                    &wr, &wr_sectors, &wr_ms, &queue, &busy ) != 9) continue;
        /* whole disks: sda, mmcblk0, nvme0n1 */
        if (strncmp( name, "sd", 2 ) && strncmp( name, "mmcblk", 6 ) && strncmp( name, "nvme", 4 )) continue;
        if (name[0] == 's' ? strpbrk( name, "0123456789" ) != NULL : strchr( name + 2, 'p' ) || strstr( name, "boot" )) continue;
        if (rd_sectors + wr_sectors <= most) continue;
        most = rd_sectors + wr_sectors;
        strcpy( info->disk, name );
        info->read_count = rd;
        info->write_count = wr;
        info->read_bytes = rd_sectors * 512;
        info->write_bytes = wr_sectors * 512;
        info->read_ms = rd_ms;
        info->write_ms = wr_ms;
        info->busy_ms = busy;
        info->queue = queue;
    }
    fclose( f );
    if (!most) return STATUS_NOT_FOUND;
    if ((text = arctic_phone_text( "storage" )))
    {
        info->size = arctic_phone_number( text, "size", 0 );
        arctic_phone_value( text, "model", info->model, sizeof(info->model) );
        free( text );
    }
    clock_gettime( CLOCK_MONOTONIC, &ts );
    info->now_ms = (ULONGLONG)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
    return STATUS_SUCCESS;
}

NTSTATUS arctic_disk_info( void *args )
{""")
once(F, "    if (!disk_of_path( params->unix_mount, info->disk, sizeof(info->disk) )) return STATUS_NOT_FOUND;\n",
        "    if (!disk_of_path( params->unix_mount, info->disk, sizeof(info->disk) )) return phone_disk_info( info );\n")
# ... and both letters are the same file system: its size counts once
once('programs/taskmgr/data.c', "if (GetDiskFreeSpaceExW( root, &avail, &total, &freeb )) d->formatted += total.QuadPart;",
     "if (GetDiskFreeSpaceExW( root, &avail, &total, &freeb ) && total.QuadPart != d->formatted) d->formatted += total.QuadPart;")
once('programs/taskmgr/data.c', "if (row->Type != IF_TYPE_ETHERNET_CSMACD && row->Type != IF_TYPE_IEEE80211) continue;",
     "if (row->Type != IF_TYPE_ETHERNET_CSMACD && row->Type != IF_TYPE_IEEE80211 && row->Type != IF_TYPE_WWANPP) continue;")
# the adapters: Wi-Fi is Wi-Fi, the mobile network is there while the phone uses it
F = 'dlls/nsiproxy.sys/ndis.c'
once(F, '#include "unix_private.h"\n', '#include "unix_private.h"\n#include "wine/arctic_phone.h"\n')
once(F, """    if (strstr(name, "wlan") || strstr(name, "en") || strstr(name, "eth") || strstr(name, "dummy"))
        entry->if_type = MIB_IF_TYPE_ETHERNET;
    else if (strstr(name, "lo"))
        entry->if_type = MIB_IF_TYPE_LOOPBACK;
    else if (strstr(name, "rmnet"))
        entry->if_type = MIB_IF_TYPE_PPP;
""", """    memset( &entry->if_phys_addr, 0, sizeof(entry->if_phys_addr) );
    entry->if_type = MIB_IF_TYPE_OTHER;
    if (!strncmp( name, "wlan", 4 )) entry->if_type = IF_TYPE_IEEE80211;
    else if (!strncmp( name, "eth", 3 ) || !strncmp( name, "en", 2 )) entry->if_type = MIB_IF_TYPE_ETHERNET;
    else if (!strcmp( name, "lo" )) entry->if_type = MIB_IF_TYPE_LOOPBACK;
    else if (strstr( name, "rmnet" ) || !strncmp( name, "ccmni", 5 )) entry->if_type = IF_TYPE_WWANPP;
""")
once(F, """    } else data->oper_status = IfOperStatusUnknown;
""", """    } else data->oper_status = IfOperStatusUnknown;
    if (entry->if_type == IF_TYPE_WWANPP && data->oper_status == IfOperStatusUp)
    {
        /* up for the calls as well: the network of programs is another matter */
        char *text = arctic_phone_text( "network" ), kind[16] = "";
        arctic_phone_value( text, "kind", kind, sizeof(kind) );
        if (strcmp( kind, "cellular" )) data->oper_status = IfOperStatusDormant;
        free( text );
    }
""")
once(F, 'if ((fp = fopen( "/proc/net/dev", "r" )))', 'if ((fp = arctic_phone_file( "netdev" )))')
# the phone looks after its battery, its screen and its sleep itself: Windows only warns. At 5 % the plan shuts the PC down
once('programs/winlogon/power.c', "static void read_effective( BOOL ac )\n{", "static void read_plan( BOOL ac )\n{")
once('programs/winlogon/power.c', """    LocalFree( scheme );
}

/**********************************************************************
 *          The hardware
 */
""", """    LocalFree( scheme );
}

static void read_effective( BOOL ac )
{
    read_plan( ac );
    eff.video_idle = eff.video_dim = eff.standby = eff.hibernate = eff.es_level = 0;
    eff.crit_action = eff.low_action = ACTION_NOTHING;
    eff.brightness = ARCTIC_UNKNOWN;
}

/**********************************************************************
 *          The hardware
 */
""")
once('dlls/batmeter/power.c', "        view->slider = IsEqualGUID( scheme, &scheme_balanced );\n", "        view->slider = FALSE;  /* the phone has modes of its own */\n")
# the network icon: the mobile network too; the flyout shows, the phone decides (no switches, nothing to connect to)
F = 'dlls/pnidui/tray.c'
once('dlls/pnidui/pnidui.h', "    BOOL wifi_connected, wifi_connecting;\n", "    BOOL cellular;\n    BOOL wifi_connected, wifi_connecting;\n")
once('dlls/pnidui/pnidui.h', "#define IDS_BT_DEVICES           138\n", "#define IDS_BT_DEVICES           138\n#define IDS_CELLULAR             139\n")
once('dlls/pnidui/pnidui.rc', '    IDS_OPEN_NETWORK_CENTER   "Open Network and Sharing Center"\n', '    IDS_OPEN_NETWORK_CENTER   "Open Network and Sharing Center"\n    IDS_CELLULAR              "Cellular"\n')
s = open('dlls/pnidui/pnidui.rc', encoding='utf-8').read()
if 'Мобільна мережа' not in s:
    i = s.index('    IDS_OPEN_NETWORK_CENTER   "Відкрити'); open('dlls/pnidui/pnidui.rc', 'w', encoding='utf-8').write(s[:i] + '    IDS_CELLULAR              "Мобільна мережа"\n' + s[i:]); print('   dlls/pnidui/pnidui.rc')
once(F, "        if (a->IfType != IF_TYPE_ETHERNET_CSMACD) continue;\n", "        if (a->IfType == IF_TYPE_WWANPP && a->OperStatus == IfOperStatusUp) state->cellular = TRUE;\n        if (a->IfType != IF_TYPE_ETHERNET_CSMACD) continue;\n")
# an error other than a short buffer (no network yet, as the session starts) left the list unread but used: Explorer fell with it, and the taskbar
once(F, "    IP_ADAPTER_ADDRESSES *addresses, *a;\n    ULONG size = 16384;", "    IP_ADAPTER_ADDRESSES *addresses, *a;\n    ULONG size = 16384, error;")
once(F, "    if (GetAdaptersAddresses( AF_INET, GAA_FLAG_INCLUDE_GATEWAYS | GAA_FLAG_SKIP_DNS_SERVER, NULL,\n                              addresses, &size ) == ERROR_BUFFER_OVERFLOW)",
     "    if ((error = GetAdaptersAddresses( AF_UNSPEC, GAA_FLAG_INCLUDE_GATEWAYS | GAA_FLAG_SKIP_DNS_SERVER, NULL,\n                              addresses, &size )) == ERROR_BUFFER_OVERFLOW)")
once(F, "        if (GetAdaptersAddresses( AF_INET, GAA_FLAG_INCLUDE_GATEWAYS | GAA_FLAG_SKIP_DNS_SERVER, NULL,\n                                  addresses, &size ))\n            size = 0;",
     "        error = GetAdaptersAddresses( AF_UNSPEC, GAA_FLAG_INCLUDE_GATEWAYS | GAA_FLAG_SKIP_DNS_SERVER, NULL,\n                                      addresses, &size );")
once(F, "    for (a = size ? addresses : NULL;", "    for (a = error ? NULL : addresses;")
once(F, "enum icon_kind { ICON_WIRELESS, ICON_WIRED, ICON_NONE };", """/* the mobile network: four bars in the taskbar's ink */
static void paint_cellular( struct canvas *c )
{
    struct rgba ink = color( taskbar_light() ? 0x000000 : 0xffffff, 1 );

    for (int i = 0; i < 4; i++) paint_rect( c, 1.5f + i * 3.5f, 11 - i * 3, 4 + i * 3.5f, 14, 0.6f, ink, ink );
}

enum icon_kind { ICON_WIRELESS, ICON_WIRED, ICON_NONE, ICON_CELLULAR };""")
once(F, "    if (kind == ICON_WIRELESS) paint_wifi( &canvas, bars );\n", "    if (kind == ICON_WIRELESS) paint_wifi( &canvas, bars );\n    else if (kind == ICON_CELLULAR) paint_cellular( &canvas );\n")
once(F, "    else if (state.networks_available)\n    {\n        key = 300;", """    else if (state.cellular)
    {
        key = 500;
        swprintf( data.szTip, ARRAY_SIZE(data.szTip), L"%s\\n%s", load_string( IDS_CELLULAR ),
                  load_string( IDS_INTERNET_ACCESS ) );
    }
    else if (state.networks_available)
    {
        key = 300;""")
once(F, "                     key == 200 ? load_icon( IDI_NETWORK_OK ) :\n", "                     key == 200 ? load_icon( IDI_NETWORK_OK ) :\n                     key == 500 ? make_icon( ICON_CELLULAR, 0, FALSE, FALSE ) :\n")
F = 'dlls/pnidui/flyout.c'
once(F, "    return entry->kind == ENTRY_WIRELESS || entry->kind == ENTRY_BLUETOOTH;\n", "    return FALSE;  /* Android: the phone connects */\n")
once(F, "    if (state.wired_present && (entry = add_entry( ENTRY_WIRED, load_string( IDS_NETWORK ) )))\n", """    if (state.cellular && (entry = add_entry( ENTRY_WIRED, load_string( IDS_CELLULAR ) )))
    {
        entry->connected = TRUE;
        lstrcpyW( entry->detail, load_string( IDS_CONNECTED ) );
        lstrcpyW( entry->detail_selected, entry->detail );
    }
    if (state.wired_present && (entry = add_entry( ENTRY_WIRED, load_string( IDS_NETWORK ) )))
""")
once(F, "static int flyout_height(void)\n{\n", "static int flyout_height(void)\n{\n    return list_height() + px( 8 );  /* Android: no link, no quick actions */\n")
once(F, "static RECT tile_rect( int tile )\n{\n    RECT rect;\n    int left = px( 4 ) + tile * px( 85 + 4 );\n\n", """static RECT tile_rect( int tile )
{
    RECT rect;
    int left = px( 4 ) + tile * px( 85 + 4 );

    if (1)  /* Android: they are the phone's */
    {
        SetRectEmpty( &rect );
        return rect;
    }
""")
once(F, "        paint_tiles( mem );\n        GdiFlush();", "        if (0) paint_tiles( mem );\n        GdiFlush();")
# the processor of a phone has no name in the registry, and no clock but the kernel's timer: the chip's, and its fastest core's
F = 'programs/taskmgr/data.c'
once(F, "    sysinfo.cpu_mhz_base = mhz;\n", """    if (!sysinfo.cpu_name[0]) GetEnvironmentVariableW( L"ARCTIC_SOC", sysinfo.cpu_name, ARRAY_SIZE(sysinfo.cpu_name) );
    sysinfo.cpu_mhz_base = mhz < 200 ? 0 : mhz;
""")
once(F, "        if (!sysinfo.cpu_mhz_base) sysinfo.cpu_mhz_base = ppi[0].MaxMhz;\n", """        if (!sysinfo.cpu_mhz_base)
            for (UINT i = 0; i < cpu_count; i++) sysinfo.cpu_mhz_base = max( sysinfo.cpu_mhz_base, ppi[i].MaxMhz );
""")
# the volume mixer in the dark mode: its texts were black on dark, and the frames of the theme white
F = 'programs/sndvol/main.c'
s = open(F, encoding='utf-8').read(); was = '''        SetBkColor( (HDC)wp, GetSysColor( COLOR_WINDOW ) );
        return (INT_PTR)GetSysColorBrush( COLOR_WINDOW );'''
if was in s:
    open(F, 'w', encoding='utf-8').write(s.replace(was, '''        SetTextColor( (HDC)wp, GetSysColor( COLOR_WINDOWTEXT ) );
        SetBkColor( (HDC)wp, GetSysColor( COLOR_WINDOW ) );
        return (INT_PTR)(GetSysColorBrush( COLOR_WINDOW ));''')); print('  ', F)
once(F, "static INT_PTR CALLBACK mixer_proc( HWND dlg, UINT msg, WPARAM wp, LPARAM lp )\n{", """/* a group's frame in the system's colours, not the theme's */
static BOOL CALLBACK plain_group( HWND hwnd, LPARAM lp )
{
    WCHAR class[16];

    if (GetClassNameW( hwnd, class, ARRAY_SIZE(class) ) && !wcsicmp( class, L"Button" ) &&
        (GetWindowLongW( hwnd, GWL_STYLE ) & BS_TYPEMASK) == BS_GROUPBOX)
    {
        SetWindowTheme( hwnd, L"", L"" );
        /* what is inside the frame is the dialog's to paint, which clips its children */
        SetWindowLongW( hwnd, GWL_EXSTYLE, GetWindowLongW( hwnd, GWL_EXSTYLE ) | WS_EX_TRANSPARENT );
    }
    return TRUE;
}

static INT_PTR CALLBACK mixer_proc( HWND dlg, UINT msg, WPARAM wp, LPARAM lp )
{""")
once(F, "        prepare_slider( GetDlgItem( dlg, IDC_SLIDER ) );\n        open_shared();\n", "        EnumChildWindows( dlg, plain_group, 0 );\n        prepare_slider( GetDlgItem( dlg, IDC_SLIDER ) );\n        open_shared();\n")
once(F, '#include "commctrl.h"\n', '#include "commctrl.h"\n#include "uxtheme.h"\n')
once('programs/sndvol/Makefile.in', 'IMPORTS   = uuid ole32', 'IMPORTS   = uxtheme uuid ole32')
# the pages the flyouts and the menus of the battery and of the network lead to are the Control Panel's, which is not here: no way there.
# Battery saver is the phone's
F = 'dlls/batmeter/flyout.c'
once(F, "#define FOOTER11       px(48)", "#define FOOTER11       0")
once(F, "    /* the footer: darker, the way to the battery's settings */\n", "    if (!FOOTER11) return;\n    /* the footer: darker, the way to the battery's settings */\n")
once(F, "    return !view.slider && !view.status.ac_online;\n", "    return FALSE;  /* Android */\n")
once('dlls/batmeter/tray.c', "static void show_menu( HWND hwnd )\n{\n    HMENU menu = CreatePopupMenu();\n    POINT pt;\n\n", "static void show_menu( HWND hwnd )\n{\n    HMENU menu;\n    POINT pt;\n\n    if (1) return;  /* Android */\n    menu = CreatePopupMenu();\n")
once('dlls/batmeter/power.c', 'void open_battery_panel(void)\n{\n', 'void open_battery_panel(void)\n{\n    if (1) return;  /* Android */\n')
F = 'dlls/pnidui/flyout.c'
once(F, "    SetRect( &rect, px( 12 ), link_top(), FLYOUT_WIDTH - px( 12 ), link_top() + link_height() );\n    return rect;", "    SetRectEmpty( &rect );  /* Android */\n    return rect;")
once(F, "        paint_link( mem );\n", "        if (0) paint_link( mem );\n")
once('dlls/pnidui/tray.c', "        else if (lp == WM_RBUTTONUP)\n", "        else if (0 /* Android */ && lp == WM_RBUTTONUP)\n")
# the browser pinned in Start and on the taskbar: Chrome, or the Chromium of the public release
once('dlls/startui/items.c', "    WCHAR chrome[MAX_PATH], wordpad[MAX_PATH],", "    WCHAR chrome[MAX_PATH], chromium[MAX_PATH], wordpad[MAX_PATH],")
once('dlls/startui/items.c', 'common_program( chrome, L"Google Chrome" ),', 'common_program( chrome, L"Google Chrome" ), common_program( chromium, L"Chromium" ),')
once('dlls/startui/items.c', 'keys[7] = L"builtin:cmd.exe";', 'keys[8] = L"builtin:cmd.exe";')
once('dlls/startui/pins.c', '    default_from_start( folder, L"Google Chrome", links, count );\n', '    default_from_start( folder, L"Google Chrome", links, count );\n    default_from_start( folder, L"Chromium", links, count );\n')
# the volume keys are the phone's and never come here: without the hook on the keyboard, which every key would go through for nothing
once('dlls/sndvolsso/tray.c', """    RegisterHotKey( tray_hwnd, HOTKEY_MUTE, 0, VK_VOLUME_MUTE );
    RegisterHotKey( tray_hwnd, HOTKEY_DOWN, 0, VK_VOLUME_DOWN );
    RegisterHotKey( tray_hwnd, HOTKEY_UP, 0, VK_VOLUME_UP );
    hook = SetWindowsHookExW( WH_KEYBOARD_LL, keyboard_proc, sndvolsso_instance, 0 );
""", """    hook = NULL;
""")
# the icons look less often than on a PC: each look wakes the phone's processor, and a change of the mains comes as a message anyway
once('dlls/batmeter/tray.c', "SetTimer( tray_hwnd, TIMER_REFRESH, 2000, NULL );", "SetTimer( tray_hwnd, TIMER_REFRESH, 10000, NULL );")
once('dlls/pnidui/tray.c', "SetTimer( tray_hwnd, TIMER_REFRESH, 3000, NULL );", "SetTimer( tray_hwnd, TIMER_REFRESH, 10000, NULL );")
once('dlls/sndvolsso/tray.c', "SetTimer( tray_hwnd, TIMER_REFRESH, 1000, NULL );", "SetTimer( tray_hwnd, TIMER_REFRESH, 3000, NULL );")
