#include "state.h"

#define DESKTOP_KEY     L"Control Panel\\Desktop"
#define WALLPAPERS_KEY  L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Wallpapers"
#define PERSONALIZE_KEY L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize"
#define SEARCH_KEY      L"Software\\Microsoft\\Windows\\CurrentVersion\\Search"
#define ADVANCED_KEY    L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced"
#define CAPTION_KEY     L"Software\\Arctic\\Caption"
#define START_KEY       L"Software\\Arctic\\StartMenu\\Windows11"
#define OWN_KEY         L"Software\\Arctic\\Settings"

bool ukrainian()
{
    static int answer = -1;

    if (answer < 0) answer = PRIMARYLANGID( GetUserDefaultUILanguage() ) == LANG_UKRAINIAN || PRIMARYLANGID( GetUserDefaultLangID() ) == LANG_UKRAINIAN;
    return answer;
}

static DWORD reg_get( const WCHAR *key, const WCHAR *name, DWORD fallback )
{
    DWORD value, size = sizeof(value);

    return RegGetValueW( HKEY_CURRENT_USER, key, name, RRF_RT_REG_DWORD, nullptr, &value, &size ) ? fallback : value;
}

static void reg_set( const WCHAR *key, const WCHAR *name, DWORD value )
{
    RegSetKeyValueW( HKEY_CURRENT_USER, key, name, REG_DWORD, &value, sizeof(value) );
}

static bool reg_text( HKEY root, const WCHAR *key, const WCHAR *name, WCHAR *value, DWORD count )
{
    DWORD size = count * sizeof(WCHAR);

    value[0] = 0;
    return !RegGetValueW( root, key, name, RRF_RT_REG_SZ, nullptr, value, &size ) && value[0];
}

static void reg_text_set( const WCHAR *key, const WCHAR *name, const WCHAR *value )
{
    RegSetKeyValueW( HKEY_CURRENT_USER, key, name, REG_SZ, value, (wcslen( value ) + 1) * sizeof(WCHAR) );
}

template<typename F> static F shell( const char *name )
{
    static HMODULE module = LoadLibraryW( L"startui.dll" );

    return module ? (F)(void *)GetProcAddress( module, name ) : nullptr;
}

static HWND tray()
{
    return FindWindowW( L"Shell_TrayWnd", nullptr );
}

static void shell_message( const WCHAR *name )
{
    if (HWND window = tray()) PostMessageW( window, RegisterWindowMessageW( name ), 0, 0 );
}

/**********************************************************************
 *          Colours
 */

void modes_get( bool *system_light, bool *apps_light )
{
    *system_light = reg_get( PERSONALIZE_KEY, L"SystemUsesLightTheme", 1 );
    *apps_light = reg_get( PERSONALIZE_KEY, L"AppsUseLightTheme", 1 );
}

void modes_set( bool system_light, bool apps_light )
{
    if (auto set = shell<void (WINAPI *)( BOOL, BOOL )>( "ArcticPersonalizeSetModes" )) set( system_light, apps_light );
}

bool transparency_get()
{
    return reg_get( PERSONALIZE_KEY, L"EnableTransparency", 1 );
}

/* the taskbar, Start and the title bars: acrylic, or the same colours solid */
void transparency_set( bool on )
{
    auto get = shell<void (WINAPI *)( int, DWORD * )>( "ArcticLookGet" );
    auto set = shell<void (WINAPI *)( HWND, int, const DWORD * )>( "ArcticLookSet" );
    static const int which[] = { -1, 3 /* Start of Windows 11 */ };

    if (on == transparency_get() || !get || !set) return;
    reg_set( PERSONALIZE_KEY, L"EnableTransparency", on );
    for (int i = 0; i < 2; i++)
    {
        DWORD values[9] = {}, size = sizeof(values);
        const WCHAR *kept = i ? L"StartLook" : L"TaskbarLook";

        get( which[i], values );
        if (!on)
        {
            RegSetKeyValueW( HKEY_CURRENT_USER, OWN_KEY, kept, REG_BINARY, values, sizeof(values) );
            values[0] = 6;  /* a look of its own */
            values[1] = 1;  /* a solid colour */
        }
        else if (RegGetValueW( HKEY_CURRENT_USER, OWN_KEY, kept, RRF_RT_REG_BINARY, nullptr, values, &size )) values[1] = 4;
        set( tray(), which[i], values );
    }
    reg_set( CAPTION_KEY, L"Effect", on ? 4 : 0 );
    SendMessageTimeoutW( HWND_BROADCAST, WM_SETTINGCHANGE, 0, (LPARAM)L"ImmersiveColorSet", SMTO_ABORTIFHUNG, 1000, nullptr );
}

/**********************************************************************
 *          The background
 */

bool wallpaper_current( WCHAR *path )
{
    return reg_text( HKEY_CURRENT_USER, DESKTOP_KEY, L"Wallpaper", path, MAX_PATH );
}

bool wallpaper_is_picture()
{
    WCHAR path[MAX_PATH];

    return reg_get( WALLPAPERS_KEY, L"BackgroundType", 0 ) != 1 && wallpaper_current( path );
}

int wallpaper_fit()
{
    WCHAR style[16], tile[16];

    reg_text( HKEY_CURRENT_USER, DESKTOP_KEY, L"TileWallpaper", tile, 16 );
    if (!reg_text( HKEY_CURRENT_USER, DESKTOP_KEY, L"WallpaperStyle", style, 16 )) return FIT_FILL;
    switch (_wtoi( style ))
    {
    case 6: return FIT_FIT;
    case 2: return FIT_STRETCH;
    case 0: return _wtoi( tile ) ? FIT_TILE : FIT_CENTER;
    }
    return FIT_FILL;
}

int wallpaper_recent( WCHAR paths[][MAX_PATH], int max )
{
    WCHAR name[32], folder[MAX_PATH], mask[MAX_PATH];
    WIN32_FIND_DATAW dir, file;
    HANDLE dirs, files;
    int count = 0;

    for (int i = 0; i < 5 && count < max; i++)
    {
        swprintf( name, 32, L"BackgroundHistoryPath%d", i );
        if (reg_text( HKEY_CURRENT_USER, WALLPAPERS_KEY, name, paths[count], MAX_PATH ) &&
            GetFileAttributesW( paths[count] ) != INVALID_FILE_ATTRIBUTES) count++;
    }
    /* then those of Windows */
    GetWindowsDirectoryW( folder, MAX_PATH );
    wcscat( folder, L"\\Web\\Wallpaper" );
    swprintf( mask, MAX_PATH, L"%ls\\*", folder );
    if ((dirs = FindFirstFileW( mask, &dir )) == INVALID_HANDLE_VALUE) return count;
    do
    {
        if (dir.cFileName[0] == '.' || !(dir.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
        swprintf( mask, MAX_PATH, L"%ls\\%ls\\*.jpg", folder, dir.cFileName );
        if ((files = FindFirstFileW( mask, &file )) == INVALID_HANDLE_VALUE) continue;
        do
        {
            bool there = false;

            if (count >= max) break;
            swprintf( paths[count], MAX_PATH, L"%ls\\%ls\\%ls", folder, dir.cFileName, file.cFileName );
            for (int i = 0; i < count; i++) if (!_wcsicmp( paths[i], paths[count] )) there = true;
            if (!there) count++;
        } while (FindNextFileW( files, &file ));
        FindClose( files );
    } while (FindNextFileW( dirs, &dir ));
    FindClose( dirs );
    return count;
}

static void remember( const WCHAR *path )
{
    static WCHAR list[6][MAX_PATH];
    WCHAR name[32];
    int count = 1;

    wcsncpy( list[0], path, MAX_PATH - 1 );
    for (int i = 0; i < 5 && count < 5; i++)
    {
        swprintf( name, 32, L"BackgroundHistoryPath%d", i );
        if (reg_text( HKEY_CURRENT_USER, WALLPAPERS_KEY, name, list[count], MAX_PATH ) && _wcsicmp( list[count], path )) count++;
    }
    for (int i = 0; i < count; i++)
    {
        swprintf( name, 32, L"BackgroundHistoryPath%d", i );
        reg_text_set( WALLPAPERS_KEY, name, list[i] );
    }
}

void wallpaper_set( const WCHAR *path, int fit )
{
    static const WCHAR *const styles[FIT_COUNT] = { L"10", L"6", L"2", L"0", L"0" };
    WCHAR current[MAX_PATH];

    if (!path)
    {
        if (!wallpaper_current( current )) return;
        path = current;
    }
    reg_text_set( DESKTOP_KEY, L"WallpaperStyle", styles[fit] );
    reg_text_set( DESKTOP_KEY, L"TileWallpaper", fit == FIT_TILE ? L"1" : L"0" );
    SystemParametersInfoW( SPI_SETDESKWALLPAPER, 0, (void *)path, SPIF_UPDATEINIFILE | SPIF_SENDWININICHANGE );
    reg_set( WALLPAPERS_KEY, L"BackgroundType", 0 );
    remember( path );
}

COLORREF desktop_color()
{
    return GetSysColor( COLOR_BACKGROUND );
}

void desktop_color_set( COLORREF color )
{
    INT element = COLOR_BACKGROUND;
    WCHAR value[32];

    SetSysColors( 1, &element, &color );
    swprintf( value, 32, L"%d %d %d", GetRValue( color ), GetGValue( color ), GetBValue( color ) );
    reg_text_set( L"Control Panel\\Colors", L"Background", value );
    SystemParametersInfoW( SPI_SETDESKWALLPAPER, 0, (void *)L"", SPIF_UPDATEINIFILE | SPIF_SENDWININICHANGE );
    reg_set( WALLPAPERS_KEY, L"BackgroundType", 1 );
}

/**********************************************************************
 *          The taskbar and Start
 */

DWORD tray_bits()
{
    DWORD_PTR bits = 0;

    SendMessageTimeoutW( tray(), RegisterWindowMessageW( L"ArcticTraySettings" ), 0, 0, SMTO_ABORTIFHUNG, 1000, &bits );
    return bits;
}

void tray_bits_set( DWORD bits )
{
    DWORD_PTR ret;

    SendMessageTimeoutW( tray(), RegisterWindowMessageW( L"ArcticTraySettings" ), 1, bits & ~0x400, SMTO_ABORTIFHUNG, 2000, &ret );
}

static void bar_values( DWORD *values, WCHAR *image )
{
    image[0] = 0;
    if (auto get = shell<void (WINAPI *)( DWORD *, WCHAR *, UINT )>( "ArcticTaskbarButtonsGet" )) get( values, image, MAX_PATH );
}

DWORD bar_get( int which )
{
    DWORD values[3] = { 1, 1, 0 };
    WCHAR picture[MAX_PATH];

    bar_values( values, picture );
    return values[which];
}

void bar_set( int which, DWORD value )
{
    DWORD values[3] = { 1, 1, 0 };
    WCHAR picture[MAX_PATH];

    bar_values( values, picture );
    values[which] = value;
    if (auto set = shell<void (WINAPI *)( HWND, const DWORD *, const WCHAR * )>( "ArcticTaskbarButtonsSet" )) set( tray(), values, picture );
}

int search_mode()
{
    DWORD mode = reg_get( SEARCH_KEY, L"SearchboxTaskbarMode", 2 );

    return mode > 3 ? 2 : mode;
}

void search_mode_set( int mode )
{
    reg_set( SEARCH_KEY, L"SearchboxTaskbarMode", mode );
    shell_message( L"ArcticWidgetChanged" );
}

bool task_view_get()
{
    return reg_get( ADVANCED_KEY, L"ShowTaskViewButton", 1 );
}

void task_view_set( bool on )
{
    reg_set( ADVANCED_KEY, L"ShowTaskViewButton", on );
    shell_message( L"ArcticWidgetChanged" );
}

static const WCHAR *const start_names[] = { L"Layout", L"RecentlyAdded", L"RecentItems" };

DWORD start_get( int which )
{
    return reg_get( START_KEY, start_names[which], 1 );
}

void start_set( int which, DWORD value )
{
    reg_set( START_KEY, start_names[which], value );
}

/**********************************************************************
 *          The display
 */

const int scale_steps[12] = { 100, 125, 150, 175, 200, 225, 250, 300, 350, 400, 450, 500 };

struct ScaleInfo
{
    DISPLAYCONFIG_DEVICE_INFO_HEADER header;
    INT32 values[3];
};

static bool scale_call( int type, ScaleInfo *info, int size )
{
    DISPLAYCONFIG_PATH_INFO paths[4];
    DISPLAYCONFIG_MODE_INFO modes[8];
    UINT32 path_count = 4, mode_count = 8;

    if (QueryDisplayConfig( QDC_ONLY_ACTIVE_PATHS, &path_count, paths, &mode_count, modes, nullptr ) || !path_count) return false;
    info->header.type = (DISPLAYCONFIG_DEVICE_INFO_TYPE)type;
    info->header.size = size;
    info->header.adapterId = paths[0].sourceInfo.adapterId;
    info->header.id = paths[0].sourceInfo.id;
    return !(type == -3 ? DisplayConfigGetDeviceInfo( &info->header ) : DisplayConfigSetDeviceInfo( &info->header ));
}

/* steps of scale_steps; the lowest is 100 %, and 0 from it is the one recommended */
bool scale_get( int *lowest, int *current, int *highest )
{
    ScaleInfo info = {};

    if (!scale_call( -3, &info, sizeof(info) )) return false;
    *lowest = info.values[0];
    *current = info.values[1];
    *highest = info.values[2];
    return true;
}

void scale_set( int step )
{
    ScaleInfo info = {};

    info.values[0] = step;
    scale_call( -4, &info, sizeof(info.header) + sizeof(INT32) );
}

/**********************************************************************
 *          About
 */

void about_text( int line_, WCHAR *out, int size )
{
    static const WCHAR nt[] = L"Software\\Microsoft\\Windows NT\\CurrentVersion";
    WCHAR value[128] = L"", more[128] = L"";
    ULARGE_INTEGER available, total;
    MEMORYSTATUSEX memory = { sizeof(memory) };
    DWORD count = size;

    out[0] = 0;
    switch (line_)
    {
    case ABOUT_NAME:
        /* Android calls every phone localhost */
        GetComputerNameExW( ComputerNamePhysicalDnsHostname, out, &count );
        if (!_wcsicmp( out, L"localhost" ) && !GetEnvironmentVariableW( L"ARCTIC_MODEL", out, size )) wcsncpy( out, L"localhost", size );
        break;
    case ABOUT_MODEL: GetEnvironmentVariableW( L"ARCTIC_MODEL", out, size ); break;
    case ABOUT_CPU:
        reg_text( HKEY_LOCAL_MACHINE, L"Hardware\\Description\\System\\CentralProcessor\\0", L"ProcessorNameString", value, 128 );
        GetEnvironmentVariableW( L"ARCTIC_SOC", more, 128 );
        swprintf( out, size, L"%ls", more[0] ? more : value );
        break;
    case ABOUT_MEMORY:
        GlobalMemoryStatusEx( &memory );
        swprintf( out, size, T( "%.1f ГБ", "%.1f GB" ), memory.ullTotalPhys / 1073741824.0 );
        break;
    case ABOUT_DISK:
        if (GetDiskFreeSpaceExW( L"C:\\", &available, &total, nullptr ))
            swprintf( out, size, T( "%.1f ГБ вільно з %.0f ГБ", "%.1f GB free of %.0f GB" ), available.QuadPart / 1073741824.0, total.QuadPart / 1073741824.0 );
        break;
    case ABOUT_TYPE: wcsncpy( out, T( "64-розрядна операційна система, процесор на базі ARM", "64-bit operating system, ARM-based processor" ), size ); break;
    case ABOUT_EDITION:
        reg_text( HKEY_LOCAL_MACHINE, nt, L"ProductName", value, 128 );
        wcsncpy( out, wcsncmp( value, L"Microsoft ", 10 ) ? value : value + 10, size );
        break;
    case ABOUT_VERSION: if (!reg_text( HKEY_LOCAL_MACHINE, nt, L"DisplayVersion", out, size )) wcsncpy( out, L"21H2", size ); break;
    case ABOUT_BUILD:
        reg_text( HKEY_LOCAL_MACHINE, nt, L"CurrentBuild", value, 128 );
        count = sizeof(DWORD);
        {
            DWORD ubr = 0;
            RegGetValueW( HKEY_LOCAL_MACHINE, nt, L"UBR", RRF_RT_REG_DWORD, nullptr, &ubr, &count );
            swprintf( out, size, L"%ls.%lu", value, ubr );
        }
        break;
    }
}
