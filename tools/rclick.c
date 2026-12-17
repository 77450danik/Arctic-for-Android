/* rclick x y: a right click there, for tests */
#include <windows.h>
#include <stdlib.h>
int main( int argc, char **argv )
{
    SetProcessDPIAware();
    if (argc < 3) return 1;
    SetCursorPos( atoi( argv[1] ), atoi( argv[2] ) );
    mouse_event( MOUSEEVENTF_RIGHTDOWN, 0, 0, 0, 0 );
    Sleep( 60 );
    mouse_event( MOUSEEVENTF_RIGHTUP, 0, 0, 0, 0 );
    return 0;
}
