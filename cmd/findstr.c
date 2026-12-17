/* findstr: Wine's knows neither /s nor wildcards with it, which scripts use most */
#include "tools.h"

static struct pattern { const WCHAR *text; BOOL regex; } patterns[256];
static int pattern_count, found;
static BOOL at_begin, at_end, no_case, exact, inverted, numbers, names_only, offsets, sub_dirs, show_names;

static WCHAR fold( WCHAR c )
{
    return no_case ? towlower( c ) : c;
}

/* one character against a character, '.', '\x' or [class], which ends at end */
static BOOL one( const WCHAR *p, const WCHAR *end, WCHAR c )
{
    if (*p == '[' && end[-1] == ']')
    {
        BOOL not = p[1] == '^', in = FALSE;

        for (p += 1 + not; p < end - 1; p++)
        {
            if (p + 2 < end - 1 && p[1] == '-')
            {
                if (fold( c ) >= fold( *p ) && fold( c ) <= fold( p[2] )) in = TRUE;
                p += 2;
            }
            else if (fold( *p ) == fold( c )) in = TRUE;
        }
        return in != not;
    }
    if (*p == '\\' && p + 1 < end) return fold( p[1] ) == fold( c );
    return *p == '.' || fold( *p ) == fold( c );
}

static const WCHAR *atom_end( const WCHAR *p )
{
    if (*p == '\\' && p[1]) return p + 2;
    if (*p == '[')
    {
        const WCHAR *q = p + 1;

        if (*q == '^') q++;
        if (*q) q++;
        while (*q && *q != ']') q++;
        if (*q) return q + 1;
    }
    return p + 1;
}

static BOOL word_char( WCHAR c )
{
    return iswalnum( c ) || c == '_';
}

static BOOL match_at( const WCHAR *p, const WCHAR *line, const WCHAR *at )
{
    const WCHAR *end, *last;

    if (!*p) return TRUE;
    if (*p == '$' && !p[1]) return !*at;
    if (p[0] == '\\' && p[1] == '<') return (at == line || !word_char( at[-1] )) && word_char( *at ) && match_at( p + 2, line, at );
    if (p[0] == '\\' && p[1] == '>') return at > line && word_char( at[-1] ) && !word_char( *at ) && match_at( p + 2, line, at );
    end = atom_end( p );
    if (*end != '*') return *at && one( p, end, *at ) && match_at( end, line, at + 1 );
    for (last = at; *last && one( p, end, *last );) last++;
    for (;; last--)
    {
        if (match_at( end + 1, line, last )) return TRUE;
        if (last == at) return FALSE;
    }
}

static BOOL match( const struct pattern *pattern, const WCHAR *line )
{
    const WCHAR *p = pattern->text;
    size_t len = wcslen( p ), size = wcslen( line );

    if (pattern->regex)
    {
        if (*p == '^') return match_at( p + 1, line, line );
        for (const WCHAR *at = line;; at++)
        {
            if (match_at( p, line, at )) return TRUE;
            if (!*at || at_begin) return FALSE;
        }
    }
    for (const WCHAR *at = line; at + len <= line + size; at++)
    {
        size_t i = 0;

        while (i < len && fold( at[i] ) == fold( p[i] )) i++;
        if (i == len && (!(at_end || exact) || !at[len])) return TRUE;
        if (at_begin || exact) return FALSE;
    }
    return FALSE;
}

static void search( const char *data, DWORD size, const WCHAR *name )
{
    static WCHAR line[65536];
    UINT cp = size && MultiByteToWideChar( CP_UTF8, MB_ERR_INVALID_CHARS, data, size, NULL, 0 ) ? CP_UTF8 : CP_ACP;
    DWORD number = 0;

    for (const char *at = data, *end = data + size; at < end;)
    {
        const char *next = memchr( at, '\n', end - at ), *stop = next ? next : end;
        BOOL hit = FALSE;
        int len = stop - at;

        if (len && at[len - 1] == '\r') len--;
        line[MultiByteToWideChar( cp, 0, at, min( len, 65000 ), line, ARRAYSIZE(line) - 1 )] = 0;
        number++;
        for (int i = 0; i < pattern_count && !hit; i++) hit = match( &patterns[i], line );
        if (hit != inverted)
        {
            found++;
            if (names_only)
            {
                out( L"%ls\r\n", name );
                return;
            }
            if (show_names) out( L"%ls:", name );
            if (numbers) out( L"%lu:", number );
            if (offsets) out( L"%lu:", (DWORD)(at - data) );
            out( L"%ls\r\n", line );
        }
        if (!next) break;
        at = next + 1;
    }
}

static void search_file( const WCHAR *path )
{
    DWORD size;
    char *text = read_file( path, &size );

    if (text) search( text, size, path );
    else out( L"FINDSTR: Cannot open %ls\r\n", path );
    free( text );
}

static void search_dir( const WCHAR *dir, const WCHAR *mask )
{
    WCHAR path[MAX_PATH];
    WIN32_FIND_DATAW data;
    HANDLE find;

    join( path, dir, L"*" );
    if ((find = FindFirstFileW( path, &data )) == INVALID_HANDLE_VALUE) return;
    do
    {
        if (dots( data.cFileName )) continue;
        join( path, dir, data.cFileName );
        if (!(data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
        {
            if (wild( mask, data.cFileName )) search_file( path );
        }
        else if (sub_dirs) search_dir( path, mask );
    } while (FindNextFileW( find, &data ));
    FindClose( find );
}

static void add_pattern( const WCHAR *text, BOOL regex )
{
    if (*text && pattern_count < ARRAYSIZE(patterns)) patterns[pattern_count++] = (struct pattern){ text, regex };
}

static void add_file( const WCHAR *path )
{
    DWORD size;
    char *text = read_file( path, &size );

    for (char *line = text ? strtok( text, "\r\n" ) : NULL; line; line = strtok( NULL, "\r\n" ))
    {
        WCHAR *wide = malloc( 2 * strlen( line ) + 2 );

        MultiByteToWideChar( CP_UTF8, 0, line, -1, wide, strlen( line ) + 1 );
        add_pattern( wide, FALSE );
    }
}

static int letters( const WCHAR *a, int *regex )
{
    for (; *a; a++) switch (towlower( *a ))
    {
    case 'b': at_begin = TRUE; break;
    case 'e': at_end = TRUE; break;
    case 'i': no_case = TRUE; break;
    case 'l': *regex = 0; break;
    case 'r': *regex = 1; break;
    case 's': sub_dirs = TRUE; break;
    case 'x': exact = TRUE; break;
    case 'v': inverted = TRUE; break;
    case 'n': numbers = TRUE; break;
    case 'm': names_only = TRUE; break;
    case 'o': offsets = TRUE; break;
    case 'p': case '/': break;
    case '?':
        out( L"FINDSTR [/B] [/E] [/L] [/R] [/S] [/I] [/X] [/V] [/N] [/M] [/O] [/C:string] [/G:file] [/D:dir] [strings] [files]\r\n" );
        return 1;
    default: out( L"FINDSTR: /%lc ignored\r\n", *a );
    }
    return 0;
}

int cmd_findstr(void)
{
    int regex = -1, first = 1;
    const WCHAR *value;

    for (; first < argc && argv[first][0] == '/'; first++)
    {
        if (option( argv[first], L"c", &value )) add_pattern( value, FALSE );
        else if (option( argv[first], L"g", &value )) add_file( value );
        else if (option( argv[first], L"d", &value )) SetCurrentDirectoryW( value );
        else if (option( argv[first], L"a", NULL ) || option( argv[first], L"off", NULL ) || option( argv[first], L"offline", NULL )) continue;
        else if (letters( argv[first] + 1, &regex )) return 0;
    }
    if (!pattern_count && first < argc)  /* words: any of them, expressions unless told otherwise */
    {
        WCHAR *state, *word = wcstok_s( argv[first++], L" ", &state );

        for (; word; word = wcstok_s( NULL, L" ", &state )) add_pattern( word, TRUE );
    }
    if (!pattern_count) return out( L"FINDSTR: Bad command line\r\n" ), 2;
    for (int i = 0; i < pattern_count && regex != -1; i++) patterns[i].regex = regex;

    if (first == argc)
    {
        DWORD size;
        char *text = read_handle( GetStdHandle( STD_INPUT_HANDLE ), &size );

        search( text, size, L"" );
        return !found;
    }
    show_names = sub_dirs || argc - first > 1 || wcspbrk( argv[first], L"*?" );
    for (; first < argc; first++)
    {
        WCHAR dir[MAX_PATH], mask[MAX_PATH], *slash;

        if (!sub_dirs && !wcspbrk( argv[first], L"*?" ))
        {
            search_file( argv[first] );
            continue;
        }
        lstrcpynW( dir, argv[first], MAX_PATH );
        if ((slash = wcsrchr( dir, '\\' )))
        {
            lstrcpyW( mask, slash + 1 );
            slash[slash == dir || slash[-1] == ':'] = 0;
        }
        else
        {
            lstrcpyW( mask, dir );
            dir[0] = 0;
        }
        search_dir( dir, mask );
    }
    return !found;
}
