/* wintree.exe [class]: the windows under a toplevel window (the taskbar), topmost first */
#include <windows.h>
#include <stdio.h>
static void show( HWND h, int depth )
{
    WCHAR class[64], text[64] = L""; RECT r;
    GetClassNameW( h, class, 64 ); InternalGetWindowText( h, text, 64 ); GetWindowRect( h, &r );
    printf( "%*s%p %ls \"%ls\" %ld,%ld %ldx%ld%s style %08lx ex %08lx\n", depth * 2, "", h, class, text, r.left, r.top, r.right - r.left,
            r.bottom - r.top, IsWindowVisible( h ) ? "" : " HIDDEN", GetWindowLongW( h, GWL_STYLE ), GetWindowLongW( h, GWL_EXSTYLE ) );
    for (HWND c = GetWindow( h, GW_CHILD ); c; c = GetWindow( c, GW_HWNDNEXT )) show( c, depth + 1 );
}
int wmain( int argc, WCHAR **argv )
{
    if (argc > 1 && !wcscmp( argv[1], L"*" )) { for (HWND h = GetTopWindow( 0 ); h; h = GetWindow( h, GW_HWNDNEXT )) if (IsWindowVisible( h )) show( h, 0 ); return 0; }
    HWND h = FindWindowW( argc > 1 ? argv[1] : L"Shell_TrayWnd", NULL );
    if (h) show( h, 0 ); else puts( "no such window" );
    return 0;
}
