/*
 * Arctic desktop composition engine: composition for Android
 *
 * Programs hand over their windows as shared memory (wine/arctic_surface.h).
 * Frames are drawn on the GPU (vk.c) into AHardwareBuffers that the Android
 * application shows. Without a Vulkan driver that takes them, the frame is
 * composed in RAM, only where something changed, and copied into the buffer;
 * there are no blur, shadows or animations then.
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 */

#if 0
#pragma makedep unix
#endif

#include "config.h"

#include <poll.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <time.h>
#include <android/hardware_buffer.h>

#include "ntstatus.h"
#define WIN32_NO_STATUS
#include "windef.h"
#include "winbase.h"
#include "winternl.h"
#include "winuser.h"
#include "wine/debug.h"
#include "wine/arctic_surface.h"

#include "compositor.h"

WINE_DEFAULT_DEBUG_CHANNEL(dwm);

struct buffer
{
    AHardwareBuffer *handle;
    uint32_t         stride;   /* pixels */
    bool             busy;     /* the screen has it */
    RECT             stale;    /* what changed since it was drawn */
};

static struct arctic_display_info display = { 1920, 1080, 60000, 96 };
static struct arctic_dwm_timing *timing;
static struct surface *surfaces;
static struct buffer buffers[ARCTIC_HOST_BUFFERS];
struct dwm_window *windows;
struct arctic_dwm_entry *attributes;
uint32_t window_count, attribute_count, background, shadow_style, menu_light;
int screen_width, screen_height, cursor_x, cursor_y;
static uint32_t snap_window, *frame;
static RECT damage, snap_rect;  /* damage: of the frame in RAM; on the GPU a frame is drawn whole */
static uint32_t events;  /* DWM_EVENT_*, for the PE side */
static bool buffers_for_gpu, starved;  /* starved: a frame waits for a buffer */
static int listener = -1, host = -1, clients[512], client_count;
static uint64_t next_tick, last_host_try;

uint64_t now_us(void)
{
    struct timespec ts;

    clock_gettime( CLOCK_MONOTONIC, &ts );
    return ts.tv_sec * 1000000ull + ts.tv_nsec / 1000;
}

static RECT make_rect( int left, int top, int right, int bottom )
{
    RECT r = { left, top, right, bottom };
    return r;
}

static bool empty( const RECT *r ) { return r->right <= r->left || r->bottom <= r->top; }

static void add_rect( RECT *to, const RECT *r )
{
    if (empty( r )) return;
    if (empty( to )) { *to = *r; return; }
    to->left = min( to->left, r->left );
    to->top = min( to->top, r->top );
    to->right = max( to->right, r->right );
    to->bottom = max( to->bottom, r->bottom );
}

static bool clip_rect( RECT *r, const RECT *to )
{
    r->left = max( r->left, to->left );
    r->top = max( r->top, to->top );
    r->right = min( r->right, to->right );
    r->bottom = min( r->bottom, to->bottom );
    return !empty( r );
}

static void damage_rect( RECT r )
{
    RECT screen = make_rect( 0, 0, display.width, display.height );
    if (clip_rect( &r, &screen )) add_rect( &damage, &r );
}

static void damage_all(void)
{
    damage = make_rect( 0, 0, display.width, display.height );
}

static RECT window_rect( const struct dwm_window *w )
{
    return make_rect( w->left, w->top, w->right, w->bottom );
}

struct surface *find_surface( uint32_t hwnd )
{
    for (struct surface *s = surfaces; s; s = s->next) if (s->hwnd == hwnd) return s;
    return NULL;
}

static const struct dwm_window *find_window( uint32_t hwnd )
{
    for (uint32_t i = 0; i < window_count; i++) if (windows[i].hwnd == hwnd) return &windows[i];
    return NULL;
}

static const struct arctic_dwm_window *window_attributes( uint32_t hwnd )
{
    for (uint32_t i = 0; i < attribute_count; i++)
        if (attributes[i].type == ARCTIC_DWM_WINDOW && attributes[i].hwnd == hwnd) return &attributes[i].u.window;
    return NULL;
}

static bool is_shown( const struct dwm_window *w, const struct arctic_dwm_window *attr )
{
    return (w->style & WS_VISIBLE) && !(w->style & WS_MINIMIZE) && !(attr && attr->cloaked);
}

/**********************************************************************
 *          Pixels
 */

/* premultiplied ARGB over an opaque pixel */
static inline uint32_t over( uint32_t src, uint32_t dst )
{
    uint32_t a = 255 - (src >> 24), rb, g;

    rb = (dst & 0xff00ff) * a + 0x800080;
    rb = ((rb + ((rb >> 8) & 0xff00ff)) >> 8) & 0xff00ff;
    g = ((dst >> 8) & 0xff) * a + 0x80;
    g = ((g + (g >> 8)) >> 8) & 0xff;
    return (src + (rb | (g << 8))) | 0xff000000;
}

static inline uint32_t scaled( uint32_t p, uint32_t alpha )  /* 0-255 */
{
    uint32_t ag = ((p >> 8) & 0xff00ff) * alpha + 0x800080, rb = (p & 0xff00ff) * alpha + 0x800080;

    ag = (ag + ((ag >> 8) & 0xff00ff)) & 0xff00ff00;
    rb = ((rb + ((rb >> 8) & 0xff00ff)) >> 8) & 0xff00ff;
    return ag | rb;
}

/* a GDI pixel over a backdrop, as compositor.c of the PC has it: without
 * alpha of its own it counts by its brightness, or, drawn dark on white, by
 * its darkness */
static uint32_t keyed( uint32_t p, bool light )
{
    uint32_t a = p >> 24, r = (p >> 16) & 0xff, g = (p >> 8) & 0xff, b = p & 0xff, white;

    if (!light)
    {
        if (!a) a = max( r, max( g, b ) );
        return (a << 24) | (min( r, a ) << 16) | (min( g, a ) << 8) | min( b, a );
    }
    if (!a) a = 255 - min( r, min( g, b ) );
    white = 255 - a;
    r = r > white ? r - white : 0;
    g = g > white ? g - white : 0;
    b = b > white ? b - white : 0;
    return (a << 24) | (min( r, a ) << 16) | (min( g, a ) << 8) | min( b, a );
}

struct effects
{
    bool     backdrop, light;
    uint32_t tint;       /* premultiplied */
    int      caption;    /* rows from the top the backdrop covers, 0 for all */
    int      radius;
};

static bool accent_tint( uint32_t accent, uint32_t c, uint32_t *tint )
{
    uint32_t a = c >> 24;
    bool light = (c & 0xff) * 299 + ((c >> 8) & 0xff) * 587 + ((c >> 16) & 0xff) * 114 >= 128000;

    switch (accent)
    {
    /* no blur in RAM: the tint covers as much as the luminosity would */
    case ARCTIC_ACCENT_WIN11_ACRYLIC_BASE:
    case ARCTIC_ACCENT_WIN11_ACRYLIC_DEFAULT:      a = light ? 226 : 240; break;
    case ARCTIC_ACCENT_ENABLE_ACRYLICBLURBEHIND:
    case ARCTIC_ACCENT_ENABLE_BLURBEHIND:          a = max( a, 200 ); break;
    case ARCTIC_ACCENT_ENABLE_TRANSPARENTGRADIENT: break;
    case ARCTIC_ACCENT_ENABLE_GRADIENT:            a = 255; break;
    default: return false;
    }
    *tint = scaled( 0xff000000 | ((c & 0xff) << 16) | (c & 0xff00) | ((c >> 16) & 0xff), a );
    return true;
}

static void window_effects( const struct dwm_window *w, const struct arctic_dwm_window *attr, struct effects *fx )
{
    uint32_t scale = w->raw_dpi ? w->raw_dpi : 96, corner = attr ? attr->corner : 0;
    bool full = w->left <= 0 && w->top <= 0 && w->right >= display.width && w->bottom >= display.height;

    memset( fx, 0, sizeof(*fx) );
    if (corner & 0x100) fx->radius = (corner & 0xff) * scale / 96;
    else if (corner != 1 && !full && !(w->style & WS_MAXIMIZE) && shadow_style)
    {
        if (w->class_atom == 0x8000 || corner == 3) fx->radius = 4 * scale / 96;
        else if (corner == 2 || (w->style & (WS_CAPTION | WS_THICKFRAME)) == (WS_CAPTION | WS_THICKFRAME))
            fx->radius = 8 * scale / 96;
    }
    if (shadow_style && w->class_atom == 0x8000)
    {
        fx->backdrop = true;
        fx->light = menu_light;
        fx->tint = menu_light ? scaled( 0xfff2f2f2, 0xf0 ) : scaled( 0xff1c1c1c, 0xf0 );
        return;
    }
    if (!attr) return;
    fx->light = attr->light;
    if ((fx->backdrop = accent_tint( attr->accent, attr->accent_color, &fx->tint ))) return;
    if (!attr->caption.height || !accent_tint( attr->caption.accent, attr->caption.color, &fx->tint )) return;
    fx->backdrop = true;
    fx->light = attr->caption.light;
    fx->caption = attr->caption.height;
}

/* how much of the pixel lies inside the rounded corners, 0-255 */
static uint32_t corner_cover( const RECT *r, int radius, int x, int y )
{
    int cx = x < r->left + radius ? r->left + radius : x >= r->right - radius ? r->right - radius - 1 : x;
    int cy = y < r->top + radius ? r->top + radius : y >= r->bottom - radius ? r->bottom - radius - 1 : y;
    int dx = x - cx, dy = y - cy, d, inner = (radius - 1) * (radius - 1), outer = radius * radius;

    if (!dx || !dy) return 255;
    d = dx * dx + dy * dy;
    if (d <= inner) return 255;
    if (d >= outer) return 0;
    return 255 * (outer - d) / (outer - inner);
}

static void draw_window( const struct dwm_window *w, const struct arctic_dwm_window *attr, const RECT *clip )
{
    const struct surface *s = find_surface( w->hwnd );
    RECT rect = window_rect( w ), r = rect;
    struct effects fx;
    uint32_t opacity;

    if (!s || !s->pixels || !clip_rect( &r, clip )) return;
    r.right = min( r.right, rect.left + s->width );
    r.bottom = min( r.bottom, rect.top + s->height );
    if (empty( &r )) return;
    window_effects( w, attr, &fx );
    opacity = (w->ex_style & WS_EX_LAYERED) ? s->opacity : 255;

    for (int y = r.top; y < r.bottom; y++)
    {
        const uint32_t *src = s->pixels + (ptrdiff_t)(y - rect.top) * s->width - rect.left;
        uint32_t *dst = frame + (size_t)y * display.width;
        bool corner = fx.radius && (y < rect.top + fx.radius || y >= rect.bottom - fx.radius);
        bool back = fx.backdrop && (!fx.caption || y < rect.top + fx.caption);

        if (!corner && !back && opacity == 255)
        {
            if (!s->alpha) for (int x = r.left; x < r.right; x++) dst[x] = src[x] | 0xff000000;
            else for (int x = r.left; x < r.right; x++) dst[x] = over( src[x], dst[x] );
            continue;
        }
        for (int x = r.left; x < r.right; x++)
        {
            uint32_t cover = corner ? corner_cover( &rect, fx.radius, x, y ) : 255, p = src[x];

            if (!cover) continue;
            if (back)
            {
                dst[x] = over( cover == 255 ? fx.tint : scaled( fx.tint, cover ), dst[x] );
                if (!s->alpha) p = keyed( p, fx.light );
            }
            else if (!s->alpha) p |= 0xff000000;
            if (cover != 255) p = scaled( p, cover );
            if (opacity != 255) p = scaled( p, opacity );
            dst[x] = over( p, dst[x] );
        }
    }
}

/* DwmRegisterThumbnail: other windows drawn small in this one */
static void draw_thumbnails( const struct dwm_window *w, const RECT *clip )
{
    for (uint32_t i = 0; i < attribute_count; i++)
    {
        const struct arctic_dwm_thumbnail *t = &attributes[i].u.thumbnail;
        const struct surface *s;
        RECT dest, r, src;
        int scale = w->dpi && w->raw_dpi ? w->raw_dpi * 256 / w->dpi : 256, dw, dh;

        if (attributes[i].type != ARCTIC_DWM_THUMBNAIL || attributes[i].hwnd != w->hwnd) continue;
        if (!t->visible || !t->opacity || !(s = find_surface( t->source )) || !s->pixels) continue;
        dest = make_rect( w->client_left + t->dest_left * scale / 256, w->client_top + t->dest_top * scale / 256,
                          w->client_left + t->dest_right * scale / 256, w->client_top + t->dest_bottom * scale / 256 );
        src = make_rect( t->source_left, t->source_top, t->source_right, t->source_bottom );
        if (empty( &src )) src = make_rect( 0, 0, s->width, s->height );
        dw = dest.right - dest.left;
        dh = dest.bottom - dest.top;
        r = dest;
        if (dw <= 0 || dh <= 0 || !clip_rect( &r, clip )) continue;
        for (int y = r.top; y < r.bottom; y++)
        {
            int sy = src.top + (int64_t)(y - dest.top) * (src.bottom - src.top) / dh;

            if (sy < 0 || sy >= s->height) continue;
            for (int x = r.left; x < r.right; x++)
            {
                int sx = src.left + (int64_t)(x - dest.left) * (src.right - src.left) / dw;
                uint32_t p, *dst = &frame[(size_t)y * display.width + x];

                if (sx < 0 || sx >= s->width) continue;
                p = s->pixels[(size_t)sy * s->width + sx];
                if (!s->alpha) p |= 0xff000000;
                if (t->opacity < 255) p = scaled( p, t->opacity );
                *dst = over( p, *dst );
            }
        }
    }
}

static void compose( const RECT *clip )
{
    uint32_t first = window_count;

    /* nothing shows under a window that covers the whole part opaquely */
    for (uint32_t i = 0; i < window_count; i++)
    {
        const struct dwm_window *w = &windows[i];
        const struct arctic_dwm_window *attr = window_attributes( w->hwnd );
        const struct surface *s = find_surface( w->hwnd );
        struct effects fx;

        if (!is_shown( w, attr ) || !s || !s->pixels || s->alpha || (w->ex_style & WS_EX_LAYERED)) continue;
        if (w->left > clip->left || w->top > clip->top || w->right < clip->right || w->bottom < clip->bottom ||
            w->left + s->width < clip->right || w->top + s->height < clip->bottom) continue;
        window_effects( w, attr, &fx );
        if (fx.backdrop || fx.radius) continue;
        first = i + 1;
        break;
    }
    if (first == window_count)
        for (int y = clip->top; y < clip->bottom; y++)
            for (int x = clip->left; x < clip->right; x++) frame[(size_t)y * display.width + x] = background;

    for (uint32_t i = first; i--;)
    {
        const struct arctic_dwm_window *attr = window_attributes( windows[i].hwnd );

        if (!is_shown( &windows[i], attr )) continue;
        if (windows[i].hwnd == snap_window)  /* under the dragged window: where Aero Snap would put it */
        {
            RECT r = snap_rect;
            if (clip_rect( &r, clip ))
                for (int y = r.top; y < r.bottom; y++)
                    for (int x = r.left; x < r.right; x++)
                        frame[(size_t)y * display.width + x] = over( 0x50505050, frame[(size_t)y * display.width + x] );
        }
        draw_window( &windows[i], attr, clip );
        draw_thumbnails( &windows[i], clip );
    }
}

/**********************************************************************
 *          The screen: buffers the application shows
 */

static bool ram_frame(void)
{
    return frame || (frame = calloc( (size_t)display.width * display.height, 4 ));
}

static void host_gone(void)
{
    if (host == -1) return;
    MESSAGE( "dwm: the application's window is gone\n" );
    close( host );
    host = -1;
    for (int i = 0; i < ARCTIC_HOST_BUFFERS; i++) buffers[i].busy = false;
}

static bool alloc_buffer( struct buffer *b )
{
    const uint64_t use = gpu_active() ? AHARDWAREBUFFER_USAGE_GPU_FRAMEBUFFER : AHARDWAREBUFFER_USAGE_CPU_WRITE_OFTEN;
    AHardwareBuffer_Desc desc =
    {
        .width = display.width, .height = display.height, .layers = 1,
        .format = AHARDWAREBUFFER_FORMAT_R8G8B8X8_UNORM,
        .usage = use | AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE | AHARDWAREBUFFER_USAGE_COMPOSER_OVERLAY,
    };

    if (AHardwareBuffer_allocate( &desc, &b->handle ))
    {
        desc.usage &= ~AHARDWAREBUFFER_USAGE_COMPOSER_OVERLAY;
        if (AHardwareBuffer_allocate( &desc, &b->handle ))
        {
            ERR( "no %dx%d buffer for the screen\n", display.width, display.height );
            b->handle = NULL;
            return false;
        }
    }
    AHardwareBuffer_describe( b->handle, &desc );
    b->stride = desc.stride;
    if (gpu_active() && !gpu_set_screen( b - buffers, b->handle, display.width, display.height ))
    {
        AHardwareBuffer_release( b->handle );  /* not one the CPU writes to */
        b->handle = NULL;
        return false;
    }
    return true;
}

static bool connect_host(void)
{
    uint32_t who = ARCTIC_HOST_DWM;
    struct arctic_display_info info;
    bool resized;

    last_host_try = now_us();
    if ((host = arctic_connect( getenv( "ARCTIC_HOST_SOCKET" ) )) == -1) return false;
    if (arctic_write( host, &who, sizeof(who) ) || arctic_read( host, &info, sizeof(info) ))
    {
        host_gone();
        return false;
    }
    if (info.width <= 0 || info.height <= 0 || info.refresh <= 0 || info.dpi <= 0)
    {
        host_gone();
        return false;
    }
    resized = info.width != display.width || info.height != display.height;
    if (memcmp( &info, &display, sizeof(info) ))
    {
        display = info;
        screen_width = display.width;
        screen_height = display.height;
        events |= DWM_EVENT_HOTPLUG;
    }
    if (resized)
    {
        free( frame );
        frame = NULL;
    }
    if (resized || buffers_for_gpu != gpu_active())  /* or the GPU gave up: other buffers for the CPU */
    {
        for (int i = 0; i < ARCTIC_HOST_BUFFERS; i++)
        {
            if (buffers[i].handle) AHardwareBuffer_release( buffers[i].handle );
            buffers[i].handle = NULL;
        }
        buffers_for_gpu = gpu_active();
    }
    for (int i = 0; i < ARCTIC_HOST_BUFFERS; i++)
    {
        if ((!buffers[i].handle && !alloc_buffer( &buffers[i] )) ||
            AHardwareBuffer_sendHandleToUnixSocket( buffers[i].handle, host ))
        {
            host_gone();
            return false;
        }
        buffers[i].busy = false;
        buffers[i].stale = make_rect( 0, 0, display.width, display.height );
    }
    damage_all();
    MESSAGE( "dwm: %dx%d on the application's window\n", display.width, display.height );
    return true;
}

static void compose_damage(void)
{
    if (empty( &damage ) || !ram_frame()) return;
    compose( &damage );
    for (int i = 0; i < ARCTIC_HOST_BUFFERS; i++) add_rect( &buffers[i].stale, &damage );
    damage = make_rect( 0, 0, 0, 0 );
}

/* fence: signals once the frame is drawn, -1 if it is; it goes to the application */
static void show_buffer( struct buffer *b, int fence )
{
    struct arctic_surface_msg msg = { .type = ARCTIC_HOST_SHOW, .hwnd = b - buffers };

    b->busy = true;
    if (arctic_send_msg( host, &msg, fence )) host_gone();
    if (fence != -1) close( fence );
}

static void present_gpu(void)
{
    int fence, index;

    /* what moves is drawn where it will be when the frame is seen */
    frame_clock = now_us() + 1000000000ull / display.refresh;
    if (animating) damage_all();  /* also once after the last step */
    animating = scene_animate( frame_clock );
    if (animating) damage_all();
    if (empty( &damage )) return;
    for (index = 0; index < ARCTIC_HOST_BUFFERS; index++) if (!buffers[index].busy) break;
    if ((starved = index == ARCTIC_HOST_BUFFERS)) return;  /* drawn as soon as one comes back */

    if (gpu_render( index, &fence ))
    {
        damage = make_rect( 0, 0, 0, 0 );
        show_buffer( &buffers[index], fence );
    }
    else if (!gpu_active()) host_gone();  /* back with buffers the CPU writes to */
}

static void present(void)
{
    struct buffer *b = NULL;
    uint32_t index, *pixels;
    RECT r;

    for (index = 0; index < ARCTIC_HOST_BUFFERS; index++)
        if (!buffers[index].busy) { b = &buffers[index]; break; }
    if (!b || !ram_frame()) return;  /* the damage waits for a buffer */

    compose_damage();
    r = b->stale;
    if (AHardwareBuffer_lock( b->handle, AHARDWAREBUFFER_USAGE_CPU_WRITE_OFTEN, -1, NULL, (void **)&pixels )) return;
    for (int y = r.top; y < r.bottom; y++)
    {
        const uint32_t *src = frame + (size_t)y * display.width;
        uint32_t *dst = pixels + (size_t)y * b->stride;

        for (int x = r.left; x < r.right; x++)  /* BGRA to RGBA */
            dst[x] = (src[x] & 0xff00ff00) | ((src[x] >> 16) & 0xff) | ((src[x] & 0xff) << 16);
    }
    AHardwareBuffer_unlock( b->handle, NULL );
    b->stale = make_rect( 0, 0, 0, 0 );
    show_buffer( b, -1 );
}

static void tick(void)
{
    LARGE_INTEGER counter, frequency;

    if (!timing) return;
    NtQueryPerformanceCounter( &counter, &frequency );
    InterlockedIncrement( &timing->seq );
    timing->version = 1;
    timing->vblank = counter.QuadPart;
    timing->period = frequency.QuadPart * 1000 / display.refresh;
    timing->count++;
    InterlockedIncrement( &timing->seq );
}

/**********************************************************************
 *          Programs
 */

static void damage_surface( const struct surface *s, RECT r )
{
    const struct dwm_window *w = find_window( s->hwnd );

    if (w && is_shown( w, window_attributes( w->hwnd ) )) damage_rect( make_rect( r.left + w->left, r.top + w->top, r.right + w->left, r.bottom + w->top ) );
    for (uint32_t i = 0; i < attribute_count; i++)
        if (attributes[i].type == ARCTIC_DWM_THUMBNAIL && attributes[i].u.thumbnail.source == s->hwnd &&
            (w = find_window( attributes[i].hwnd ))) damage_rect( window_rect( w ) );
}

static struct surface *add_surface( uint32_t hwnd, int client )
{
    struct surface *s = calloc( 1, sizeof(*s) );

    if (!s) return NULL;
    s->hwnd = hwnd;
    s->client = client;
    s->opacity = 255;
    s->next = surfaces;
    surfaces = s;
    return s;
}

/* what the GPU has of the window's pixels is old there */
static void stale( struct surface *s, int left, int top, int right, int bottom )
{
    int *r = s->stale_rect;

    if (right <= left || bottom <= top) return;
    if (!s->texture_stale)
    {
        r[0] = left; r[1] = top; r[2] = right; r[3] = bottom;
        s->texture_stale = true;
        return;
    }
    r[0] = min( r[0], left );
    r[1] = min( r[1], top );
    r[2] = max( r[2], right );
    r[3] = max( r[3], bottom );
}

static void remove_surface( struct surface **entry )
{
    struct surface *s = *entry;

    scene_keep_last_frame( s, 0, 0 );
    damage_surface( s, make_rect( 0, 0, s->width, s->height ) );
    if (s->pixels) munmap( (void *)s->pixels, s->size );
    gpu_surface_gone( s );
    *entry = s->next;
    free( s );
}

/* what other processes draw in a window (ARCTIC_SURFACE_FOREIGN), of its size */
static struct foreign
{
    struct foreign *next;
    uint32_t        hwnd;
    int             width, height, client;
    const uint32_t *pixels;
    size_t          size;
    RECT            painted;
} *foreigners;

static void remove_foreign( struct foreign **entry )
{
    struct foreign *f = *entry;

    munmap( (void *)f->pixels, f->size );
    *entry = f->next;
    free( f );
}

static bool is_white( const struct surface *s, int x, int y )
{
    return (s->pixels[(size_t)y * s->width + x] & 0xffffff) == 0xffffff;
}

/* A browser draws nothing on the frame of its window, a few pixels at the sides and the bottom, where Windows shows
 * its own: white as the surface was made, they take the colour next to them */
static bool cover_frame( struct surface *s )
{
    const struct dwm_window *w = find_window( s->hwnd );
    int width = w ? min( w->right - w->left, s->width ) : 0, height = w ? min( w->bottom - w->top, s->height ) : 0;
    uint32_t *pixels = (uint32_t *)s->pixels;
    int left = 0, right = 0, bottom = 0;

    if (width < 64 || height < 64) return false;
    while (left < 8 && is_white( s, left, height / 4 ) && is_white( s, left, height / 2 ) && is_white( s, left, height * 3 / 4 )) left++;
    while (right < 8 && is_white( s, width - 1 - right, height / 4 ) && is_white( s, width - 1 - right, height / 2 ) &&
           is_white( s, width - 1 - right, height * 3 / 4 )) right++;
    while (bottom < 8 && is_white( s, width / 4, height - 1 - bottom ) && is_white( s, width / 2, height - 1 - bottom ) &&
           is_white( s, width * 3 / 4, height - 1 - bottom )) bottom++;
    if (left == 8) left = 0;  /* a white page */
    if (right == 8) right = 0;
    if (bottom == 8) bottom = 0;
    if (!left && !right && !bottom) return false;
    for (int y = 0; y < height - bottom; y++)
    {
        uint32_t *line = pixels + (size_t)y * s->width;

        for (int x = 0; x < left; x++) line[x] = line[left];
        for (int x = width - right; x < width; x++) line[x] = line[width - right - 1];
    }
    for (int y = height - bottom; y < height; y++)
        memcpy( pixels + (size_t)y * s->width, pixels + (size_t)(height - bottom - 1) * s->width, width * 4 );
    return true;
}

/* ... goes over what the window's own process drew there */
static void lay_foreign( struct surface *s, const struct foreign *f, RECT r )
{
    r.left = max( r.left, f->painted.left );
    r.top = max( r.top, f->painted.top );
    r.right = min( r.right, f->painted.right );
    r.bottom = min( r.bottom, f->painted.bottom );
    if (r.right <= r.left || r.bottom <= r.top || !s->pixels || s->width != f->width || s->height != f->height) return;
    for (int y = r.top; y < r.bottom; y++)
    {
        uint32_t *dst = (uint32_t *)s->pixels + (size_t)y * s->width + r.left;
        const uint32_t *src = f->pixels + (size_t)y * f->width + r.left;

        for (int x = 0; x < r.right - r.left; x++) dst[x] = src[x] | 0xff000000;
    }
    if (cover_frame( s )) r = make_rect( 0, 0, s->width, s->height );
    stale( s, r.left, r.top, r.right, r.bottom );
    damage_surface( s, r );
}

static void handle_foreign( int client, const struct arctic_surface_msg *msg, int fd )
{
    struct surface *s = find_surface( msg->hwnd );
    struct foreign **entry = &foreigners, *f;
    struct stat st;
    RECT r;

    while (*entry && ((*entry)->hwnd != msg->hwnd || (*entry)->client != client)) entry = &(*entry)->next;
    if (msg->type == ARCTIC_SURFACE_ATTACH)
    {
        size_t size = (size_t)msg->width * msg->height * 4;
        void *map;

        if (*entry) remove_foreign( entry );
        if (fd == -1 || msg->width <= 0 || msg->height <= 0 || msg->width > 16384 || msg->height > 16384) return;
        if (fstat( fd, &st ) || st.st_size < (off_t)size || !(f = calloc( 1, sizeof(*f) ))) return;
        if ((map = mmap( NULL, size, PROT_READ, MAP_SHARED, fd, 0 )) == MAP_FAILED)
        {
            free( f );
            return;
        }
        f->hwnd = msg->hwnd;
        f->client = client;
        f->width = msg->width;
        f->height = msg->height;
        f->pixels = map;
        f->size = size;
        f->next = foreigners;
        foreigners = f;
        return;
    }
    if (msg->type != ARCTIC_SURFACE_DAMAGE || !(f = *entry)) return;
    r = make_rect( max( msg->left, 0 ), max( msg->top, 0 ), min( msg->right, f->width ), min( msg->bottom, f->height ) );
    if (r.right <= r.left || r.bottom <= r.top) return;
    if (empty( &f->painted )) f->painted = r;
    else f->painted = make_rect( min( f->painted.left, r.left ), min( f->painted.top, r.top ), max( f->painted.right, r.right ), max( f->painted.bottom, r.bottom ) );
    if (s) lay_foreign( s, f, r );
}

struct external *externals;

void external_released( int client, uint32_t number )
{
    send( client, &number, sizeof(number), MSG_NOSIGNAL | MSG_DONTWAIT );
}

static void damage_external( const struct external *e )
{
    const struct dwm_window *w = find_window( e->hwnd );

    if (w) damage_rect( make_rect( w->left + e->rect.left, w->top + e->rect.top, w->left + e->rect.right, w->top + e->rect.bottom ) );
}

static void remove_external( struct external **entry )
{
    struct external *e = *entry;

    damage_external( e );
    for (int i = 0; i < ARRAY_SIZE(e->textures); i++) gpu_import_free( e->textures[i] );
    *entry = e->next;
    free( e );
}

/* A browser's menus, lists and tooltips are drawn by the GPU alone: the window has no pixels of its own for that to
 * lie over, so it gets clear ones */
static void gpu_only_surface( int client, uint32_t hwnd )
{
    const struct dwm_window *w = find_window( hwnd );
    struct surface *s = find_surface( hwnd );
    int width = w ? w->right - w->left : 0, height = w ? w->bottom - w->top : 0;
    size_t size = (size_t)width * height * 4;
    void *map;

    if ((s && s->pixels && (!s->gpu_only || (s->width == width && s->height == height))) ||
        width <= 0 || height <= 0 || width > 16384 || height > 16384) return;
    if ((map = mmap( NULL, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0 )) == MAP_FAILED) return;
    if (!s && !(s = add_surface( hwnd, client )))
    {
        munmap( map, size );
        return;
    }
    if (s->pixels) munmap( (void *)s->pixels, s->size );
    s->pixels = map;
    s->width = width;
    s->height = height;
    s->size = size;
    s->alpha = ARCTIC_SURFACE_ALPHA;
    s->gpu_only = true;
    stale( s, 0, 0, width, height );
    damage_surface( s, make_rect( 0, 0, width, height ) );
}

static void handle_external( int client, const struct arctic_surface_msg *msg )
{
    struct external *e = externals;

    while (e && e->client != client) e = e->next;
    if (!e)
    {
        if (!(e = calloc( 1, sizeof(*e) ))) return;
        e->client = client;
        e->current = -1;
        e->next = externals;
        externals = e;
    }
    if (msg->type == ARCTIC_SURFACE_BUFFER)
    {
        AHardwareBuffer *buffer = NULL;

        if (AHardwareBuffer_recvHandleFromUnixSocket( client, &buffer ) || !buffer) return;
        if (msg->flags < ARRAY_SIZE(e->textures))
        {
            gpu_import_free( e->textures[msg->flags] );
            e->textures[msg->flags] = gpu_import( buffer, msg->pad & ARCTIC_SURFACE_BGRA );
            if (e->current == msg->flags) e->current = -1;
        }
        AHardwareBuffer_release( buffer );
        return;
    }
    if (msg->flags >= ARRAY_SIZE(e->textures)) return;
    if (!e->textures[msg->flags])
    {
        external_released( client, msg->flags );
        return;
    }
    if (e->hwnd != msg->hwnd || e->rect.left != msg->left || e->rect.top != msg->top ||
        e->rect.right != msg->right || e->rect.bottom != msg->bottom) damage_external( e );
    if (e->current != -1)
    {
        if (e->fresh) external_released( client, e->current );  /* no frame has read it */
        else gpu_release( client, e->current );
    }
    e->current = msg->flags;
    e->fresh = true;
    e->hwnd = msg->hwnd;
    e->rect = make_rect( msg->left, msg->top, msg->right, msg->bottom );
    gpu_only_surface( client, msg->hwnd );
    damage_external( e );
}

static void handle_message( int client, const struct arctic_surface_msg *msg, int fd )
{
    struct surface *s = find_surface( msg->hwnd );
    struct stat st;
    size_t size;
    void *map;

    if (msg->type == ARCTIC_SURFACE_BUFFER || msg->type == ARCTIC_SURFACE_FRAME)
    {
        handle_external( client, msg );
        return;
    }

    if ((msg->type == ARCTIC_SURFACE_ATTACH || msg->type == ARCTIC_SURFACE_DAMAGE) && (msg->flags & ARCTIC_SURFACE_FOREIGN))
    {
        handle_foreign( client, msg, fd );
        return;
    }
    switch (msg->type)
    {
    case ARCTIC_SURFACE_ATTACH:
        if (fd == -1 || msg->width <= 0 || msg->height <= 0 || msg->width > 16384 || msg->height > 16384) return;
        size = (size_t)msg->width * msg->height * 4;
        if (fstat( fd, &st ) || st.st_size < (off_t)size) return;
        if ((map = mmap( NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0 )) == MAP_FAILED) return;
        if (!s && !(s = add_surface( msg->hwnd, client )))
        {
            munmap( map, size );
            return;
        }
        if (s->pixels)
        {
            scene_keep_last_frame( s, msg->width, msg->height );
            damage_surface( s, make_rect( 0, 0, s->width, s->height ) );
            munmap( (void *)s->pixels, s->size );
        }
        s->client = client;
        s->gpu_only = false;
        s->pixels = map;
        s->width = msg->width;
        s->height = msg->height;
        s->size = size;
        s->alpha = msg->flags & ARCTIC_SURFACE_ALPHA;
        stale( s, 0, 0, s->width, s->height );
        damage_surface( s, make_rect( 0, 0, s->width, s->height ) );
        for (struct foreign *f = foreigners; f; f = f->next) if (f->hwnd == s->hwnd) lay_foreign( s, f, f->painted );
        break;
    case ARCTIC_SURFACE_DAMAGE:
        if (!s) break;
        stale( s, msg->left, msg->top, msg->right, msg->bottom );
        damage_surface( s, make_rect( msg->left, msg->top, msg->right, msg->bottom ) );
        for (struct foreign *f = foreigners; f; f = f->next)
            if (f->hwnd == s->hwnd) lay_foreign( s, f, make_rect( msg->left, msg->top, msg->right, msg->bottom ) );
        break;
    case ARCTIC_SURFACE_DETACH:
        if (s && s->client == client)
            for (struct foreign **e = &foreigners; *e;)
            {
                if ((*e)->hwnd == msg->hwnd) remove_foreign( e );
                else e = &(*e)->next;
            }
        for (struct surface **e = &surfaces; *e; e = &(*e)->next)
            if (*e == s) { remove_surface( e ); break; }
        break;
    case ARCTIC_SURFACE_OPACITY:  /* may come before the first picture */
        if (!s && !(s = add_surface( msg->hwnd, client ))) return;
        s->opacity = msg->flags & 0xff;
        damage_surface( s, make_rect( 0, 0, s->width, s->height ) );
        break;
    }
}

static void drop_client( int i )
{
    for (struct surface **e = &surfaces; *e;)
    {
        if ((*e)->client == clients[i]) remove_surface( e );
        else e = &(*e)->next;
    }
    for (struct external **e = &externals; *e;)
    {
        if ((*e)->client == clients[i]) remove_external( e );
        else e = &(*e)->next;
    }
    gpu_forget_client( clients[i] );
    for (struct foreign **e = &foreigners; *e;)
    {
        if ((*e)->client == clients[i]) remove_foreign( e );
        else e = &(*e)->next;
    }
    close( clients[i] );
    clients[i] = clients[--client_count];
}

/**********************************************************************
 *          Calls of the Windows side
 */

static NTSTATUS dwm_start( void *args )
{
    const struct dwm_start_params *params = args;
    struct sockaddr_un addr = { .sun_family = AF_UNIX };
    const char *path = getenv( "ARCTIC_DWM_SOCKET" );

    timing = (void *)(ULONG_PTR)params->timing;
    background = 0xff000000 | ((params->background & 0xff) << 16) | (params->background & 0xff00) |
                 ((params->background >> 16) & 0xff);

    if (!path || strlen( path ) >= sizeof(addr.sun_path)) return STATUS_INVALID_PARAMETER;
    strcpy( addr.sun_path, path );
    unlink( path );
    if ((listener = socket( AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0 )) == -1 ||
        bind( listener, (struct sockaddr *)&addr, sizeof(addr) ) || listen( listener, 64 ))
    {
        ERR( "cannot listen on %s: %s\n", path, strerror( errno ) );
        return STATUS_UNSUCCESSFUL;
    }
    screen_width = display.width;
    screen_height = display.height;
    setpriority( PRIO_PROCESS, 0, -10 );  /* this thread draws every frame: as Android's own render threads */
    gpu_start();
    for (int i = 0; i < 100 && !connect_host(); i++) usleep( 100000 );
    damage_all();
    return STATUS_SUCCESS;
}

/* Frames are taken by Android at its own beat. One given close to that moment is now in time, now late, as the
 * two clocks drift: a frame shown twice, then one skipped. The beat here is moved, a little at a time, to just
 * after Android took a frame, so that the next has nearly a whole refresh to be drawn. */
static void follow_display( uint32_t latched )
{
    const int32_t period = 1000000000 / display.refresh;
    int32_t off = (int32_t)(latched + 2000 - (uint32_t)next_tick) % period;

    if (off > period / 2) off -= period;
    if (off < -period / 2) off += period;
    next_tick += off / 8;
}

static void serve( int timeout_us )
{
    struct pollfd fds[ARRAY_SIZE(clients) + 2];
    struct timespec timeout = { timeout_us / 1000000, timeout_us % 1000000 * 1000 };
    int count = client_count, fd;

    fds[0].fd = listener;
    fds[1].fd = host;
    for (int i = 0; i < count; i++) fds[i + 2].fd = clients[i];
    for (int i = 0; i < count + 2; i++)
    {
        fds[i].events = POLLIN;
        fds[i].revents = 0;
    }
    if (ppoll( fds, count + 2, &timeout, NULL ) <= 0) return;

    for (int i = count; i--;)
    {
        struct arctic_surface_msg msg;
        int ret = 0;

        if (!fds[i + 2].revents) continue;
        for (int n = 0; n < 256 && (ret = arctic_recv_msg( clients[i], &msg, &fd )) > 0; n++)
        {
            handle_message( clients[i], &msg, fd );
            if (fd != -1) close( fd );
        }
        if (ret < 0) drop_client( i );
    }
    if (fds[0].revents && client_count < ARRAY_SIZE(clients) &&
        (fd = accept4( listener, NULL, NULL, SOCK_CLOEXEC )) != -1)
    {
        if (arctic_write( fd, &display, sizeof(display) )) close( fd );
        else clients[client_count++] = fd;
    }
    if (host != -1 && fds[1].revents)
    {
        struct arctic_host_shown shown[16];
        ssize_t size = recv( host, shown, sizeof(shown), MSG_DONTWAIT );

        if (!size || (size < 0 && errno != EAGAIN && errno != EINTR)) host_gone();
        for (int i = 0; i < size / (ssize_t)sizeof(*shown); i++)
        {
            if (shown[i].released < ARCTIC_HOST_BUFFERS) buffers[shown[i].released].busy = false;
            if (shown[i].latched) follow_display( shown[i].latched );
        }
    }
}

/* One refresh: the frame is drawn from the windows the caller has just read,
 * then programs are served until the next one is due. */
static NTSTATUS dwm_dispatch( void *args )
{
    struct dwm_dispatch_params *params = args;
    uint64_t now = now_us(), period;

    if (host == -1 && now - last_host_try > 500000) connect_host();
    period = 1000000000ull / display.refresh;
    params->events = events;
    events = 0;
    if (now >= next_tick)
    {
        tick();
        if (host != -1)
        {
            if (gpu_active()) present_gpu();
            else if (!empty( &damage )) present();
        }
        next_tick += period;
        if (next_tick <= now) next_tick = now + period;  /* late, or it slept */
    }
    while ((now = now_us()) < next_tick)
    {
        serve( next_tick - now );
        if (starved && host != -1 && gpu_active()) present_gpu();
    }
    return STATUS_SUCCESS;
}

static NTSTATUS dwm_set_windows( void *args )
{
    const struct dwm_set_windows_params *params = args;
    static uint32_t capacity;

    if (params->count > capacity)
    {
        struct dwm_window *grown = realloc( windows, params->count * sizeof(*windows) );
        if (!grown) return STATUS_NO_MEMORY;
        windows = grown;
        capacity = params->count;
    }
    /* what moved, came, went or was restacked is drawn again, where it was and where it is */
    for (uint32_t i = 0; i < max( params->count, window_count ); i++)
    {
        if (i < params->count && i < window_count && !memcmp( &params->windows[i], &windows[i], sizeof(*windows) ))
            continue;
        if (i < window_count && (windows[i].style & WS_VISIBLE)) damage_rect( window_rect( &windows[i] ) );
        if (i < params->count && (params->windows[i].style & WS_VISIBLE))
            damage_rect( window_rect( &params->windows[i] ) );
    }
    damage_rect( snap_rect );
    memcpy( windows, params->windows, params->count * sizeof(*windows) );
    window_count = params->count;
    snap_window = params->snap_window;
    snap_rect = snap_window ? make_rect( params->snap_left, params->snap_top, params->snap_right, params->snap_bottom )
                            : make_rect( 0, 0, 0, 0 );
    damage_rect( snap_rect );
    for (const struct external *e = externals; e; e = e->next)  /* the frame came before the window, or it has another size */
    {
        const struct dwm_window *w = e->current != -1 ? find_window( e->hwnd ) : NULL;
        if (w && (w->style & WS_VISIBLE)) gpu_only_surface( e->client, e->hwnd );
    }
    if (gpu_active()) scene_set_windows( params );
    return STATUS_SUCCESS;
}

/* Android draws the pointer; the preview of Aero Snap grows from it */
static NTSTATUS dwm_set_cursor( void *args )
{
    const struct dwm_set_cursor_params *params = args;

    cursor_x = params->x;
    cursor_y = params->y;
    return STATUS_SUCCESS;
}

static NTSTATUS dwm_get_outputs( void *args )
{
    struct dwm_get_outputs_params *params = args;
    struct dwm_output *output = params->outputs;

    memset( output, 0, sizeof(*output) );
    output->id = 1;
    strcpy( output->name, "Phone" );
    output->enabled = 1;
    output->mode_count = 1;
    output->modes[0].width = display.width;
    output->modes[0].height = display.height;
    output->modes[0].refresh = display.refresh;
    output->modes[0].flags = DWM_MODE_PREFERRED;
    params->count = 1;
    return STATUS_SUCCESS;
}

static NTSTATUS dwm_set_config( void *args )
{
    return STATUS_SUCCESS;
}

static NTSTATUS dwm_set_options( void *args )
{
    const struct dwm_set_options_params *params = args;

    if (shadow_style != params->shadow_style || menu_light != params->menu_light) damage_all();
    shadow_style = params->shadow_style;
    menu_light = params->menu_light;
    return STATUS_SUCCESS;
}

static NTSTATUS dwm_set_attributes( void *args )
{
    const struct dwm_set_attributes_params *params = args;
    struct arctic_dwm_entry *copy = NULL;

    if (params->count)
    {
        if (!(copy = malloc( params->count * sizeof(*copy) ))) return STATUS_NO_MEMORY;
        memcpy( copy, params->entries, params->count * sizeof(*copy) );
    }
    free( attributes );
    attributes = copy;
    attribute_count = params->count;
    if (gpu_active()) scene_set_attributes();
    damage_all();
    return STATUS_SUCCESS;
}

static NTSTATUS dwm_capture( void *args )
{
    const struct dwm_capture_params *params = args;
    const struct dwm_window *w = params->hwnd ? find_window( params->hwnd ) : NULL;
    const struct surface *s = params->hwnd ? find_surface( params->hwnd ) : NULL;
    int width, height, x0, y0;
    const uint32_t *src;

    if (params->hwnd && (!w || !s || !s->pixels)) return STATUS_NOT_FOUND;
    if (!params->hwnd && gpu_active() &&
        gpu_capture( params->x, params->y, params->width, params->height, params->pixels )) return STATUS_SUCCESS;
    if (!params->hwnd)
    {
        if (!frame) damage_all();  /* nothing was composed in RAM so far */
        compose_damage();
        if (!frame) return STATUS_NO_MEMORY;
    }
    src = s ? s->pixels : frame;
    width = s ? s->width : display.width;
    height = s ? s->height : display.height;
    x0 = params->x - (w ? w->left : 0);
    y0 = params->y - (w ? w->top : 0);

    for (int y = 0; y < params->height; y++)
    {
        uint32_t *dst = params->pixels + (size_t)y * params->width;

        for (int x = 0; x < params->width; x++)
        {
            int px = x0 + x, py = y0 + y;
            bool inside = px >= 0 && py >= 0 && px < width && py < height;
            dst[x] = 0xff000000 | (inside ? src[(size_t)py * width + px] : 0);
        }
    }
    return STATUS_SUCCESS;
}

const unixlib_entry_t __wine_unix_call_funcs[] =
{
    dwm_start,
    dwm_dispatch,
    dwm_set_windows,
    dwm_set_cursor,
    dwm_get_outputs,
    dwm_set_config,
    dwm_set_options,
    dwm_set_attributes,
    dwm_capture,
};

C_ASSERT( ARRAYSIZE(__wine_unix_call_funcs) == unix_funcs_count );
