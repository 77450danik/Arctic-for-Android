/*
 * Arctic desktop composition engine for Android: what the compositor
 * (android.c), the windows' effects (scene.c) and the GPU renderer (vk.c)
 * share
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 */

#ifndef __WINE_DWMCORE_COMPOSITOR_H
#define __WINE_DWMCORE_COMPOSITOR_H

#include <stdbool.h>
#include <stdint.h>
#include <android/hardware_buffer.h>

#include "windef.h"
#include "winternl.h"
#include "wine/list.h"
#include "unixlib.h"

/* What a program draws in one window: shared memory, BGRA. win32u rounds its
 * size up to 128 pixels, so as not to make it anew at every step of a resize:
 * the window is its top left part, the rest is not to be shown. */
struct surface
{
    struct surface *next;
    uint32_t        hwnd;
    int             width, height, client;
    const uint32_t *pixels;
    size_t          size;
    bool            alpha;                   /* premultiplied ARGB */
    uint32_t        opacity;                 /* of a layered window, 0-255 */
    bool            gpu_only;                /* the window draws nothing itself: see gpu_only_surface() */

    /* on the GPU: the pixels as an image */
    void           *texture;                 /* NULL if none */
    bool            texture_stale;           /* the pixels changed since the upload */
    int             stale_rect[4];           /* ... where: only that goes to the GPU */
};

/* What the GPU draws in a part of a toplevel, its own program's or another's: a Vulkan swapchain (ARCTIC_SURFACE_FRAME) */
struct external
{
    struct external *next;
    uint32_t         hwnd;                   /* 0 until its first frame */
    int              client;
    RECT             rect;                   /* in the window */
    void            *textures[16];           /* its buffers as images of the GPU, by their numbers */
    int              current;                /* the one shown, -1: none yet */
    bool             fresh;                  /* not read since the program drew it */
};

/* a rectangle in screen coordinates, fractional while it moves */
struct frect
{
    float left, top, right, bottom;
};

/* p' = p * scale + offset: where a window is drawn while it moves or zooms */
struct xform
{
    float sx, sy, tx, ty;
};

/* what is drawn outside a rounded rectangle is cut off */
struct clip
{
    struct frect rect;
    float        radius;                     /* 0: square corners, and nothing cut */
};

enum layer_mode
{
    LAYER_OPAQUE,                            /* XRGB: alpha is ignored */
    LAYER_PREMULTIPLIED,                     /* ARGB */
    LAYER_KEYED,                             /* over a backdrop: GDI pixels with no alpha count by brightness */
    LAYER_KEYED_LIGHT,                       /* ... by darkness: drawn on white, white shows the backdrop */
    LAYER_WALLPAPER_KEY,                     /* desktop shell over live wallpaper: RGB(1,2,3) is transparent */
};

/* a picture of a window: what it showed before it went, or what it shows
 * now, drawn once to be faded or zoomed as a whole */
struct window_image
{
    void    *texture;                        /* on the GPU */
    int      width, height;
};

enum animation
{
    ANIM_NONE,
    ANIM_OPEN,                               /* a window with a caption appears */
    ANIM_CLOSE,                              /* ... and goes */
    ANIM_MINIMIZE,                           /* to its taskbar button */
    ANIM_RESTORE,                            /* back from it */
    ANIM_MORPH,                              /* maximized or restored: from one rectangle to another */
    ANIM_POPUP_IN,                           /* a menu, a tooltip, a flyout */
    ANIM_POPUP_OUT,
    ANIM_SLIDE_IN,                           /* up from below, the Start menu */
    ANIM_SLIDE_OUT,
    ANIM_FADE_IN,
    ANIM_FADE_OUT,
    ANIM_START10_IN,                         /* Windows 10's Start menu */
    ANIM_START10_OUT,
    ANIM_START11_IN,                         /* Windows 11's Start menu, and its widgets from the left */
    ANIM_START11_OUT,
};

/* what the compositor keeps of a Win32 window between lists */
struct window_state
{
    struct list         link;
    uint32_t            hwnd;
    uint32_t            list_serial;         /* of the last list it was in */
    uint64_t            anim_created;        /* µs: an animation waits for the window's first frame */
    struct dwm_window   last;                /* as it was last listed */
    bool                listed;              /* in the list now */
    bool                shown;               /* visible and not minimized, last time */
    struct arctic_dwm_window attr;           /* from dwmapi */
    bool                has_attr;

    enum animation      anim;
    uint64_t            anim_start;          /* µs */
    uint32_t            anim_duration;       /* µs */
    struct frect        anim_from, anim_to;  /* the window rectangle, animated */
    float               alpha_from, alpha_to;
    bool                ghost;               /* drawn from the snapshot: the window itself is gone */
    uint64_t            maximize_time;       /* µs: WS_MAXIMIZE came or went; the new rectangle follows */
    struct frect        maximize_from;       /* the rectangle it had then */

    struct window_image snapshot;            /* the last thing it showed, at its size */
    RECT                snapshot_rect;       /* where it showed it */
    bool                snapshot_valid;
    uint64_t            snapshot_time;       /* µs: when a frame of another size last took it */
    struct window_image scratch;            /* what it shows now, while it animates */
};

/* android.c */
extern struct dwm_window       *windows;     /* from wineserver, topmost first */
extern uint32_t                 window_count;
extern struct arctic_dwm_entry *attributes;  /* from dwmapi */
extern uint32_t                 attribute_count;
extern uint32_t                 background;  /* XRGB */
extern uint32_t                 shadow_style;  /* of the visual style: 1 Windows 11's */
extern uint32_t                 menu_light;  /* the menus' colour is light */
extern int                      screen_width, screen_height;
extern int                      cursor_x, cursor_y;
uint64_t now_us(void);
struct surface *find_surface( uint32_t hwnd );
extern struct external *externals;
void external_released( int client, uint32_t number );  /* the GPU reads that buffer no more */

/* scene.c: how each window is drawn this frame */
struct window_draw
{
    const struct dwm_window *w;
    struct window_state     *ws;             /* NULL for a window without effects */
    struct xform             xform;          /* from where wineserver has it to where it is drawn */
    struct frect             shown;          /* the window rectangle as drawn */
    float                    opacity;
    struct clip              clip;
    bool                     from_snapshot;  /* the window is gone: its snapshot stands in */
    bool                     decorated;      /* a shadow under it and a thin outline, as Windows 11 draws */
    bool                     preview;        /* not a window: where a dragged window would snap */
    float                    live_opacity;   /* drawn from its snapshot, the live window fades in over it */
    struct xform             live_xform;
    bool                     backdrop;       /* blurred or tinted behind it */
    bool                     blur;
    bool                     grain;          /* the acrylic's */
    float                    luminosity;     /* the acrylic's luminosity opacity as Windows 11's materials
                                                give it; 0: worked out from the tint, as AcrylicBrush does */
    uint32_t                 strength;       /* of the blur, 1-100; 0 for the default */
    uint32_t                 tint;           /* 0xAARRGGBB, straight alpha */
    float                    content_alpha;  /* of what the window draws, over its backdrop */
    float                    backdrop_fade;  /* how far the backdrop alone has faded, 0-1 (DWMWA_ARCTIC_BACKDROP_FADE) */
    uint32_t                 edge;           /* the taskbar's edge line, 0xAABBGGRR, 0 Windows 11's (DWMWA_ARCTIC_EDGE) */
    uint32_t                 caption;        /* the backdrop is behind these rows from the window's top alone,
                                                its title bar (DWMWA_ARCTIC_CAPTION); 0: behind all of it */
    uint32_t                 wallpaper;      /* DWMWA_ARCTIC_WALLPAPER */
    enum layer_mode          (*mode)( const struct surface *s, const struct window_draw *draw );
};


/* thumbnails drawn in a window */
struct thumbnail_draw
{
    const struct dwm_window *source;
    struct window_state     *source_state;
    struct frect             dest;           /* screen coordinates */
    RECT                     source_rect;    /* of the source window, relative to its window rect */
    float                    opacity;
    float                    radius;         /* of its corners, in the shell's rounded flyouts */
    bool                     from_snapshot;  /* minimized or hidden: what it showed last */
};

extern bool     animating;                  /* frames keep coming until every animation ends */
extern uint64_t frame_clock;                /* µs: when the frame composed now is seen; animations move by it */
uint32_t scene_windows( struct window_draw *draws, uint32_t max );  /* bottom to top */
void     scene_static_draw( struct window_draw *draw, const struct dwm_window *w, struct window_state *ws );
uint32_t scene_thumbnails( const struct window_draw *draw, struct thumbnail_draw *thumbs, uint32_t max );
bool     scene_animate( uint64_t now );     /* ends what ended; true while some animation runs */
void     scene_set_windows( const struct dwm_set_windows_params *params );  /* the new list is in windows */
void     scene_set_attributes( void );      /* the new rows are in attributes */
void     scene_keep_last_frame( const struct surface *s, int width, int height );  /* before another size, 0: none */

/* vk.c */
bool gpu_start(void);                       /* composition on the GPU from now on */
bool gpu_active(void);
bool gpu_set_screen( int index, AHardwareBuffer *buffer, int width, int height );  /* an image the application shows */
bool gpu_render( int index, int *fence );   /* the desktop into it; *fence signals once it is drawn, -1: it is */
void gpu_surface_gone( struct surface *s );
void *gpu_import( AHardwareBuffer *buffer, bool bgra );        /* a program's buffer as an image; NULL if it cannot be */
void gpu_import_free( void *texture );
void gpu_release( int client, uint32_t number );    /* external_released() once no frame reads it */
void gpu_forget_client( int client );
void gpu_image_free( struct window_image *image );
bool gpu_snapshot( struct window_state *ws, const struct dwm_window *w );
bool gpu_capture( int x, int y, int width, int height, uint32_t *pixels );

#endif
