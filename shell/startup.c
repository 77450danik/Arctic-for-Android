/* Start-up code of the shell's DLLs, with what C++ needs from a runtime */
#include <stdarg.h>
#include <windef.h>
#include <winbase.h>
#include <winuser.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <malloc.h>

typedef void (*function)(void);
extern function __CTOR_LIST__[];
extern BOOL WINAPI DllMain( HINSTANCE instance, DWORD reason, LPVOID reserved );

static function *exits;
static unsigned int exit_count, exit_room;

int atexit( function f )
{
    if (exit_count == exit_room)
    {
        function *grown = realloc( exits, (exit_room + 64) * sizeof(*exits) );
        if (!grown) return 1;
        exits = grown;
        exit_room += 64;
    }
    exits[exit_count++] = f;
    return 0;
}

void arctic_construct(void)
{
    unsigned int count = 0;
    while (__CTOR_LIST__[count + 1]) count++;
    while (count) __CTOR_LIST__[count--]();
}

#ifndef ARCTIC_EXE
BOOL WINAPI ArcticDllStartup( HINSTANCE instance, DWORD reason, LPVOID reserved )
{
    BOOL ret;

    if (reason == DLL_PROCESS_ATTACH) arctic_construct();
    ret = DllMain( instance, reason, reserved );
    if (reason == DLL_PROCESS_DETACH && !reserved) while (exit_count) exits[--exit_count]();
    return ret;
}
#endif

/* the names the C++ compiler gives operator new and delete, size_t being unsigned long long (unsigned int in 32 bits) */
#ifdef __i386__
#define _Znwy _Znwj  /* SIZED */
#define _Znay _Znaj
#define _ZnwyRKSt9nothrow_t _ZnwjRKSt9nothrow_t
#define _ZnayRKSt9nothrow_t _ZnajRKSt9nothrow_t
#define _ZdlPvy _ZdlPvj
#define _ZdaPvy _ZdaPvj
#endif
__attribute__((weak)) void *_Znwy( size_t size ) { return malloc( size ? size : 1 ); }
__attribute__((weak)) void *_Znay( size_t size ) { return malloc( size ? size : 1 ); }
__attribute__((weak)) void *_ZnwyRKSt9nothrow_t( size_t size, const void *tag ) { return malloc( size ? size : 1 ); }
__attribute__((weak)) void *_ZnayRKSt9nothrow_t( size_t size, const void *tag ) { return malloc( size ? size : 1 ); }
__attribute__((weak)) void _ZdlPv( void *p ) { free( p ); }
__attribute__((weak)) void _ZdaPv( void *p ) { free( p ); }
__attribute__((weak)) void _ZdlPvy( void *p, size_t size ) { free( p ); }
__attribute__((weak)) void _ZdaPvy( void *p, size_t size ) { free( p ); }
const char _ZSt7nothrow;
void __cxa_pure_virtual(void) { RaiseException( 0xc0000025, EXCEPTION_NONCONTINUABLE, 0, NULL ); }
void __main(void) {}

void *_recalloc( void *p, size_t count, size_t size )
{
    size_t old = p ? _msize( p ) : 0, now = count * size;
    char *ret = realloc( p, now );

    if (ret && now > old) memset( ret + old, 0, now - old );
    return ret;
}
wchar_t *wcsdup( const wchar_t *s ) { return _wcsdup( s ); }
int isblank( int c ) { return c == ' ' || c == '\t'; }
