/*
 * Arctic display driver for Android: the unix side
 *
 * GDI draws a window into the surface win32u keeps for it; here its pixels
 * go to shared memory that dwm.exe composes from. Where windows are and how
 * they are stacked dwm.exe reads from the window server itself.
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

#include <stdarg.h>
#include <stdlib.h>
#include <pthread.h>
#include <sys/mman.h>
#include <sys/syscall.h>

#include "ntstatus.h"
#define WIN32_NO_STATUS
#include "windef.h"
#include "winbase.h"
#include "winternl.h"
#include "wingdi.h"
#include "ntgdi.h"
#include "ntuser.h"
#include "wine/gdi_driver.h"
#include "wine/unixlib.h"
#include "wine/debug.h"
#include "wine/arctic_surface.h"
#include "arcticdrv.h"

WINE_DEFAULT_DEBUG_CHANNEL(arcticdrv);

static struct arctic_display_info display;
static int dwm_socket = -1;
static pthread_mutex_t socket_mutex = PTHREAD_MUTEX_INITIALIZER;

struct arctic_surface
{
    struct window_surface header;
    UINT32 *pixels;
    size_t  size;
    int     fd;         /* -1 once dwm.exe has it */
    BOOL    attached;
    BOOL    layered;
    BOOL    shaped;     /* as dwm.exe was told */
    BOOL    foreign;    /* a window of another process */
};

static struct arctic_surface *impl_from_header( struct window_surface *header )
{
    return (struct arctic_surface *)header;
}

/* dwm.exe starts again after a crash: its socket is tried once more */
static BOOL send_to_dwm( const struct arctic_surface_msg *msg, int fd )
{
    BOOL ret;

    pthread_mutex_lock( &socket_mutex );
    ret = !arctic_send_msg( dwm_socket, msg, fd );
    pthread_mutex_unlock( &socket_mutex );
    return ret;
}

static void surface_set_clip( struct window_surface *header, const RECT *rects, UINT count )
{
}

static BOOL surface_flush( struct window_surface *header, const RECT *rect, const RECT *dirty,
                           const BITMAPINFO *color_info, const void *color_bits, BOOL shape_changed,
                           const BITMAPINFO *shape_info, const void *shape_bits )
{
    struct arctic_surface *surface = impl_from_header( header );
    int width = color_info->bmiHeader.biWidth, height = abs( color_info->bmiHeader.biHeight );
    BOOL alpha = surface->layered || shape_bits;
    struct arctic_surface_msg msg = { .hwnd = HandleToULong( header->hwnd ), .width = width, .height = height };
    RECT copy = { rect->left + dirty->left, rect->top + dirty->top, rect->left + dirty->right, rect->top + dirty->bottom };
    UINT shape_stride = shape_bits ? shape_info->bmiHeader.biSizeImage / abs( shape_info->bmiHeader.biHeight ) : 0;

    if (!surface->pixels) return TRUE;
    if (!surface->attached || shape_changed || alpha != surface->shaped) SetRect( &copy, 0, 0, width, height );
    if (copy.left < 0) copy.left = 0;
    if (copy.top < 0) copy.top = 0;
    if (copy.right > width) copy.right = width;
    if (copy.bottom > height) copy.bottom = height;

    for (int y = copy.top; y < copy.bottom; y++)
    {
        const UINT32 *src = (const UINT32 *)color_bits + (size_t)y * width;
        UINT32 *dst = surface->pixels + (size_t)y * width;

        if (!shape_bits)
        {
            memcpy( dst + copy.left, src + copy.left, (copy.right - copy.left) * sizeof(*dst) );
            continue;
        }
        for (int x = copy.left; x < copy.right; x++)
        {
            BOOL inside = ((const BYTE *)shape_bits)[y * shape_stride + x / 8] & (0x80 >> (x & 7));
            dst[x] = !inside ? 0 : surface->layered ? src[x] : src[x] | 0xff000000;
        }
    }

    if (!surface->attached || alpha != surface->shaped)
    {
        msg.type = ARCTIC_SURFACE_ATTACH;
        msg.flags = (alpha ? ARCTIC_SURFACE_ALPHA : 0) | (surface->foreign ? ARCTIC_SURFACE_FOREIGN : 0);
        if (!send_to_dwm( &msg, surface->fd )) return FALSE;
        surface->attached = TRUE;
        surface->shaped = alpha;
    }
    msg.type = ARCTIC_SURFACE_DAMAGE;
    msg.flags = surface->foreign ? ARCTIC_SURFACE_FOREIGN : 0;
    msg.left = copy.left;
    msg.top = copy.top;
    msg.right = copy.right;
    msg.bottom = copy.bottom;
    send_to_dwm( &msg, -1 );
    return TRUE;
}

static void surface_destroy( struct window_surface *header )
{
    struct arctic_surface *surface = impl_from_header( header );

    if (surface->pixels) munmap( surface->pixels, surface->size );
    if (surface->fd != -1) close( surface->fd );
}

static const struct window_surface_funcs surface_funcs =
{
    .size     = sizeof(struct arctic_surface),
    .set_clip = surface_set_clip,
    .flush    = surface_flush,
    .destroy  = surface_destroy,
};

static BOOL ARCTIC_CreateWindowSurface( HWND hwnd, BOOL layered, const RECT *rect, struct window_surface **out )
{
    char buffer[FIELD_OFFSET( BITMAPINFO, bmiColors[256] )];
    int width = rect->right - rect->left, height = rect->bottom - rect->top;
    struct window_surface *previous = *out, *header;
    BITMAPINFO *info = (BITMAPINFO *)buffer;
    struct arctic_surface *surface;
    DWORD pid = 0;

    if (previous && previous->funcs == &surface_funcs) return TRUE;
    if (NtUserGetAncestor( hwnd, GA_PARENT ) != NtUserGetDesktopWindow()) return TRUE;
    if (previous) window_surface_release( previous );
    *out = NULL;

    memset( info, 0, sizeof(*info) );
    info->bmiHeader.biSize        = sizeof(info->bmiHeader);
    info->bmiHeader.biWidth       = width;
    info->bmiHeader.biHeight      = -height;
    info->bmiHeader.biPlanes      = 1;
    info->bmiHeader.biBitCount    = 32;
    info->bmiHeader.biSizeImage   = width * height * 4;
    info->bmiHeader.biCompression = BI_RGB;

    if (!(header = window_surface_create( &surface_funcs, hwnd, rect, info, 0 ))) return TRUE;
    surface = impl_from_header( header );
    surface->layered = layered;
    surface->foreign = !layered && NtUserGetWindowThread( hwnd, &pid ) && pid != GetCurrentProcessId();
    surface->size = (size_t)width * height * 4;
    surface->pixels = NULL;
    if ((surface->fd = syscall( __NR_memfd_create, "window", 1 /* MFD_CLOEXEC */ )) == -1 ||
        ftruncate( surface->fd, surface->size ) ||
        (surface->pixels = mmap( NULL, surface->size, PROT_READ | PROT_WRITE, MAP_SHARED, surface->fd, 0 )) == MAP_FAILED)
    {
        ERR( "no memory for a %dx%d window: %s\n", width, height, strerror( errno ) );
        surface->pixels = NULL;
    }
    *out = header;
    return TRUE;
}

static void detach( HWND hwnd )
{
    struct arctic_surface_msg msg = { .type = ARCTIC_SURFACE_DETACH, .hwnd = HandleToULong( hwnd ) };
    send_to_dwm( &msg, -1 );
}

static void ARCTIC_DestroyWindow( HWND hwnd )
{
    detach( hwnd );
}

static BOOL ARCTIC_WindowPosChanging( HWND hwnd, UINT swp_flags, BOOL shaped, const struct window_rects *rects )
{
    return TRUE;
}

static void ARCTIC_WindowPosChanged( HWND hwnd, HWND insert_after, HWND owner, UINT swp_flags,
                                     const struct window_rects *rects, struct window_surface *surface )
{
    if (!surface && (swp_flags & SWP_HIDEWINDOW)) detach( hwnd );
}

static void ARCTIC_SetLayeredWindowAttributes( HWND hwnd, COLORREF key, BYTE alpha, DWORD flags )
{
    struct arctic_surface_msg msg = { .type = ARCTIC_SURFACE_OPACITY, .hwnd = HandleToULong( hwnd ),
                                      .flags = (flags & LWA_ALPHA) ? alpha : 255 };
    send_to_dwm( &msg, -1 );
}

static void ARCTIC_UpdateLayeredWindow( HWND hwnd, BYTE alpha, UINT flags )
{
    struct arctic_surface_msg msg = { .type = ARCTIC_SURFACE_OPACITY, .hwnd = HandleToULong( hwnd ),
                                      .flags = (flags & ULW_ALPHA) ? alpha : 255 };
    send_to_dwm( &msg, -1 );
}

/* the display may be another since this process started: a laptop of another
 * size or scale shows the session now */
static void read_display(void)
{
    struct arctic_display_info info;
    int fd = arctic_connect( getenv( "ARCTIC_DWM_SOCKET" ) );

    if (fd == -1) return;
    if (!arctic_read( fd, &info, sizeof(info) )) display = info;
    close( fd );
}

/* The EDID of a monitor that win32u recommends the laptop's scale for: it
 * takes about 110 pixels an inch for 100 % (arctic_recommended_scale_index).
 * The serial number is the scale, so that one chosen in Settings instead is
 * kept for laptops of that scale only. */
static void make_edid( BYTE edid[128] )
{
    static const BYTE base[54] =
    {
        0x00, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x00, 0x06, 0x43 /* ARC */, 0x01, 0x00, 0, 0, 0, 0, 0, 36,
        1, 4, 0x80 /* digital */, 0, 0, 0x78 /* gamma 2.2 */, 0x06 /* sRGB */,
        0xee, 0x91, 0xa3, 0x54, 0x4c, 0x99, 0x26, 0x0f, 0x50, 0x54, 0, 0, 0,
        1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
    };
    static const BYTE name[18] = { 0, 0, 0, 0xfc, 0, 's', 'c', 'r', 'c', 'p', 'y', '\n', ' ', ' ', ' ', ' ', ' ', ' ' };
    UINT width = display.width, height = display.height, percent = max( display.dpi * 100 / 96, 1 );
    UINT mm_x = min( width * 254 / (percent * 11), 4095 ), mm_y = max( mm_x * height / width, 1 );
    UINT clock = min( (UINT64)(width + 160) * (height + 45) * (display.refresh / 1000) / 10000, 0xffff );
    BYTE sum = 0, *timing = edid + 54;

    memset( edid, 0, 128 );
    memcpy( edid, base, sizeof(base) );
    edid[12] = display.dpi;
    edid[13] = display.dpi >> 8;
    edid[21] = min( mm_x / 10, 255 );
    edid[22] = min( mm_y / 10, 255 );
    timing[0] = clock;
    timing[1] = clock >> 8;
    timing[2] = width;
    timing[3] = 160;
    timing[4] = (width >> 8) << 4;
    timing[5] = height;
    timing[6] = 45;
    timing[7] = (height >> 8) << 4;
    timing[8] = 48;
    timing[9] = 32;
    timing[10] = 0x35;
    timing[12] = mm_x;
    timing[13] = min( mm_y, 4095 );
    timing[14] = ((mm_x >> 8) << 4) | (min( mm_y, 4095 ) >> 8);
    timing[17] = 0x1a;
    memcpy( edid + 72, name, sizeof(name) );
    edid[93] = edid[111] = 0x10;  /* nothing more */
    for (int i = 0; i < 127; i++) sum += edid[i];
    edid[127] = -sum;
}

static UINT ARCTIC_UpdateDisplayDevices( const struct gdi_device_manager *manager, void *param )
{
    struct pci_id pci_id = { 0 };
    struct gdi_monitor monitor = { 0 };
    DEVMODEW mode = { .dmSize = sizeof(mode) };
    BYTE edid[128];

    read_display();
    make_edid( edid );
    SetRect( &monitor.rc_monitor, 0, 0, display.width, display.height );
    monitor.rc_work = monitor.rc_monitor;
    monitor.edid = edid;
    monitor.edid_len = sizeof(edid);

    mode.dmFields = DM_DISPLAYORIENTATION | DM_BITSPERPEL | DM_PELSWIDTH | DM_PELSHEIGHT | DM_DISPLAYFLAGS | DM_DISPLAYFREQUENCY;
    mode.dmBitsPerPel = 32;
    mode.dmPelsWidth = display.width;
    mode.dmPelsHeight = display.height;
    mode.dmDisplayFrequency = (display.refresh + 500) / 1000;

    manager->add_gpu( "Android display", &pci_id, NULL, param );
    manager->add_source( "Phone", DISPLAY_DEVICE_ATTACHED_TO_DESKTOP | DISPLAY_DEVICE_PRIMARY_DEVICE | DISPLAY_DEVICE_VGA_COMPATIBLE,
                         display.dpi, param );
    manager->add_monitor( &monitor, param );
    {
        DEVMODEW current = mode;
        current.dmFields |= DM_POSITION;
        manager->add_modes( &current, 1, &mode, param );
    }
    return STATUS_SUCCESS;
}

/* the display has one mode: the size of the Android window */
static LONG ARCTIC_ChangeDisplaySettings( LPDEVMODEW displays, LPCWSTR primary, HWND hwnd, DWORD flags, LPVOID param )
{
    read_display();
    if (displays && displays->dmSize && (displays->dmFields & DM_PELSWIDTH) && displays->dmPelsWidth &&
        (displays->dmPelsWidth != display.width || displays->dmPelsHeight != display.height)) return DISP_CHANGE_BADMODE;
    return DISP_CHANGE_SUCCESSFUL;
}

static const struct user_driver_funcs arctic_funcs =
{
    .pChangeDisplaySettings     = ARCTIC_ChangeDisplaySettings,
    .pUpdateDisplayDevices      = ARCTIC_UpdateDisplayDevices,
    .pDestroyWindow             = ARCTIC_DestroyWindow,
    .pSetLayeredWindowAttributes = ARCTIC_SetLayeredWindowAttributes,
    .pUpdateLayeredWindow       = ARCTIC_UpdateLayeredWindow,
    .pWindowPosChanging         = ARCTIC_WindowPosChanging,
    .pWindowPosChanged          = ARCTIC_WindowPosChanged,
    .pCreateWindowSurface       = ARCTIC_CreateWindowSurface,
    .pCreateClientSurface       = ARCTIC_CreateClientSurface,
    .pVulkanInit                = ARCTIC_VulkanInit,
};

static NTSTATUS init( void *args )
{
    if ((dwm_socket = arctic_connect( getenv( "ARCTIC_DWM_SOCKET" ) )) == -1 ||
        arctic_read( dwm_socket, &display, sizeof(display) ))
    {
        ERR( "dwm.exe is not there: %s\n", strerror( errno ) );
        return STATUS_UNSUCCESSFUL;
    }
    __wine_set_user_driver( &arctic_funcs, WINE_GDI_DRIVER_VERSION );
    return STATUS_SUCCESS;
}

const unixlib_entry_t __wine_unix_call_funcs[] = { init };

#ifdef _WIN64
const unixlib_entry_t __wine_unix_call_wow64_funcs[] = { init };
#endif
