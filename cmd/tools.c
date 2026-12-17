/* Commands of Windows that Wine has not, or has only in part: one small program under many names
 * (tree.exe, findstr.exe, tracert.exe...), built natively by build.sh. Search is in findstr.c. */
#include "tools.h"
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <icmpapi.h>
#include <windns.h>

int argc;
WCHAR **argv;

void out( const WCHAR *format, ... )
{
    static WCHAR text[70000];
    static char bytes[210000];
    HANDLE handle = GetStdHandle( STD_OUTPUT_HANDLE );
    DWORD written, mode;
    va_list args;
    int len;

    va_start( args, format );
    len = _vsnwprintf( text, ARRAYSIZE(text) - 1, format, args );
    va_end( args );
    if (len < 0) len = ARRAYSIZE(text) - 1;
    if (GetConsoleMode( handle, &mode )) WriteConsoleW( handle, text, len, &written, NULL );
    else WriteFile( handle, bytes, WideCharToMultiByte( GetConsoleOutputCP(), 0, text, len, bytes, sizeof(bytes), NULL, NULL ),
                    &written, NULL );
}

static int fail( const WCHAR *what )
{
    out( L"ERROR: %ls\r\n", what );
    return 1;
}

static int fail_code( DWORD code )
{
    WCHAR text[512] = L"";

    FormatMessageW( FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, NULL, code, 0, text, 512, NULL );
    out( L"ERROR: %ls", text[0] ? text : L"?\r\n" );
    return 1;
}

/* "/name" or "-name", with what follows ':' in *value */
BOOL option( const WCHAR *arg, const WCHAR *name, const WCHAR **value )
{
    size_t len = wcslen( name );

    if ((*arg != '/' && *arg != '-') || _wcsnicmp( arg + 1, name, len )) return FALSE;
    if (arg[len + 1] && arg[len + 1] != ':') return FALSE;
    if (value) *value = arg[len + 1] ? arg + len + 2 : L"";
    return TRUE;
}

void join( WCHAR *path, const WCHAR *dir, const WCHAR *name )
{
    size_t len = wcslen( dir );

    swprintf( path, MAX_PATH, len && dir[len - 1] != '\\' && dir[len - 1] != ':' ? L"%ls\\%ls" : L"%ls%ls", dir, name );
}

BOOL wild( const WCHAR *mask, const WCHAR *name )
{
    if (!wcscmp( mask, L"*.*" )) return TRUE;
    for (; *mask; mask++)
    {
        if (*mask == '*')
        {
            do if (wild( mask + 1, name )) return TRUE; while (*name++);
            return FALSE;
        }
        if (!*name || (*mask != '?' && towlower( *mask ) != towlower( *name ))) return FALSE;
        name++;
    }
    return !*name;
}

BOOL dots( const WCHAR *name )
{
    return !wcscmp( name, L"." ) || !wcscmp( name, L".." );
}

char *read_handle( HANDLE in, DWORD *size )
{
    DWORD got, room = 65536;
    char *text = malloc( room );

    *size = 0;
    while (text && ReadFile( in, text + *size, room - *size - 1, &got, NULL ) && got)
        if ((*size += got) > room / 2) text = realloc( text, room *= 2 );
    if (text) text[*size] = 0;
    return text;
}

char *read_file( const WCHAR *path, DWORD *size )
{
    HANDLE file = CreateFileW( path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                               OPEN_EXISTING, 0, NULL );
    char *data;

    *size = 0;
    if (file == INVALID_HANDLE_VALUE) return NULL;
    data = read_handle( file, size );
    CloseHandle( file );
    return data;
}

/* tree [path] [/f] [/a] */
static void tree_dir( const WCHAR *dir, const WCHAR *prefix, BOOL files, BOOL ascii )
{
    const WCHAR *bar = ascii ? L"|" : L"\x2502";
    WCHAR path[MAX_PATH], next[1024];
    WIN32_FIND_DATAW *list = NULL, data;
    HANDLE find;
    int count = 0, dirs = 0;

    join( path, dir, L"*" );
    if ((find = FindFirstFileW( path, &data )) == INVALID_HANDLE_VALUE) return;
    do
    {
        if (dots( data.cFileName ) || (data.dwFileAttributes & FILE_ATTRIBUTE_HIDDEN)) continue;
        if (!(count % 64)) list = realloc( list, (count + 64) * sizeof(*list) );
        list[count++] = data;
        if (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) dirs++;
    } while (FindNextFileW( find, &data ));
    FindClose( find );

    for (int i = 0; files && i < count; i++)
        if (!(list[i].dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
            out( L"%ls%ls   %ls\r\n", prefix, dirs ? bar : L" ", list[i].cFileName );
    for (int i = 0; i < count; i++)
    {
        BOOL last;

        if (!(list[i].dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
        last = !--dirs;
        out( L"%ls%ls%ls\r\n", prefix, last ? ascii ? L"\\---" : L"\x2514\x2500\x2500\x2500" :
                                       ascii ? L"+---" : L"\x251c\x2500\x2500\x2500", list[i].cFileName );
        swprintf( next, ARRAYSIZE(next), L"%ls%ls   ", prefix, last ? L" " : bar );
        join( path, dir, list[i].cFileName );
        tree_dir( path, next, files, ascii );
    }
    free( list );
}

static int cmd_tree(void)
{
    const WCHAR *dir = L".";
    WCHAR full[MAX_PATH];
    BOOL files = FALSE, ascii = FALSE;

    for (int i = 1; i < argc; i++)
        if (option( argv[i], L"f", NULL )) files = TRUE;
        else if (option( argv[i], L"a", NULL )) ascii = TRUE;
        else dir = argv[i];
    GetFullPathNameW( dir, MAX_PATH, full, NULL );
    if (GetFileAttributesW( full ) == INVALID_FILE_ATTRIBUTES) return fail_code( GetLastError() );
    out( L"%ls\r\n", full );
    tree_dir( full, L"", files, ascii );
    return 0;
}

/* comp file1 file2 */
static int cmd_comp(void)
{
    const WCHAR *names[2] = { 0 };
    DWORD size[2], count = 0;
    char *data[2];

    for (int i = 1, n = 0; i < argc; i++) if (argv[i][0] != '/' && n < 2) names[n++] = argv[i];
    if (!names[1]) return fail( L"comp file1 file2" );
    for (int i = 0; i < 2; i++) if (!(data[i] = read_file( names[i], &size[i] ))) return fail_code( GetLastError() );
    out( L"Comparing %ls and %ls...\r\n", names[0], names[1] );
    if (size[0] != size[1]) return out( L"Files are different sizes.\r\n" ), 1;
    for (DWORD i = 0; i < size[0] && count < 10; i++)
    {
        if (data[0][i] == data[1][i]) continue;
        out( L"Compare error at OFFSET %X\r\nfile1 = %02X\r\nfile2 = %02X\r\n", i, (BYTE)data[0][i], (BYTE)data[1][i] );
        count++;
    }
    if (!count) out( L"Files compare OK\r\n" );
    return count != 0;
}

/* forfiles [/p dir] [/m mask] [/s] [/c command] [/d [+-]days] */
struct forfiles
{
    const WCHAR *mask, *command;
    BOOL sub, dated;
    int days, count;
};

static void forfiles_run( const struct forfiles *f, const WCHAR *dir, const WCHAR *path, const WCHAR *rel, const WIN32_FIND_DATAW *data )
{
    static const WCHAR *const names[] = { L"@relpath", L"@path", L"@file", L"@fname", L"@ext", L"@isdir", L"@fsize", L"@fdate", L"@ftime" };
    WCHAR line[8192], base[MAX_PATH], value[MAX_PATH + 4], *to = line, *dot;
    STARTUPINFOW si = { sizeof(si) };
    PROCESS_INFORMATION pi;
    SYSTEMTIME st;
    FILETIME local;

    wcscpy( base, data->cFileName );
    if ((dot = wcsrchr( base, '.' ))) *dot = 0;
    FileTimeToLocalFileTime( &data->ftLastWriteTime, &local );
    FileTimeToSystemTime( &local, &st );
    for (const WCHAR *c = f->command; *c && to < line + 7000;)
    {
        int k = 0;

        while (k < ARRAYSIZE(names) && _wcsnicmp( c, names[k], wcslen( names[k] ) )) k++;
        if (k == ARRAYSIZE(names))
        {
            *to++ = *c++;
            continue;
        }
        switch (k)
        {
        case 0: swprintf( value, ARRAYSIZE(value), L"\"%ls\"", rel ); break;
        case 1: swprintf( value, ARRAYSIZE(value), L"\"%ls\"", path ); break;
        case 2: swprintf( value, ARRAYSIZE(value), L"\"%ls\"", data->cFileName ); break;
        case 3: swprintf( value, ARRAYSIZE(value), L"\"%ls\"", base ); break;
        case 4: swprintf( value, ARRAYSIZE(value), L"\"%ls\"", dot ? dot + 1 : L"" ); break;
        case 5: wcscpy( value, data->dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY ? L"TRUE" : L"FALSE" ); break;
        case 6: swprintf( value, ARRAYSIZE(value), L"%llu", (ULONGLONG)data->nFileSizeHigh << 32 | data->nFileSizeLow ); break;
        case 7: GetDateFormatW( LOCALE_USER_DEFAULT, 0, &st, NULL, value, MAX_PATH ); break;
        case 8: GetTimeFormatW( LOCALE_USER_DEFAULT, 0, &st, NULL, value, MAX_PATH ); break;
        }
        wcscpy( to, value );
        to += wcslen( to );
        c += wcslen( names[k] );
    }
    *to = 0;
    if (!CreateProcessW( NULL, line, NULL, NULL, TRUE, 0, NULL, dir, &si, &pi )) return;
    WaitForSingleObject( pi.hProcess, INFINITE );
    CloseHandle( pi.hProcess );
    CloseHandle( pi.hThread );
}

static void forfiles_dir( struct forfiles *f, const WCHAR *dir, const WCHAR *rel )
{
    WCHAR path[MAX_PATH], child[MAX_PATH];
    ULARGE_INTEGER now, then;
    WIN32_FIND_DATAW data;
    FILETIME time;
    HANDLE find;

    GetSystemTimeAsFileTime( &time );
    now.LowPart = time.dwLowDateTime;
    now.HighPart = time.dwHighDateTime;
    join( path, dir, L"*" );
    if ((find = FindFirstFileW( path, &data )) == INVALID_HANDLE_VALUE) return;
    do
    {
        int age;

        if (dots( data.cFileName )) continue;
        join( path, dir, data.cFileName );
        join( child, rel, data.cFileName );
        then.LowPart = data.ftLastWriteTime.dwLowDateTime;
        then.HighPart = data.ftLastWriteTime.dwHighDateTime;
        age = (LONGLONG)(now.QuadPart - then.QuadPart) / 864000000000ll;
        if (wild( f->mask, data.cFileName ) && (!f->dated || (f->days < 0 ? age >= -f->days : age <= f->days)))
        {
            f->count++;
            forfiles_run( f, dir, path, child, &data );
        }
        if (f->sub && (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) forfiles_dir( f, path, child );
    } while (FindNextFileW( find, &data ));
    FindClose( find );
}

static int cmd_forfiles(void)
{
    struct forfiles f = { .mask = L"*", .command = L"cmd /c echo @file" };
    const WCHAR *dir = L".";
    WCHAR full[MAX_PATH];

    for (int i = 1; i < argc; i++)
    {
        if (option( argv[i], L"s", NULL )) f.sub = TRUE;
        else if (i + 1 == argc) break;
        else if (option( argv[i], L"p", NULL )) dir = argv[++i];
        else if (option( argv[i], L"m", NULL )) f.mask = argv[++i];
        else if (option( argv[i], L"c", NULL )) f.command = argv[++i];
        else if (option( argv[i], L"d", NULL ))
        {
            f.days = _wtoi( argv[++i] );
            f.dated = TRUE;
        }
    }
    GetFullPathNameW( dir, MAX_PATH, full, NULL );
    forfiles_dir( &f, full, L"." );
    return f.count ? 0 : fail( L"No files found with the specified search criteria." );
}

/* takeown /f file: everything on C: is the user's already */
static int cmd_takeown(void)
{
    for (int i = 1; i + 1 < argc; i++)
    {
        if (!option( argv[i], L"f", NULL )) continue;
        if (!wcspbrk( argv[i + 1], L"*?" ) && GetFileAttributesW( argv[i + 1] ) == INVALID_FILE_ATTRIBUTES)
            return fail_code( GetLastError() );
        out( L"\r\nSUCCESS: The file (or folder): \"%ls\" now owned by the current user.\r\n", argv[i + 1] );
        return 0;
    }
    out( L"TAKEOWN /F filename [/A] [/R [/D prompt]]\r\n" );
    return 0;
}

/* replace source dir [/a] [/u] [/r] */
static int cmd_replace(void)
{
    WCHAR dir[MAX_PATH], from[MAX_PATH], to[MAX_PATH], *slash;
    const WCHAR *source = NULL, *dest = L".";
    BOOL add = FALSE, update = FALSE, readonly = FALSE;
    WIN32_FIND_DATAW data;
    HANDLE find;
    int count = 0;

    for (int i = 1; i < argc; i++)
        if (option( argv[i], L"a", NULL )) add = TRUE;
        else if (option( argv[i], L"u", NULL )) update = TRUE;
        else if (option( argv[i], L"r", NULL )) readonly = TRUE;
        else if (argv[i][0] == '/') continue;
        else if (!source) source = argv[i];
        else dest = argv[i];
    if (!source) return out( L"REPLACE [path]filename [path] [/A] [/R] [/U]\r\n" ), argc > 1 ? 0 : 11;
    wcsncpy( dir, source, MAX_PATH - 1 );
    dir[MAX_PATH - 1] = 0;
    if ((slash = wcsrchr( dir, '\\' ))) *slash = 0;
    else dir[0] = 0;
    if ((find = FindFirstFileW( source, &data )) == INVALID_HANDLE_VALUE) return out( L"No files found - %ls\r\n", source ), 2;
    do
    {
        WIN32_FILE_ATTRIBUTE_DATA old;
        BOOL there;

        if (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        join( from, dir, data.cFileName );
        join( to, dest, data.cFileName );
        there = GetFileAttributesExW( to, GetFileExInfoStandard, &old );
        if (there == add || (update && there && CompareFileTime( &data.ftLastWriteTime, &old.ftLastWriteTime ) <= 0)) continue;
        if (there && readonly) SetFileAttributesW( to, old.dwFileAttributes & ~FILE_ATTRIBUTE_READONLY );
        if (!CopyFileW( from, to, FALSE )) return fail_code( GetLastError() ), 5;
        out( L"%ls %ls\r\n", add ? L"Adding" : L"Replacing", to );
        count++;
    } while (FindNextFileW( find, &data ));
    FindClose( find );
    out( L"%d file(s) %ls\r\n", count, add ? L"added" : L"replaced" );
    return 0;
}

/* mode con [cols=n] [lines=n] [cp select=n] */
static int cmd_mode(void)
{
    CONSOLE_SCREEN_BUFFER_INFO info = { .dwSize = { 80, 25 } };
    HANDLE console = CreateFileW( L"CONOUT$", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                                  OPEN_EXISTING, 0, NULL );
    int cols = 0, lines = 0;

    GetConsoleScreenBufferInfo( console, &info );
    for (int i = 1; i < argc; i++)
    {
        const WCHAR *a = argv[i];

        if (!_wcsnicmp( a, L"cols=", 5 )) cols = _wtoi( a + 5 );
        else if (!_wcsnicmp( a, L"lines=", 6 )) lines = _wtoi( a + 6 );
        else if (!_wcsnicmp( a, L"select=", 7 ))
        {
            SetConsoleCP( _wtoi( a + 7 ) );
            SetConsoleOutputCP( _wtoi( a + 7 ) );
            return 0;
        }
        else if (wcschr( a, ',' ))
        {
            cols = _wtoi( a );
            lines = _wtoi( wcschr( a, ',' ) + 1 );
        }
    }
    if (cols || lines)
    {
        COORD size = { cols ? cols : info.dwSize.X, lines ? lines : info.dwSize.Y };
        SMALL_RECT small = { 0 }, window = { 0, 0, size.X - 1, size.Y - 1 };

        SetConsoleWindowInfo( console, TRUE, &small );
        SetConsoleScreenBufferSize( console, size );
        SetConsoleWindowInfo( console, TRUE, &window );
        return 0;
    }
    out( L"\r\nStatus for device CON:\r\n----------------------\r\n    Lines:          %d\r\n    Columns:        %d\r\n"
         L"    Code page:      %u\r\n\r\n", info.dwSize.Y, info.dwSize.X, GetConsoleOutputCP() );
    return 0;
}

static const WCHAR *text_of( DWORD ip )
{
    static WCHAR text[4][20];
    static int n;
    WCHAR *t = text[n++ & 3];
    BYTE *b = (BYTE *)&ip;

    swprintf( t, 20, L"%u.%u.%u.%u", b[0], b[1], b[2], b[3] );
    return t;
}

/* tracert [-d] [-h hops] [-w ms] name */
static int cmd_tracert(void)
{
    ADDRINFOW hints = { .ai_family = AF_INET }, *list;
    const WCHAR *target = NULL;
    int hops = 30, wait = 4000;
    BOOL names = TRUE, done = FALSE;
    HANDLE icmp;
    DWORD to;

    for (int i = 1; i < argc; i++)
        if (option( argv[i], L"d", NULL )) names = FALSE;
        else if (option( argv[i], L"h", NULL ) && i + 1 < argc) hops = _wtoi( argv[++i] );
        else if (option( argv[i], L"w", NULL ) && i + 1 < argc) wait = _wtoi( argv[++i] );
        else target = argv[i];
    if (!target) return out( L"tracert [-d] [-h maximum_hops] [-w timeout] target_name\r\n" ), 1;
    if (GetAddrInfoW( target, NULL, &hints, &list )) return out( L"Unable to resolve target system name %ls.\r\n", target ), 1;
    to = ((struct sockaddr_in *)list->ai_addr)->sin_addr.s_addr;
    out( L"\r\nTracing route to %ls [%ls]\r\nover a maximum of %d hops:\r\n\r\n", target, text_of( to ), hops );
    icmp = IcmpCreateFile();
    for (int ttl = 1; ttl <= hops && !done; ttl++)
    {
        struct sockaddr_in a = { .sin_family = AF_INET };
        WCHAR host[256];

        out( L"%3d  ", ttl );
        for (int n = 0; n < 3; n++)
        {
            IP_OPTION_INFORMATION options = { .Ttl = ttl };
            char reply[256], data[32] = { 0 };
            ICMP_ECHO_REPLY *echo = (ICMP_ECHO_REPLY *)reply;

            if (!IcmpSendEcho( icmp, to, data, sizeof(data), &options, reply, sizeof(reply), wait ) ||
                (echo->Status != IP_SUCCESS && echo->Status != IP_TTL_EXPIRED_TRANSIT))
            {
                out( L"   *     " );
                continue;
            }
            a.sin_addr.s_addr = echo->Address;
            done = echo->Status == IP_SUCCESS;
            if (echo->RoundTripTime) out( L"%4lu ms  ", echo->RoundTripTime );
            else out( L"  <1 ms  " );
        }
        if (!a.sin_addr.s_addr) out( L"Request timed out.\r\n" );
        else if (names && !GetNameInfoW( (SOCKADDR *)&a, sizeof(a), host, 256, NULL, 0, NI_NAMEREQD ))
            out( L"%ls [%ls]\r\n", host, text_of( a.sin_addr.s_addr ) );
        else out( L"%ls\r\n", text_of( a.sin_addr.s_addr ) );
    }
    out( L"\r\nTrace complete.\r\n" );
    return 0;
}

static int print_records( const DNS_RECORDW *r )
{
    WCHAR six[64];
    int count = 0;

    for (; r; r = r->pNext, count++)
    {
        switch (r->wType)
        {
        case DNS_TYPE_A: out( L"Address: %ls\r\n", text_of( r->Data.A.IpAddress ) ); break;
        case DNS_TYPE_AAAA:
            InetNtopW( AF_INET6, (void *)&r->Data.AAAA.Ip6Address, six, 64 );
            out( L"Address: %ls\r\n", six );
            break;
        case DNS_TYPE_MX: out( L"mail exchanger = %u %ls\r\n", r->Data.MX.wPreference, r->Data.MX.pNameExchange ); break;
        case DNS_TYPE_NS: out( L"nameserver = %ls\r\n", r->Data.PTR.pNameHost ); break;
        case DNS_TYPE_CNAME: out( L"canonical name = %ls\r\n", r->Data.PTR.pNameHost ); break;
        case DNS_TYPE_PTR: out( L"name = %ls\r\n", r->Data.PTR.pNameHost ); break;
        case DNS_TYPE_TEXT:
            for (DWORD k = 0; k < r->Data.TXT.dwStringCount; k++) out( L"text = \"%ls\"\r\n", r->Data.TXT.pStringArray[k] );
            break;
        case DNS_TYPE_SOA: out( L"primary name server = %ls\r\n", r->Data.SOA.pNamePrimaryServer ); break;
        case DNS_TYPE_SRV:
            out( L"service = %u %u %u %ls\r\n", r->Data.SRV.wPriority, r->Data.SRV.wWeight, r->Data.SRV.wPort, r->Data.SRV.pNameTarget );
            break;
        }
    }
    return count;
}

/* nslookup [-type=x] name */
static int cmd_nslookup(void)
{
    static const struct { const WCHAR *name; WORD type; } types[] =
    {
        { L"a", DNS_TYPE_A }, { L"aaaa", DNS_TYPE_AAAA }, { L"mx", DNS_TYPE_MX }, { L"ns", DNS_TYPE_NS }, { L"txt", DNS_TYPE_TEXT },
        { L"cname", DNS_TYPE_CNAME }, { L"ptr", DNS_TYPE_PTR }, { L"soa", DNS_TYPE_SOA }, { L"srv", DNS_TYPE_SRV },
    };
    const WCHAR *name = NULL;
    DNS_RECORDW *list;
    ADDRINFOW hints = { .ai_socktype = SOCK_STREAM }, *all;
    WCHAR text[64];
    WORD type = 0;
    IN_ADDR ip;
    int found = 0;

    for (int i = 1; i < argc; i++)
    {
        const WCHAR *eq = wcschr( argv[i], '=' );

        if (argv[i][0] != '-') name = name ? name : argv[i];
        else for (int k = 0; eq && k < ARRAYSIZE(types); k++) if (!_wcsicmp( types[k].name, eq + 1 )) type = types[k].type;
    }
    if (!name) return out( L"nslookup [-type=a|aaaa|mx|ns|txt|cname|ptr|soa|srv] name\r\n" ), 1;
    out( L"Name:    %ls\r\n", name );
    if (!type && InetPtonW( AF_INET, name, &ip ) == 1)
    {
        BYTE *b = (BYTE *)&ip;

        swprintf( text, 64, L"%u.%u.%u.%u.in-addr.arpa", b[3], b[2], b[1], b[0] );
        name = text;
        type = DNS_TYPE_PTR;
    }
    if (type)
    {
        if (!DnsQuery_W( name, type, DNS_QUERY_STANDARD, NULL, &list, NULL )) found = print_records( list );
    }
    else if (!GetAddrInfoW( name, NULL, &hints, &all ))
    {
        for (; all; all = all->ai_next)
        {
            DWORD size = 64;
            if (!WSAAddressToStringW( all->ai_addr, all->ai_addrlen, NULL, text, &size )) out( L"Address: %ls\r\n", text ), found++;
        }
    }
    if (!found) return out( L"*** can't find %ls: Non-existent domain\r\n", name ), 1;
    return 0;
}

static int cmd_getmac(void)
{
    ULONG size = 65536;
    IP_ADAPTER_ADDRESSES *a = malloc( size );

    out( L"\r\nPhysical Address    Connection\r\n=================== ==========\r\n" );
    if (GetAdaptersAddresses( AF_UNSPEC, 0, NULL, a, &size )) return fail( L"no adapters" );
    for (; a; a = a->Next)
    {
        const BYTE *m = a->PhysicalAddress;

        if (a->IfType == IF_TYPE_SOFTWARE_LOOPBACK) continue;
        if (a->PhysicalAddressLength != 6) out( L"N/A                 %ls\r\n", a->FriendlyName );
        else out( L"%02X-%02X-%02X-%02X-%02X-%02X   %ls\r\n", m[0], m[1], m[2], m[3], m[4], m[5], a->FriendlyName );
    }
    return 0;
}

static int cmd_route(void)
{
    ULONG size = 262144;
    MIB_IPFORWARDTABLE *table = malloc( size );

    if (argc < 2 || _wcsicmp( argv[1], L"print" )) return out( L"route print\r\n" ), argc > 1;
    if (GetIpForwardTable( table, &size, TRUE )) return fail( L"no routes" );
    out( L"IPv4 Route Table\r\n%-18ls%-18ls%-18ls%6ls %7ls\r\n", L"Destination", L"Netmask", L"Gateway", L"If", L"Metric" );
    for (DWORD i = 0; i < table->dwNumEntries; i++)
    {
        const MIB_IPFORWARDROW *r = &table->table[i];

        out( L"%-18ls%-18ls%-18ls%6lu %7lu\r\n", text_of( r->dwForwardDest ), text_of( r->dwForwardMask ),
             text_of( r->dwForwardNextHop ), r->dwForwardIfIndex, r->dwForwardMetric1 );
    }
    return 0;
}

/* clip < text */
static int cmd_clip(void)
{
    HANDLE memory;
    DWORD size;
    char *text = read_handle( GetStdHandle( STD_INPUT_HANDLE ), &size );
    UINT cp = MultiByteToWideChar( CP_UTF8, MB_ERR_INVALID_CHARS, text, size, NULL, 0 ) ? CP_UTF8 : CP_OEMCP;
    int len = MultiByteToWideChar( cp, 0, text, size, NULL, 0 );
    WCHAR *wide;
    HWND owner;

    memory = GlobalAlloc( GMEM_MOVEABLE, (len + 1) * sizeof(WCHAR) );
    wide = GlobalLock( memory );
    MultiByteToWideChar( cp, 0, text, size, wide, len );
    wide[len] = 0;
    GlobalUnlock( memory );
    owner = CreateWindowExW( 0, L"STATIC", NULL, 0, 0, 0, 0, 0, HWND_MESSAGE, NULL, NULL, NULL );
    if (!OpenClipboard( owner )) return fail_code( GetLastError() );
    EmptyClipboard();
    SetClipboardData( CF_UNICODETEXT, memory );
    CloseClipboard();
    return 0;
}

/* shutdown [/s | /r | /l | /a] [/t seconds] [/f]: the wait is another copy's, which /a tells to stop */
static int cmd_shutdown(void)
{
    static const WCHAR event_name[] = L"ArcticShutdownAbort";
    UINT how = 0, force = 0, seconds = 30;
    BOOL waiting = FALSE, now = FALSE, abort = FALSE;
    const WCHAR *value;

    for (int i = 1; i < argc; i++)
    {
        WCHAR c = argv[i][0] == '/' || argv[i][0] == '-' ? towlower( argv[i][1] ) : 0;

        if (!_wcsicmp( argv[i], L"/waiting" )) waiting = TRUE;
        else if (c == 's' || c == 'p') { how = EWX_SHUTDOWN | EWX_POWEROFF; now |= c == 'p'; }
        else if (c == 'r' || c == 'g') how = EWX_REBOOT;
        else if (c == 'l') { how = EWX_LOGOFF; now = TRUE; }
        else if (c == 'a') abort = TRUE;
        else if (c == 'f') force = EWX_FORCE;
        else if (c == 't')
        {
            value = argv[i][2] == ':' ? argv[i] + 3 : ++i < argc ? argv[i] : L"30";
            seconds = wcstoul( value, NULL, 10 );
        }
        else if (c == 'c' || c == 'd' || c == 'm') i++;  /* a comment, a reason, a computer */
    }
    if (abort)
    {
        HANDLE event = OpenEventW( EVENT_MODIFY_STATE, FALSE, event_name );

        if (!event)
        {
            out( L"Unable to abort the system shutdown because no shutdown was in progress.(1116)\r\n" );
            return 1116;
        }
        SetEvent( event );
        return 0;
    }
    if (!how)
    {
        out( L"shutdown [/s | /r | /l | /p | /a] [/f] [/t seconds]\r\n\r\n/s  shut down\r\n/r  restart\r\n/l  log off\r\n/p  shut down at once\r\n/a  abort\r\n" );
        return argc > 1 && !wcschr( argv[1], '?' );
    }
    if (seconds && !now)
    {
        HANDLE event = CreateEventW( NULL, TRUE, FALSE, event_name );

        if (!waiting)
        {
            STARTUPINFOW si = { sizeof(si) };
            PROCESS_INFORMATION pi;
            WCHAR line[MAX_PATH + 64], path[MAX_PATH];

            if (GetLastError() == ERROR_ALREADY_EXISTS)
            {
                out( L"A system shutdown has already been scheduled.(1190)\r\n" );
                return 1190;
            }
            GetModuleFileNameW( NULL, path, MAX_PATH );
            swprintf( line, MAX_PATH + 64, L"\"%ls\" /waiting /%lc /t %u%ls", path, how == EWX_REBOOT ? 'r' : 's', seconds, force ? L" /f" : L"" );
            if (!CreateProcessW( NULL, line, NULL, NULL, FALSE, DETACHED_PROCESS, NULL, NULL, &si, &pi )) return fail_code( GetLastError() );
            return 0;
        }
        if (!WaitForSingleObject( event, seconds * 1000 )) return 0;
    }
    if (!ExitWindowsEx( how | force, SHTDN_REASON_MAJOR_OTHER | SHTDN_REASON_FLAG_PLANNED )) return fail_code( GetLastError() );
    return 0;
}

/* setx name value [/m]: for the programs started from now on */
static int cmd_setx(void)
{
    const WCHAR *name = NULL, *value = NULL;
    BOOL machine = FALSE;
    LSTATUS status;
    HKEY key;

    for (int i = 1; i < argc; i++)
    {
        if (!_wcsicmp( argv[i], L"/m" ) || !_wcsicmp( argv[i], L"-m" )) machine = TRUE;
        else if (!name) name = argv[i];
        else if (!value) value = argv[i];
    }
    if (!name || !value)
    {
        out( L"setx name value [/m]\r\n" );
        return 1;
    }
    status = machine ? RegOpenKeyExW( HKEY_LOCAL_MACHINE, L"System\\CurrentControlSet\\Control\\Session Manager\\Environment", 0, KEY_SET_VALUE, &key )
                     : RegCreateKeyExW( HKEY_CURRENT_USER, L"Environment", 0, NULL, 0, KEY_SET_VALUE, NULL, &key, NULL );
    if (!status) status = RegSetValueExW( key, name, 0, wcschr( value, '%' ) ? REG_EXPAND_SZ : REG_SZ, (BYTE *)value, (wcslen( value ) + 1) * sizeof(WCHAR) );
    if (status) return fail_code( status );
    SendMessageTimeoutW( HWND_BROADCAST, WM_SETTINGCHANGE, 0, (LPARAM)L"Environment", SMTO_ABORTIFHUNG, 1000, NULL );
    out( L"\r\nSUCCESS: Specified value was saved.\r\n" );
    return 0;
}

/* doskey name=text: the console keeps no macros, but programs (Git for Windows) set them at the start of every cmd */
static int cmd_doskey(void)
{
    for (int i = 1; i < argc; i++)
    {
        if (_wcsicmp( argv[i], L"/?" )) continue;
        out( L"doskey name=text\r\n\r\nMacros are accepted, but this console does not keep them.\r\n" );
        break;
    }
    return 0;
}

static int cmd_arp(void)
{
    ULONG size = 0;
    MIB_IPNETTABLE *table;

    GetIpNetTable( NULL, &size, TRUE );
    table = calloc( 1, size + sizeof(*table) );
    if (GetIpNetTable( table, &size, TRUE ) || !table->dwNumEntries)
    {
        out( L"No ARP Entries Found.\r\n" );  /* Android tells no application its neighbours */
        return 1;
    }
    out( L"  Internet Address      Physical Address\r\n" );
    for (DWORD i = 0; i < table->dwNumEntries; i++)
    {
        const BYTE *a = (BYTE *)&table->table[i].dwAddr, *m = table->table[i].bPhysAddr;
        WCHAR text[32];

        swprintf( text, 32, L"%u.%u.%u.%u", a[0], a[1], a[2], a[3] );
        out( L"  %-20ls  %02x-%02x-%02x-%02x-%02x-%02x\r\n", text, m[0], m[1], m[2], m[3], m[4], m[5] );
    }
    return 0;
}

static BOOL write_file( const WCHAR *path, const void *data, DWORD size )
{
    HANDLE file = CreateFileW( path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL );
    BOOL ok = file != INVALID_HANDLE_VALUE && WriteFile( file, data, size, &size, NULL );

    if (file != INVALID_HANDLE_VALUE) CloseHandle( file );
    return ok;
}

/* certutil -hashfile file [algorithm], -encode from to, -decode from to */
static int cmd_certutil(void)
{
    const WCHAR *verb = NULL, *args[3] = { NULL };
    int count = 0;
    DWORD size, length = 0;
    char *data;

    for (int i = 1; i < argc; i++)
    {
        if (argv[i][0] != '-' && argv[i][0] != '/') { if (count < 3) args[count++] = argv[i]; }
        else if (wcslen( argv[i] ) > 2) verb = argv[i] + 1;  /* not -f */
    }
    if (!verb || !count || (_wcsicmp( verb, L"hashfile" ) && count < 2))
    {
        out( L"certutil -hashfile file [MD5 | SHA1 | SHA256 | SHA384 | SHA512]\r\ncertutil [-f] -encode from to\r\ncertutil [-f] -decode from to\r\n" );
        return 1;
    }
    if (!(data = read_file( args[0], &size ))) return fail_code( GetLastError() );
    if (!_wcsicmp( verb, L"hashfile" ))
    {
        WCHAR name[16] = L"SHA1";
        BCRYPT_ALG_HANDLE algorithm;
        BCRYPT_HASH_HANDLE hash;
        BYTE digest[64];

        if (args[1]) lstrcpynW( name, args[1], 16 );
        _wcsupr( name );
        if (BCryptOpenAlgorithmProvider( &algorithm, name, NULL, 0 ) || BCryptCreateHash( algorithm, &hash, NULL, 0, NULL, 0, 0 )) return fail_code( ERROR_INVALID_PARAMETER );
        BCryptGetProperty( algorithm, BCRYPT_HASH_LENGTH, (BYTE *)&length, sizeof(length), &(DWORD){ 0 }, 0 );
        if (BCryptHashData( hash, (BYTE *)data, size, 0 ) || BCryptFinishHash( hash, digest, length, 0 )) return fail_code( ERROR_INVALID_DATA );
        out( L"%ls hash of %ls:\r\n", name, args[0] );
        for (DWORD i = 0; i < length; i++) out( L"%02x", digest[i] );
        out( L"\r\nCertUtil: -hashfile command completed successfully.\r\n" );
        return 0;
    }
    if (!_wcsicmp( verb, L"encode" ) || !_wcsicmp( verb, L"decode" ) || !_wcsicmp( verb, L"decodehex" ))
    {
        DWORD from = _wcsicmp( verb, L"decodehex" ) ? CRYPT_STRING_BASE64_ANY : CRYPT_STRING_HEX_ANY;
        BOOL encode = towlower( verb[0] ) == 'e', ok;
        char *result;

        if (encode) ok = CryptBinaryToStringA( (BYTE *)data, size, CRYPT_STRING_BASE64HEADER, NULL, &length );
        else ok = CryptStringToBinaryA( data, size, from, NULL, &length, NULL, NULL );
        if (!ok) return fail_code( GetLastError() );
        result = malloc( length + 1 );
        if (encode) ok = CryptBinaryToStringA( (BYTE *)data, size, CRYPT_STRING_BASE64HEADER, result, &length );
        else ok = CryptStringToBinaryA( data, size, from, (BYTE *)result, &length, NULL, NULL );
        if (!ok || !write_file( args[1], result, length )) return fail_code( GetLastError() );
        out( L"Input Length = %u\r\nOutput Length = %u\r\nCertUtil: -%ls command completed successfully.\r\n", size, length, verb );
        return 0;
    }
    out( L"CertUtil: -%ls is not supported here.\r\n", verb );
    return 1;
}

/* tar, unzip, sh: busybox under its own name does them, one copy of it for all */
static int cmd_busybox( const WCHAR *applet )
{
    const WCHAR *rest = GetCommandLineW();
    STARTUPINFOW si = { sizeof(si) };
    PROCESS_INFORMATION pi;
    WCHAR *line = malloc( (wcslen( rest ) + 64) * sizeof(WCHAR) );
    DWORD code = 1;

    if (*rest == '"') for (rest++; *rest && *rest++ != '"';) {}
    else while (*rest && *rest != ' ' && *rest != '\t') rest++;
    swprintf( line, wcslen( rest ) + 64, L"busybox.exe %ls%ls", applet, rest );
    if (!CreateProcessW( NULL, line, NULL, NULL, TRUE, 0, NULL, NULL, &si, &pi )) return fail_code( GetLastError() );
    WaitForSingleObject( pi.hProcess, INFINITE );
    GetExitCodeProcess( pi.hProcess, &code );
    return code;
}

static int cmd_tar(void)   { return cmd_busybox( L"tar" ); }
static int cmd_unzip(void) { return cmd_busybox( L"unzip" ); }
static int cmd_sh(void)    { return cmd_busybox( L"sh" ); }

int wmain( int count, WCHAR **args )
{
    static const struct { const WCHAR *name; int (*run)(void); } commands[] =
    {
        { L"tree", cmd_tree }, { L"comp", cmd_comp }, { L"forfiles", cmd_forfiles }, { L"findstr", cmd_findstr }, { L"robocopy", cmd_robocopy },
        { L"takeown", cmd_takeown }, { L"replace", cmd_replace }, { L"mode", cmd_mode }, { L"tracert", cmd_tracert },
        { L"nslookup", cmd_nslookup }, { L"getmac", cmd_getmac }, { L"route", cmd_route }, { L"clip", cmd_clip },
        { L"shutdown", cmd_shutdown }, { L"setx", cmd_setx }, { L"doskey", cmd_doskey }, { L"arp", cmd_arp }, { L"certutil", cmd_certutil }, { L"tar", cmd_tar }, { L"unzip", cmd_unzip }, { L"sh", cmd_sh },
    };
    WCHAR path[MAX_PATH], *name, *dot;
    WSADATA wsa;

    argc = count;
    argv = args;
    GetModuleFileNameW( NULL, path, MAX_PATH );
    name = wcsrchr( path, '\\' ) + 1;
    if ((dot = wcsrchr( name, '.' ))) *dot = 0;
    WSAStartup( 0x202, &wsa );
    for (int i = 0; i < ARRAYSIZE(commands); i++) if (!_wcsicmp( name, commands[i].name )) return commands[i].run();
    for (int i = 0; i < ARRAYSIZE(commands); i++) out( L"%ls\r\n", commands[i].name );
    return 1;
}
