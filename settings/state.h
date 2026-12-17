/* Settings: what the pages read and set. Every change shows at once and is kept where Windows keeps it. */
#pragma once
#include "draw.h"

bool ukrainian();
#define T( uk, en ) (ukrainian() ? L##uk : L##en)

/* modes: the colours of Windows and of programs */
void modes_get( bool *system_light, bool *apps_light );
void modes_set( bool system_light, bool apps_light );
bool transparency_get();
void transparency_set( bool on );

/* the desktop's background */
enum Fit { FIT_FILL, FIT_FIT, FIT_STRETCH, FIT_TILE, FIT_CENTER, FIT_COUNT };
bool     wallpaper_is_picture();
bool     wallpaper_current( WCHAR *path );
void     wallpaper_set( const WCHAR *path, int fit );  /* NULL: only how it lies */
int      wallpaper_fit();
int      wallpaper_recent( WCHAR paths[][MAX_PATH], int max );
COLORREF desktop_color();
void     desktop_color_set( COLORREF color );

/* the taskbar */
enum { TRAY_AUTOHIDE = 0x2, TRAY_COMBINE = 0x30, TRAY_SECONDS = 0x80, TRAY_DESKTOP = 0x200 };
DWORD tray_bits();
void  tray_bits_set( DWORD bits );
enum { BAR_STYLE, BAR_CENTER, BAR_WIDGETS };
DWORD bar_get( int which );
void  bar_set( int which, DWORD value );
int   search_mode();
void  search_mode_set( int mode );
bool  task_view_get();
void  task_view_set( bool on );

/* Start */
enum { START_LAYOUT, START_ADDED, START_RECENT };
DWORD start_get( int which );
void  start_set( int which, DWORD value );

/* the display: its scale in steps of scale_steps from the recommended one */
extern const int scale_steps[12];
bool scale_get( int *lowest, int *current, int *highest );
void scale_set( int step );

void about_text( int line, WCHAR *out, int size );
enum { ABOUT_NAME, ABOUT_MODEL, ABOUT_CPU, ABOUT_MEMORY, ABOUT_DISK, ABOUT_TYPE, ABOUT_EDITION, ABOUT_VERSION, ABOUT_BUILD };
