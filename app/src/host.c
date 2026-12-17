/*
 * Arctic for Android: the native side of the application's window
 *
 * dwm.exe connects here and gets the size of the window; its AHardwareBuffers
 * go to the screen through an ASurfaceControl, without a copy, or into the
 * video encoder of scrcpy when it gave its surface (encoder.c). csrss.exe
 * connects for the input. The protocol is wine/arctic_surface.h.
 */

#include <jni.h>
#include <android/hardware_buffer.h>
#include <android/log.h>
#include <android/native_window_jni.h>
#include <android/surface_control.h>
#include <poll.h>
#include <pthread.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <time.h>

#include "../../wine/modules/include/wine/arctic_surface.h"
#include "encoder.h"
#include "phone.h"
#include "sound.h"

_Static_assert( ENCODER_BUFFERS == ARCTIC_HOST_BUFFERS, "as many buffers" );

#define LOG(...) __android_log_print( ANDROID_LOG_INFO, "ArcticHost", __VA_ARGS__ )

static pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER;
static ANativeWindow *window;
static ASurfaceControl *control;
static struct arctic_display_info display;
static ANativeWindow *encoder;       /* the surface of scrcpy's encoder, NULL: the display is shown as it is */
static int encoder_refresh;          /* mHz, of the laptop's screen */
static int encoder_seen;             /* the window was set since it came */
static int encoder_users;            /* the thread that draws into it */
static pthread_cond_t encoder_free = PTHREAD_COND_INITIALIZER;
static int listener = -1, dwm = -1, input = -1;
static int shown = -1;  /* the buffer on the screen */
static const struct arctic_display_info no_display = { 1920, 1080, 60000, 96 };  /* what dwm.exe starts with while there is none */
static struct arctic_display_info session;  /* the display Windows has: dwm.exe took it over */

struct released
{
    int socket, index;
};

/* the screen took a buffer: the one before it is dwm.exe's again */
static void on_complete( void *context, ASurfaceTransactionStats *stats )
{
    struct released *r = context;
    struct arctic_host_shown shown_ = { r->index, ASurfaceTransactionStats_getLatchTime( stats ) / 1000 };
    ASurfaceControl **controls = NULL;
    size_t count = 0;
    int fence = -1;

    /* what composes the display may still read it */
    ASurfaceTransactionStats_getASurfaceControls( stats, &controls, &count );
    if (count) fence = ASurfaceTransactionStats_getPreviousReleaseFenceFd( stats, controls[0] );
    if (controls) ASurfaceTransactionStats_releaseASurfaceControls( controls );
    if (fence >= 0)
    {
        struct pollfd pfd = { .fd = fence, .events = POLLIN };
        poll( &pfd, 1, 100 );
        close( fence );
    }
    pthread_mutex_lock( &mutex );
    if (dwm == r->socket) arctic_write( dwm, &shown_, sizeof(shown_) );
    pthread_mutex_unlock( &mutex );
    free( r );
}

static void *serve_dwm( void *arg )
{
    int fd = (int)(intptr_t)arg;
    AHardwareBuffer *buffers[ARCTIC_HOST_BUFFERS] = { 0 };
    struct arctic_surface_msg msg;
    ANativeWindow *target = NULL;
    int count = 0, fence;
    int trace = __android_log_is_loggable( ANDROID_LOG_VERBOSE, "ArcticHost", ANDROID_LOG_INFO );

    while (count < ARCTIC_HOST_BUFFERS && !AHardwareBuffer_recvHandleFromUnixSocket( fd, &buffers[count] )) count++;
    LOG( "dwm.exe is here, %d buffers", count );

    /* another laptop, or another scale: csrss.exe tells the programs, now that dwm.exe knows */
    pthread_mutex_lock( &mutex );
    if (dwm == fd && count == ARCTIC_HOST_BUFFERS)
    {
        int32_t event[7] = { ARCTIC_INPUT_DISPLAY };

        if (input != -1 && memcmp( &session, &display, sizeof(session) ) &&
            arctic_write( input, event, sizeof(event) )) LOG( "csrss.exe does not hear of the display" );
        session = display;
        if ((target = encoder))
        {
            ANativeWindow_acquire( target );
            encoder_users++;
        }
    }
    pthread_mutex_unlock( &mutex );
    if (target && !encoder_open( target, buffers, count ))
    {
        pthread_mutex_lock( &mutex );
        encoder_users--;
        pthread_cond_broadcast( &encoder_free );
        pthread_mutex_unlock( &mutex );
        ANativeWindow_release( target );
        target = NULL;
    }

    while (count == ARCTIC_HOST_BUFFERS)
    {
        struct pollfd pfd = { .fd = fd, .events = POLLIN };
        ASurfaceTransaction *transaction;
        struct released *r;
        int ret;

        if (poll( &pfd, 1, -1 ) < 0 && errno != EINTR) break;
        if ((ret = arctic_recv_msg( fd, &msg, &fence )) < 0) break;
        if (!ret) continue;
        if (msg.type != ARCTIC_HOST_SHOW || msg.hwnd >= ARCTIC_HOST_BUFFERS || !(r = malloc( sizeof(*r) )))
        {
            if (fence != -1) close( fence );
            break;
        }

        if (target)
        {
            struct arctic_host_shown done = { msg.hwnd, 0 };  /* no beat of Android's to follow */

            if (!encoder_draw( msg.hwnd, fence ))
            {
                free( r );
                break;  /* dwm.exe comes back, to whatever shows it then */
            }
            if (trace)
            {
                struct timespec ts;
                clock_gettime( CLOCK_MONOTONIC, &ts );
                __android_log_print( ANDROID_LOG_VERBOSE, "ArcticHost", "frame %lld", ts.tv_sec * 1000000000ll + ts.tv_nsec );
            }
            free( r );
            if (arctic_write( fd, &done, sizeof(done) )) break;
            continue;
        }
        pthread_mutex_lock( &mutex );
        if (dwm != fd || !control)
        {
            pthread_mutex_unlock( &mutex );
            if (fence != -1) close( fence );
            free( r );
            break;
        }
        r->socket = fd;
        r->index = shown;
        shown = msg.hwnd;
        transaction = ASurfaceTransaction_create();
        ASurfaceTransaction_setBuffer( transaction, control, buffers[msg.hwnd], fence );  /* the fence is its now */
        ASurfaceTransaction_setVisibility( transaction, control, ASURFACE_TRANSACTION_VISIBILITY_SHOW );
        ASurfaceTransaction_setBufferTransparency( transaction, control, ASURFACE_TRANSACTION_TRANSPARENCY_OPAQUE );
        ASurfaceTransaction_setOnComplete( transaction, r, on_complete );
        ASurfaceTransaction_apply( transaction );
        if (trace)  /* setprop log.tag.ArcticHost VERBOSE, before the display opens: tools/latency.sh */
        {
            struct timespec ts;
            clock_gettime( CLOCK_MONOTONIC, &ts );
            __android_log_print( ANDROID_LOG_VERBOSE, "ArcticHost", "frame %lld", ts.tv_sec * 1000000000ll + ts.tv_nsec );
        }
        ASurfaceTransaction_delete( transaction );
        pthread_mutex_unlock( &mutex );
    }

    if (target) encoder_close();
    pthread_mutex_lock( &mutex );
    if (target)
    {
        encoder_users--;
        if (encoder == target)  /* it failed, or the display goes: not tried again */
        {
            struct pollfd pfd = { .fd = fd, .events = POLLIN };
            if (dwm == fd && poll( &pfd, 1, 0 ) <= 0)
            {
                ANativeWindow_release( encoder );
                encoder = NULL;
                encoder_refresh = 0;
            }
        }
        pthread_cond_broadcast( &encoder_free );
    }
    if (dwm == fd)
    {
        dwm = -1;
        shown = -1;
    }
    pthread_mutex_unlock( &mutex );
    if (target) ANativeWindow_release( target );
    close( fd );
    for (int i = 0; i < count; i++) AHardwareBuffer_release( buffers[i] );
    LOG( "dwm.exe is gone" );
    return NULL;
}

static void *serve( void *arg )
{
    for (;;)
    {
        uint32_t who = 0;
        int fd = accept4( listener, NULL, NULL, SOCK_CLOEXEC );

        if (fd == -1)
        {
            if (errno == EINTR) continue;
            return NULL;
        }
        if (arctic_read( fd, &who, sizeof(who) ))
        {
            close( fd );
            continue;
        }
        if (who == ARCTIC_HOST_SOUND)
        {
            if (!sound_stream( fd )) close( fd );
            continue;
        }
        if (who == ARCTIC_HOST_PHONE)
        {
            phone_request( fd );
            continue;
        }
        pthread_mutex_lock( &mutex );
        if (who == ARCTIC_HOST_INPUT)
        {
            if (input != -1) close( input );
            input = fd;
            fd = -1;
            if (dwm == -1) session = no_display;  /* a new session, and no window yet */
            LOG( "csrss.exe is here" );
        }
        else if (who == ARCTIC_HOST_DWM && control && dwm == -1 && !arctic_write( fd, &display, sizeof(display) ))
        {
            pthread_attr_t attr;
            pthread_t thread;

            dwm = fd;
            shown = -1;
            pthread_attr_init( &attr );
            pthread_attr_setdetachstate( &attr, PTHREAD_CREATE_DETACHED );
            pthread_create( &thread, &attr, serve_dwm, (void *)(intptr_t)fd );
            fd = -1;
        }
        pthread_mutex_unlock( &mutex );
        if (fd != -1) close( fd );  /* no window now: dwm.exe asks again */
    }
}

JNIEXPORT jboolean JNICALL Java_com_arctic_windows_Host_listen( JNIEnv *env, jclass class, jstring path )
{
    struct sockaddr_un addr = { .sun_family = AF_UNIX };
    const char *name = (*env)->GetStringUTFChars( env, path, NULL );
    pthread_t thread;
    jboolean ok = JNI_FALSE;

    if (listener != -1) ok = JNI_TRUE;
    else if (strlen( name ) < sizeof(addr.sun_path))
    {
        strcpy( addr.sun_path, name );
        unlink( name );
        listener = socket( AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0 );
        if (!bind( listener, (struct sockaddr *)&addr, sizeof(addr) ) && !listen( listener, 8 ) &&
            !pthread_create( &thread, NULL, serve, NULL )) ok = JNI_TRUE;
        else LOG( "cannot listen on %s: %s", name, strerror( errno ) );
    }
    (*env)->ReleaseStringUTFChars( env, path, name );
    return ok;
}

/* dwm.exe connects again by itself, to what shows it then; with the mutex */
static void drop_dwm(void)
{
    if (dwm == -1) return;
    shutdown( dwm, SHUT_RDWR );
    dwm = -1;
    shown = -1;
}

/* scrcpy's encoder, and the refresh rate of the screen its video is shown on; NULL takes it back. Returns once
 * nothing draws into the last one any more. */
JNIEXPORT void JNICALL Java_com_arctic_windows_Host_setEncoder( JNIEnv *env, jclass class, jobject surface, jint refresh )
{
    struct timespec until;

    pthread_mutex_lock( &mutex );
    if (encoder) ANativeWindow_release( encoder );
    encoder = surface ? ANativeWindow_fromSurface( env, surface ) : NULL;
    encoder_refresh = encoder ? refresh : 0;
    encoder_seen = 0;
    LOG( "encoder %s, %d mHz", encoder ? "given" : "taken back", encoder_refresh );
    drop_dwm();
    if (encoder_refresh) display.refresh = encoder_refresh;
    clock_gettime( CLOCK_REALTIME, &until );
    until.tv_sec += 1;
    while (encoder_users && !pthread_cond_timedwait( &encoder_free, &mutex, &until )) {}
    pthread_mutex_unlock( &mutex );
}

JNIEXPORT void JNICALL Java_com_arctic_windows_Host_setSurface( JNIEnv *env, jclass class, jobject surface,
                                                                 jint width, jint height, jint refresh, jint dpi )
{
    pthread_mutex_lock( &mutex );
    drop_dwm();
    if (surface) encoder_seen = 1;
    else if (encoder && encoder_seen)  /* the display went, and its encoder with it */
    {
        ANativeWindow_release( encoder );
        encoder = NULL;
        encoder_refresh = 0;
    }
    if (control) ASurfaceControl_release( control );
    if (window) ANativeWindow_release( window );
    control = NULL;
    window = NULL;
    if (surface && (window = ANativeWindow_fromSurface( env, surface )))
    {
        display.width = width;
        display.height = height;
        display.refresh = encoder_refresh ? encoder_refresh : refresh;
        display.dpi = dpi;
        control = ASurfaceControl_createFromWindow( window, "Arctic" );
        LOG( "window %dx%d, %d mHz, %d dpi: %s", width, height, refresh, dpi, control ? "ready" : "no surface control" );
    }
    pthread_mutex_unlock( &mutex );
}

/* struct rit_event: type, code, x, y, value, raw_x, raw_y */
JNIEXPORT void JNICALL Java_com_arctic_windows_Host_send( JNIEnv *env, jclass class, jint type, jint code,
                                                           jint x, jint y, jint value )
{
    int32_t event[7] = { type, code, x, y, value, 0, 0 };

    pthread_mutex_lock( &mutex );
    if (input != -1 && arctic_write( input, event, sizeof(event) ))
    {
        close( input );
        input = -1;
    }
    pthread_mutex_unlock( &mutex );
}
