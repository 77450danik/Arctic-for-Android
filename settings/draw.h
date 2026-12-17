/* Settings: drawing into a 32-bit picture, with the smooth edges GDI has not */
#pragma once
#include <windows.h>
#include <windowsx.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <wchar.h>

struct Picture
{
    HDC       dc = nullptr;
    HBITMAP   bitmap = nullptr;
    uint32_t *pixels = nullptr;
    int       width = 0, height = 0;

    bool create( int w, int h );
    void destroy();
};

typedef uint32_t Color;  /* 0xAARRGGBB, not premultiplied */

extern float scale;      /* of the monitor: 1 at 96 dpi */
static inline int min( int a, int b ) { return a < b ? a : b; }
static inline int max( int a, int b ) { return a > b ? a : b; }
static inline int px( float v ) { return (int)floorf( v * scale + 0.5f ); }

/* all in pixels of the picture */
void fill( Picture &p, const RECT &r, Color c );
void round_rect( Picture &p, float left, float top, float right, float bottom, float radius, Color c );
void round_frame( Picture &p, float left, float top, float right, float bottom, float radius, float width, Color c );
void line( Picture &p, float x0, float y0, float x1, float y1, float width, Color c );
void circle( Picture &p, float x, float y, float radius, Color c );
void ring( Picture &p, float x, float y, float radius, float width, Color c );
/* a picture over the rectangle with rounded corners */
void image( Picture &p, const Picture &from, float left, float top, float right, float bottom, float radius );

enum Font { F_CAPTION, F_BODY, F_STRONG, F_SUBTITLE, F_TITLE, F_COUNT };
void fonts_create();
int  text_width( const WCHAR *text, Font font );
int  text_height( const WCHAR *text, Font font, int width );
void text( Picture &p, const WCHAR *string, RECT r, Font font, Color c, UINT format = DT_LEFT | DT_VCENTER | DT_SINGLELINE );

/* a file of any format WIC reads, averaged down so that it covers width x height */
bool load_image( const WCHAR *path, int width, int height, Picture &out );
/* the wallpaper blurred and tinted: what Windows 11 calls Mica */
void make_mica( const WCHAR *wallpaper, Color flat, Color tint, Picture &out );
