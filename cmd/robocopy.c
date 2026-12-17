/* robocopy: Wine's only says that it is not there. Exit codes as Windows has them:
 * 1 copied, 2 extra files at the destination, 4 mismatched, 8 failed, 16 nothing was done. */
#include "tools.h"

enum { COPIED, SKIPPED, MISMATCH, FAILED, EXTRAS, TOTAL, COUNTERS };

static ULONGLONG dirs[COUNTERS], files[COUNTERS], bytes[COUNTERS];
static const WCHAR *masks[64], *not_files[128], *not_dirs[128];
static int mask_count, not_file_count, not_dir_count, levels, retries = 1000000, wait_seconds = 30;
static BOOL subdirs, empty, purge, move_files, move_dirs, list_only, no_older, no_newer, no_changed, no_extra, no_lonely;
static BOOL include_same, no_files, no_dirs, no_header, no_summary, no_class, no_size, full_names, structure, tee;
static ULONGLONG max_size, min_size;
static DWORD only_attributes, without_attributes;
static HANDLE log_file = INVALID_HANDLE_VALUE;
static int code;

static void say( const WCHAR *format, ... )
{
    static WCHAR text[8192];
    static char utf8[24576];
    DWORD written;
    va_list args;

    va_start( args, format );
    _vsnwprintf( text, ARRAYSIZE(text) - 1, format, args );
    va_end( args );
    if (log_file != INVALID_HANDLE_VALUE)
    {
        int len = WideCharToMultiByte( CP_UTF8, 0, text, -1, utf8, sizeof(utf8), NULL, NULL );
        WriteFile( log_file, utf8, len - 1, &written, NULL );
    }
    if (log_file == INVALID_HANDLE_VALUE || tee) out( L"%ls", text );
}

static void say_error( DWORD error, const WCHAR *what, const WCHAR *path )
{
    WCHAR text[512] = L"\r\n";
    SYSTEMTIME now;

    GetLocalTime( &now );
    FormatMessageW( FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, NULL, error, 0, text, ARRAYSIZE(text), NULL );
    say( L"%04u/%02u/%02u %02u:%02u:%02u ERROR %lu (0x%08lX) %ls %ls\r\n%ls", now.wYear, now.wMonth, now.wDay, now.wHour,
         now.wMinute, now.wSecond, error, error, what, path, text );
}

static ULONGLONG size_of( const WIN32_FIND_DATAW *data )
{
    return (ULONGLONG)data->nFileSizeHigh << 32 | data->nFileSizeLow;
}

static BOOL excluded( const WCHAR *const *list, int count, const WCHAR *name, const WCHAR *path )
{
    for (int i = 0; i < count; i++)
    {
        WCHAR full[MAX_PATH];

        if (!wcschr( list[i], '\\' ))
        {
            if (wild( list[i], name )) return TRUE;
            continue;
        }
        GetFullPathNameW( list[i], MAX_PATH, full, NULL );
        if (wild( full, path )) return TRUE;
    }
    return FALSE;
}

static BOOL wanted( const WIN32_FIND_DATAW *data, const WCHAR *path )
{
    ULONGLONG size = size_of( data );
    int i = 0;

    while (i < mask_count && !wild( masks[i], data->cFileName )) i++;
    if (mask_count && i == mask_count) return FALSE;
    if (excluded( not_files, not_file_count, data->cFileName, path )) return FALSE;
    if ((max_size && size > max_size) || size < min_size) return FALSE;
    if (only_attributes && !(data->dwFileAttributes & only_attributes)) return FALSE;
    return !(data->dwFileAttributes & without_attributes);
}

/* the names in a folder, folders or files alone */
static WIN32_FIND_DATAW *read_dir( const WCHAR *dir, BOOL folders, int *count )
{
    WIN32_FIND_DATAW *list = NULL, data;
    WCHAR path[MAX_PATH];
    HANDLE find;

    *count = 0;
    join( path, dir, L"*" );
    if ((find = FindFirstFileW( path, &data )) == INVALID_HANDLE_VALUE) return NULL;
    do
    {
        if (dots( data.cFileName ) || !!(data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != folders) continue;
        if (!(*count % 64)) list = realloc( list, (*count + 64) * sizeof(*list) );
        list[(*count)++] = data;
    } while (FindNextFileW( find, &data ));
    FindClose( find );
    return list;
}

static const WIN32_FIND_DATAW *find_name( const WIN32_FIND_DATAW *list, int count, const WCHAR *name )
{
    for (int i = 0; i < count; i++) if (!_wcsicmp( list[i].cFileName, name )) return &list[i];
    return NULL;
}

static void delete_tree( const WCHAR *dir )
{
    WIN32_FIND_DATAW *list;
    WCHAR path[MAX_PATH];
    int count;

    list = read_dir( dir, TRUE, &count );
    for (int i = 0; i < count; i++)
    {
        join( path, dir, list[i].cFileName );
        delete_tree( path );
    }
    free( list );
    list = read_dir( dir, FALSE, &count );
    for (int i = 0; i < count; i++)
    {
        join( path, dir, list[i].cFileName );
        SetFileAttributesW( path, FILE_ATTRIBUTE_NORMAL );
        DeleteFileW( path );
    }
    free( list );
    RemoveDirectoryW( dir );
}

static BOOL make_dir( const WCHAR *path )
{
    WCHAR parent[MAX_PATH], *slash;

    if (list_only || CreateDirectoryW( path, NULL ) || GetLastError() == ERROR_ALREADY_EXISTS) return TRUE;
    lstrcpynW( parent, path, MAX_PATH );
    if (!(slash = wcsrchr( parent, '\\' )) || slash - parent < 3) return FALSE;
    *slash = 0;
    return make_dir( parent ) && CreateDirectoryW( path, NULL );
}

static BOOL copy_file( const WCHAR *from, const WCHAR *to, const WIN32_FIND_DATAW *data )
{
    for (int attempt = 0;; attempt++)
    {
        HANDLE file;
        DWORD error;

        SetFileAttributesW( to, FILE_ATTRIBUTE_NORMAL );
        if (CopyFileW( from, to, FALSE ))
        {
            /* the time is what tells later that nothing changed */
            file = CreateFileW( to, FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL );
            if (file != INVALID_HANDLE_VALUE)
            {
                SetFileTime( file, NULL, NULL, &data->ftLastWriteTime );
                CloseHandle( file );
            }
            return TRUE;
        }
        error = GetLastError();
        say_error( error, L"Copying File", from );
        if (attempt >= retries) return FALSE;
        say( L"Waiting %d seconds... Retrying...\r\n", wait_seconds );
        Sleep( wait_seconds * 1000 );
    }
}

/* two file systems keep times in different steps: two seconds are none */
static int compare_times( const WIN32_FIND_DATAW *a, const WIN32_FIND_DATAW *b )
{
    LONGLONG x = (LONGLONG)a->ftLastWriteTime.dwHighDateTime << 32 | a->ftLastWriteTime.dwLowDateTime;
    LONGLONG y = (LONGLONG)b->ftLastWriteTime.dwHighDateTime << 32 | b->ftLastWriteTime.dwLowDateTime;

    return x - y > 20000000 ? 1 : y - x > 20000000 ? -1 : 0;
}

static void say_file( const WCHAR *class, const WIN32_FIND_DATAW *data, const WCHAR *path )
{
    if (no_files) return;
    say( L"\t%-12ls", no_class ? L"" : class );
    if (!no_size) say( L"%12llu", size_of( data ) );
    say( L"\t%ls\r\n", full_names ? path : data->cFileName );
}

static void do_file( const WCHAR *source, const WCHAR *dest, const WIN32_FIND_DATAW *data, const WIN32_FIND_DATAW *old )
{
    ULONGLONG size = size_of( data );
    const WCHAR *class = L"New File";
    WCHAR from[MAX_PATH], to[MAX_PATH];
    BOOL skip = no_lonely && !old;

    join( from, source, data->cFileName );
    join( to, dest, data->cFileName );
    files[TOTAL]++;
    bytes[TOTAL] += size;
    if (old)
    {
        int newer = compare_times( data, old );

        class = newer > 0 ? L"Newer" : newer < 0 ? L"Older" : size == size_of( old ) ? L"same" : L"Changed";
        skip = newer > 0 ? no_newer : newer < 0 ? no_older : size == size_of( old ) ? !include_same : no_changed;
    }
    if (skip)
    {
        files[SKIPPED]++;
        bytes[SKIPPED] += size;
        if (move_files && old && !list_only && !wcscmp( class, L"same" )) DeleteFileW( from );
        return;
    }
    say_file( class, data, from );
    if (!list_only && !structure && !copy_file( from, to, data ))
    {
        files[FAILED]++;
        bytes[FAILED] += size;
        code |= 8;
        return;
    }
    files[COPIED]++;
    bytes[COPIED] += size;
    code |= 1;
    if (move_files && !list_only)
    {
        SetFileAttributesW( from, FILE_ATTRIBUTE_NORMAL );
        DeleteFileW( from );
    }
}

static void do_dir( const WCHAR *source, const WCHAR *dest, int level )
{
    WIN32_FIND_DATAW *from, *to, *from_dirs, *to_dirs;
    int from_count, to_count, from_dir_count, to_dir_count, here = 0;
    WCHAR path[MAX_PATH], target[MAX_PATH];
    BOOL existed = GetFileAttributesW( dest ) != INVALID_FILE_ATTRIBUTES;

    from = read_dir( source, FALSE, &from_count );
    to = read_dir( dest, FALSE, &to_count );
    from_dirs = read_dir( source, TRUE, &from_dir_count );
    to_dirs = read_dir( dest, TRUE, &to_dir_count );
    for (int i = 0; i < from_count; i++)
    {
        join( path, source, from[i].cFileName );
        if (wanted( &from[i], path )) here++;
        else from[i].cFileName[0] = 0;
    }

    dirs[TOTAL]++;
    if (!no_dirs) say( L"\t%-12ls%12d\t%ls\\\r\n", existed || no_class ? L"" : L"New Dir", here, source );
    if (existed) dirs[SKIPPED]++;
    else if (!level || empty || here)
    {
        if (make_dir( dest )) dirs[COPIED]++, code |= empty || here ? 1 : 0;
        else
        {
            say_error( GetLastError(), L"Creating Destination Directory", dest );
            dirs[FAILED]++;
            code |= level ? 8 : 16;
            if (!level) return;
        }
    }

    /* what the source has not */
    for (int i = 0; i < to_count && !no_extra; i++)
    {
        join( path, dest, to[i].cFileName );
        if (find_name( from, from_count, to[i].cFileName ) || !wanted( &to[i], path )) continue;
        join( target, source, to[i].cFileName );
        if (GetFileAttributesW( target ) != INVALID_FILE_ATTRIBUTES) continue;  /* only not chosen */
        files[EXTRAS]++;
        bytes[EXTRAS] += size_of( &to[i] );
        code |= 2;
        say_file( L"*EXTRA File", &to[i], path );
        if (!purge || list_only) continue;
        SetFileAttributesW( path, FILE_ATTRIBUTE_NORMAL );
        DeleteFileW( path );
    }
    for (int i = 0; i < to_dir_count && !no_extra; i++)
    {
        join( path, dest, to_dirs[i].cFileName );
        if (find_name( from_dirs, from_dir_count, to_dirs[i].cFileName ) ||
            excluded( not_dirs, not_dir_count, to_dirs[i].cFileName, path )) continue;
        dirs[EXTRAS]++;
        code |= 2;
        if (!no_dirs) say( L"\t%-12ls%12ls\t%ls\\\r\n", L"*EXTRA Dir", L"-1", path );
        if (purge && !list_only) delete_tree( path );
    }

    for (int i = 0; i < from_count; i++)
        if (from[i].cFileName[0]) do_file( source, dest, &from[i], find_name( to, to_count, from[i].cFileName ) );

    for (int i = 0; subdirs && i < from_dir_count && (!levels || level + 1 < levels); i++)
    {
        join( path, source, from_dirs[i].cFileName );
        join( target, dest, from_dirs[i].cFileName );
        if (excluded( not_dirs, not_dir_count, from_dirs[i].cFileName, path )) continue;
        do_dir( path, target, level + 1 );
    }
    if (move_dirs && !list_only) RemoveDirectoryW( source );
    free( from );
    free( to );
    free( from_dirs );
    free( to_dirs );
}

static DWORD attribute_bits( const WCHAR *letters )
{
    static const struct { WCHAR letter; DWORD bit; } all[] =
    {
        { 'r', FILE_ATTRIBUTE_READONLY }, { 'a', FILE_ATTRIBUTE_ARCHIVE }, { 's', FILE_ATTRIBUTE_SYSTEM }, { 'h', FILE_ATTRIBUTE_HIDDEN },
    };
    DWORD bits = 0;

    for (; *letters; letters++)
        for (int i = 0; i < ARRAYSIZE(all); i++) if (towlower( *letters ) == all[i].letter) bits |= all[i].bit;
    return bits;
}

static void open_log( const WCHAR *path, BOOL append )
{
    log_file = CreateFileW( path, append ? FILE_APPEND_DATA : GENERIC_WRITE, FILE_SHARE_READ, NULL,
                            append ? OPEN_ALWAYS : CREATE_ALWAYS, 0, NULL );
}

int cmd_robocopy(void)
{
    static const struct { const WCHAR *name; BOOL *flag; } switches[] =
    {
        { L"s", &subdirs }, { L"l", &list_only }, { L"purge", &purge }, { L"mov", &move_files }, { L"xo", &no_older },
        { L"xn", &no_newer }, { L"xc", &no_changed }, { L"xx", &no_extra }, { L"xl", &no_lonely }, { L"is", &include_same },
        { L"nfl", &no_files }, { L"ndl", &no_dirs }, { L"njh", &no_header }, { L"njs", &no_summary }, { L"nc", &no_class },
        { L"ns", &no_size }, { L"fp", &full_names }, { L"create", &structure }, { L"tee", &tee },
    };
    static const WCHAR *const names[] = { L"   Dirs :", L"  Files :", L"  Bytes :" };
    const WCHAR *source = NULL, *dest = NULL, *value;
    WCHAR from[MAX_PATH], to[MAX_PATH];
    DWORD started = GetTickCount();

    for (int i = 1; i < argc; i++)
    {
        const WCHAR *a = argv[i];
        int k = 0;

        if (a[0] != '/')
        {
            if (!source) source = a;
            else if (!dest) dest = a;
            else if (mask_count < ARRAYSIZE(masks)) masks[mask_count++] = a;
            continue;
        }
        while (k < ARRAYSIZE(switches) && !option( a, switches[k].name, NULL )) k++;
        if (k < ARRAYSIZE(switches)) *switches[k].flag = TRUE;
        else if (option( a, L"e", NULL )) subdirs = empty = TRUE;
        else if (option( a, L"mir", NULL )) subdirs = empty = purge = TRUE;
        else if (option( a, L"move", NULL )) move_files = move_dirs = TRUE;
        else if (option( a, L"lev", &value )) levels = _wtoi( value );
        else if (option( a, L"r", &value )) retries = _wtoi( value );
        else if (option( a, L"w", &value )) wait_seconds = _wtoi( value );
        else if (option( a, L"max", &value )) max_size = _wcstoui64( value, NULL, 10 );
        else if (option( a, L"min", &value )) min_size = _wcstoui64( value, NULL, 10 );
        else if (option( a, L"ia", &value )) only_attributes = attribute_bits( value );
        else if (option( a, L"xa", &value )) without_attributes = attribute_bits( value );
        else if (option( a, L"a", NULL )) only_attributes = FILE_ATTRIBUTE_ARCHIVE;
        else if (option( a, L"log", &value ) || option( a, L"unilog", &value )) open_log( value, FALSE );
        else if (option( a, L"log+", &value ) || option( a, L"unilog+", &value )) open_log( value, TRUE );
        else if (option( a, L"xf", NULL ))
            while (i + 1 < argc && argv[i + 1][0] != '/' && not_file_count < ARRAYSIZE(not_files)) not_files[not_file_count++] = argv[++i];
        else if (option( a, L"xd", NULL ))
            while (i + 1 < argc && argv[i + 1][0] != '/' && not_dir_count < ARRAYSIZE(not_dirs)) not_dirs[not_dir_count++] = argv[++i];
        else if (option( a, L"?", NULL )) source = dest = NULL, i = argc;
        /* the rest (/np /mt /copy /dcopy /z /b /j...) changes nothing here */
    }
    if (!source || !dest)
    {
        out( L"ROBOCOPY source destination [file [file]...] [options]\r\n\r\n"
             L" /S /E       subfolders, /E with the empty ones     /LEV:n      only n levels\r\n"
             L" /MIR        mirror (/E /PURGE)                     /PURGE      delete what the source has not\r\n"
             L" /MOV /MOVE  move files; files and folders          /L          only list\r\n"
             L" /XF /XD     without these files, folders           /XO /XN /XC without older, newer, changed\r\n"
             L" /MAX:n /MIN:n  size in bytes                       /IS         the same files too\r\n"
             L" /IA: /XA:RASH  only with, without attributes       /CREATE     folders alone\r\n"
             L" /R:n /W:n   retries, seconds between them          /LOG:file /LOG+:file /TEE\r\n"
             L" /NFL /NDL /NJH /NJS /NC /NS /FP  what is printed\r\n" );
        return 16;
    }
    GetFullPathNameW( source, MAX_PATH, from, NULL );
    GetFullPathNameW( dest, MAX_PATH, to, NULL );
    for (WCHAR *path = from;; path = to)
    {
        size_t len = wcslen( path );
        if (len > 3 && path[len - 1] == '\\') path[len - 1] = 0;
        if (path == to) break;
    }
    if (!no_header) say( L"\r\n   Source : %ls\\\r\n     Dest : %ls\\\r\n\r\n", from, to );
    if (!(GetFileAttributesW( from ) & FILE_ATTRIBUTE_DIRECTORY) || GetFileAttributesW( from ) == INVALID_FILE_ATTRIBUTES)
    {
        say_error( ERROR_FILE_NOT_FOUND, L"Accessing Source Directory", from );
        return 16;
    }
    do_dir( from, to, 0 );
    if (!no_summary)
    {
        const ULONGLONG *const rows[] = { dirs, files, bytes };

        say( L"\r\n               Total    Copied   Skipped  Mismatch    FAILED    Extras\r\n" );
        for (int i = 0; i < 3; i++)
            say( L"%ls%10llu%10llu%10llu%10llu%10llu%10llu\r\n", names[i], rows[i][TOTAL], rows[i][COPIED], rows[i][SKIPPED],
                 rows[i][MISMATCH], rows[i][FAILED], rows[i][EXTRAS] );
        say( L"   Time : %lu.%lu s\r\n", (GetTickCount() - started) / 1000, (GetTickCount() - started) / 100 % 10 );
    }
    return code;
}
