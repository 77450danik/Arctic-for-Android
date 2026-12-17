#define _WIN32_WINNT 0x0a00
#include <winsock2.h>
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <wchar.h>
#include <wctype.h>

extern int argc;
extern WCHAR **argv;

void  out( const WCHAR *format, ... );
BOOL  option( const WCHAR *arg, const WCHAR *name, const WCHAR **value );
void  join( WCHAR *path, const WCHAR *dir, const WCHAR *name );
BOOL  wild( const WCHAR *mask, const WCHAR *name );
BOOL  dots( const WCHAR *name );
char *read_handle( HANDLE in, DWORD *size );
char *read_file( const WCHAR *path, DWORD *size );

int cmd_findstr(void);
int cmd_robocopy(void);
