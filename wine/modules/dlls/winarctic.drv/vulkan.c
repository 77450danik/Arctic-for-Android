/*
 * Arctic display driver for Android: what a program draws with Vulkan
 *
 * A swapchain is the phone's own one: its surface is the window of an
 * AImageReader, so the GPU's driver draws into AHardwareBuffers. Each frame
 * goes to dwm.exe as it is, without a copy, and the buffer comes back once
 * the next one took its place on the screen. The window may be another
 * process's, as a browser's is for its GPU process.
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
#include <dlfcn.h>
#include <poll.h>
#include <pthread.h>
#include <media/NdkImageReader.h>
#include <android/hardware_buffer.h>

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
#include "wine/vulkan.h"
#include "wine/vulkan_driver.h"
#include "wine/arctic_surface.h"
#include "arcticdrv.h"

WINE_DEFAULT_DEBUG_CHANNEL(vulkan);

/* the library comes only with the first swapchain: no other program needs it */
#define READER_FUNCS \
    F(AImageReader_newWithUsage) F(AImageReader_delete) F(AImageReader_getWindow) F(AImageReader_setImageListener) \
    F(AImageReader_acquireNextImageAsync) F(AImage_getHardwareBuffer) F(AImage_delete)
#define BUFFER_FUNCS \
    F(AHardwareBuffer_sendHandleToUnixSocket) F(AHardwareBuffer_acquire) F(AHardwareBuffer_release) F(AHardwareBuffer_describe)
#define F(f) static typeof(f) *p_##f;
READER_FUNCS
BUFFER_FUNCS
#undef F

/* of the platform, not the NDK: without it a swapchain with no free buffer fails instead of waiting for one */
static int (*p_ANativeWindow_setDequeueTimeout)( ANativeWindow *window, int64_t ns );

#define MAX_IMAGES 4

struct client
{
    struct client_surface header;
    pthread_mutex_t  mutex;
    AImageReader    *reader;
    int              socket;                          /* to dwm.exe, for this surface alone */
    pthread_t        thread;                          /* takes back the buffers dwm.exe lets go */
    AHardwareBuffer *known[ARCTIC_SURFACE_BUFFERS];   /* those dwm.exe has, by their number */
    AImage          *images[ARCTIC_SURFACE_BUFFERS];  /* ... and is showing */
    int              shown;                           /* ... how many */
    HWND             toplevel;
    RECT             rect;                            /* in the toplevel's visible rectangle */
};

static struct client *impl_from_client( struct client_surface *client )
{
    return CONTAINING_RECORD( client, struct client, header );
}

static BOOL load_libraries(void)
{
    static pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER;
    static BOOL loaded;
    void *media, *window;

    pthread_mutex_lock( &mutex );
    if (!loaded && (media = dlopen( "libmediandk.so", RTLD_NOW )) && (window = dlopen( "libnativewindow.so", RTLD_NOW )))
    {
        loaded = TRUE;
#define F(f) if (!(p_##f = dlsym( media, #f ))) loaded = FALSE;
        READER_FUNCS
#undef F
#define F(f) if (!(p_##f = dlsym( window, #f ))) loaded = FALSE;
        BUFFER_FUNCS
#undef F
        if (!(p_ANativeWindow_setDequeueTimeout = dlsym( window, "ANativeWindow_setDequeueTimeout" ))) WARN( "frames are not waited for\n" );
    }
    if (!loaded) ERR( "no image reader: %s\n", dlerror() );
    pthread_mutex_unlock( &mutex );
    return loaded;
}

static int buffer_number( struct client *surface, AHardwareBuffer *buffer )
{
    struct arctic_surface_msg msg = { .type = ARCTIC_SURFACE_BUFFER };
    AHardwareBuffer_Desc desc;
    int free_slot = -1;

    for (int i = 0; i < ARCTIC_SURFACE_BUFFERS; i++)
    {
        if (surface->known[i] == buffer) return i;
        if (!surface->known[i] && free_slot == -1) free_slot = i;
    }
    /* a swapchain of another size: the buffers of the old one go */
    for (int i = 0; i < ARCTIC_SURFACE_BUFFERS && free_slot == -1; i++)
    {
        if (surface->images[i]) continue;
        p_AHardwareBuffer_release( surface->known[i] );
        surface->known[i] = NULL;
        free_slot = i;
    }
    if (free_slot == -1) return -1;
    p_AHardwareBuffer_describe( buffer, &desc );
    msg.flags = free_slot;
    msg.width = desc.width;
    msg.height = desc.height;
    msg.pad = desc.format | (surface->header.bgra ? ARCTIC_SURFACE_BGRA : 0);
    if (arctic_send_msg( surface->socket, &msg, -1 ) ||
        p_AHardwareBuffer_sendHandleToUnixSocket( buffer, surface->socket )) return -1;
    p_AHardwareBuffer_acquire( buffer );
    surface->known[free_slot] = buffer;
    return free_slot;
}

/* the frames that are ready go to dwm.exe; with the mutex */
static void send_frames( struct client *surface )
{
    AImage *image;
    int fence;

    while (surface->reader && surface->shown < MAX_IMAGES && !p_AImageReader_acquireNextImageAsync( surface->reader, &image, &fence ))
    {
        struct arctic_surface_msg msg = { .type = ARCTIC_SURFACE_FRAME, .hwnd = HandleToULong( surface->toplevel ) };
        AHardwareBuffer *buffer = NULL;
        int number = -1;

        if (fence != -1)  /* drawn before it is shown */
        {
            struct pollfd pfd = { .fd = fence, .events = POLLIN };
            while (poll( &pfd, 1, 1000 ) == -1 && errno == EINTR) {}
            close( fence );
        }
        if (!p_AImage_getHardwareBuffer( image, &buffer ) && buffer) number = buffer_number( surface, buffer );
        msg.flags = number;
        msg.left = surface->rect.left;
        msg.top = surface->rect.top;
        msg.right = surface->rect.right;
        msg.bottom = surface->rect.bottom;
        if (number == -1 || surface->images[number] || arctic_send_msg( surface->socket, &msg, -1 )) p_AImage_delete( image );
        else
        {
            surface->images[number] = image;
            surface->shown++;
        }
    }
}

static void image_available( void *context, AImageReader *reader )
{
    struct client *surface = context;

    pthread_mutex_lock( &surface->mutex );
    send_frames( surface );
    pthread_mutex_unlock( &surface->mutex );
}

static void *release_thread( void *arg )
{
    struct client *surface = arg;
    uint32_t number;

    while (!arctic_read( surface->socket, &number, sizeof(number) ))
    {
        pthread_mutex_lock( &surface->mutex );
        if (number < ARCTIC_SURFACE_BUFFERS && surface->images[number])
        {
            p_AImage_delete( surface->images[number] );
            surface->images[number] = NULL;
            surface->shown--;
        }
        send_frames( surface );
        pthread_mutex_unlock( &surface->mutex );
    }
    return NULL;
}

static void client_destroy( struct client_surface *client )
{
    struct client *surface = impl_from_client( client );
    AImageReader *reader;

    TRACE( "%s\n", debugstr_client_surface( client ) );
    if (!surface->reader) return;
    p_AImageReader_setImageListener( surface->reader, NULL );
    shutdown( surface->socket, SHUT_RDWR );
    pthread_join( surface->thread, NULL );
    pthread_mutex_lock( &surface->mutex );
    reader = surface->reader;
    surface->reader = NULL;
    for (int i = 0; i < ARCTIC_SURFACE_BUFFERS; i++)
    {
        if (surface->images[i]) p_AImage_delete( surface->images[i] );
        if (surface->known[i]) p_AHardwareBuffer_release( surface->known[i] );
    }
    pthread_mutex_unlock( &surface->mutex );
    p_AImageReader_delete( reader );
    close( surface->socket );
    pthread_mutex_destroy( &surface->mutex );
}

static void client_detach( struct client_surface *client )
{
}

static void client_update( struct client_surface *client )
{
    struct client *surface = impl_from_client( client );

    if (!surface->reader) return;
    pthread_mutex_lock( &surface->mutex );
    surface->toplevel = client->toplevel;
    surface->rect = client->monitor_rect;
    pthread_mutex_unlock( &surface->mutex );
}

static void client_present( struct client_surface *client, HDC hdc )
{
}

static const struct client_surface_funcs client_funcs =
{
    .size    = sizeof(struct client),
    .destroy = client_destroy,
    .detach  = client_detach,
    .update  = client_update,
    .present = client_present,
};

struct client_surface *ARCTIC_CreateClientSurface( HWND hwnd, int format, BOOL raw )
{
    return client_surface_create( &client_funcs, hwnd, format, raw );
}

static VkResult surface_create( struct client_surface *client, const struct vulkan_instance *instance, VkSurfaceKHR *handle )
{
    struct { VkStructureType sType; const void *pNext; VkFlags flags; ANativeWindow *window; } info = { 1000008000 /* ANDROID_SURFACE_CREATE_INFO_KHR */ };
    static PFN_vkGetInstanceProcAddr get_proc;
    VkResult (*create)( VkInstance, const void *, const void *, VkSurfaceKHR * );
    struct client *surface = impl_from_client( client );
    AImageReader_ImageListener listener = { surface, image_available };
    struct arctic_display_info display;
    int width, height;

    if (!load_libraries()) return VK_ERROR_INCOMPATIBLE_DRIVER;
    if (!get_proc) get_proc = dlsym( dlopen( "libvulkan.so", RTLD_NOW ), "vkGetInstanceProcAddr" );
    if (!get_proc || !(create = (void *)get_proc( instance->host.instance, "vkCreateAndroidSurfaceKHR" ))) return VK_ERROR_INCOMPATIBLE_DRIVER;

    if (!surface->reader)
    {
        pthread_mutex_init( &surface->mutex, NULL );
        surface->toplevel = NtUserGetAncestor( client->hwnd, GA_ROOT );
        surface->rect = client->monitor_rect;
        width = max( surface->rect.right - surface->rect.left, 1 );
        height = max( surface->rect.bottom - surface->rect.top, 1 );
        if ((surface->socket = arctic_connect( getenv( "ARCTIC_DWM_SOCKET" ) )) == -1 ||
            arctic_read( surface->socket, &display, sizeof(display) )) goto failed;
        if (p_AImageReader_newWithUsage( width, height, AIMAGE_FORMAT_RGBA_8888, AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE,
                                         MAX_IMAGES, &surface->reader )) goto failed;
        if (pthread_create( &surface->thread, NULL, release_thread, surface ))
        {
            p_AImageReader_delete( surface->reader );
            goto failed;
        }
        p_AImageReader_setImageListener( surface->reader, &listener );
    }
    if (p_AImageReader_getWindow( surface->reader, &info.window )) return VK_ERROR_INITIALIZATION_FAILED;
    if (p_ANativeWindow_setDequeueTimeout) p_ANativeWindow_setDequeueTimeout( info.window, 1000000000 );
    TRACE( "%s\n", debugstr_client_surface( client ) );
    return create( instance->host.instance, &info, NULL, handle );

failed:
    ERR( "no buffers to draw into for window %p\n", client->hwnd );
    if (surface->socket != -1) close( surface->socket );
    surface->reader = NULL;
    return VK_ERROR_INITIALIZATION_FAILED;
}

static VkBool32 presentation_support( struct vulkan_physical_device *physical_device, uint32_t index )
{
    return VK_TRUE;
}

/* win32u knows no VK_KHR_android_surface: the bit of Wayland's stands for it (overlay.py) */
static void map_instance_extensions( struct vulkan_instance_extensions *extensions )
{
    if (extensions->has_VK_KHR_win32_surface) extensions->has_VK_KHR_wayland_surface = 1;
    if (extensions->has_VK_KHR_wayland_surface) extensions->has_VK_KHR_win32_surface = 1;
}

/* for BGRA swapchains, see overlay.py */
static void map_device_extensions( struct vulkan_device_extensions *extensions )
{
    if (extensions->has_VK_KHR_swapchain) extensions->has_VK_KHR_swapchain_mutable_format = extensions->has_VK_KHR_image_format_list = 1;
}

static const struct vulkan_driver_funcs vulkan_funcs =
{
    .p_vulkan_surface_create = surface_create,
    .p_get_physical_device_presentation_support = presentation_support,
    .p_map_instance_extensions = map_instance_extensions,
    .p_map_device_extensions = map_device_extensions,
};

UINT ARCTIC_VulkanInit( UINT version, void *handle, const struct vulkan_driver_funcs **funcs )
{
    if (version != WINE_VULKAN_DRIVER_VERSION)
    {
        ERR( "version mismatch: win32u has %u, this driver %u\n", version, WINE_VULKAN_DRIVER_VERSION );
        return STATUS_INVALID_PARAMETER;
    }
    *funcs = &vulkan_funcs;
    return STATUS_SUCCESS;
}
