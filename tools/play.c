/* play.exe file.wav [times]: plays it, for tests of the volume (log.tag.ArcticSound VERBOSE shows how loud it is) */
#include <windows.h>
#include <mmsystem.h>
#include <stdlib.h>
#include <wchar.h>
int wmain( int argc, WCHAR **argv )
{
    for (int i = 0; argc > 1 && i < (argc > 2 ? _wtoi( argv[2] ) : 1); i++) PlaySoundW( argv[1], NULL, SND_FILENAME | SND_SYNC );
    return 0;
}
