/* Start-up code of explorer.exe */
#define ARCTIC_EXE
#include "startup.c"

extern int WINAPI wWinMain( HINSTANCE instance, HINSTANCE previous, LPWSTR cmdline, int show );

void WINAPI ArcticExeStartup(void)
{
    STARTUPINFOW info = { sizeof(info) };
    WCHAR *p = GetCommandLineW();
    BOOL quoted = FALSE;

    for (; *p && (quoted || (*p != ' ' && *p != '\t')); p++) if (*p == '"') quoted = !quoted;
    while (*p == ' ' || *p == '\t') p++;
    GetStartupInfoW( &info );
    arctic_construct();
    ExitProcess( wWinMain( GetModuleHandleW( NULL ), NULL, p, (info.dwFlags & STARTF_USESHOWWINDOW) ? info.wShowWindow : SW_SHOWDEFAULT ) );
}
