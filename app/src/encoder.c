/*
 * Arctic for Android: the desktop straight into scrcpy's video encoder
 *
 * A virtual display is composed by SurfaceFlinger at the beat of the phone's
 * own screen, 60 or 90 times a second: on a laptop of 68 or 75 Hz every few
 * frames show twice. Here each frame of dwm.exe, which keeps the laptop's
 * beat, is drawn once into the encoder's surface (../scrcpy hands it over).
 * Everything but encoder_set() belongs to the thread that serves dwm.exe.
 */

#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES2/gl2.h>
#include <GLES2/gl2ext.h>
#include <android/data_space.h>
#include <android/log.h>
#include <android/native_window.h>
#include <poll.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "encoder.h"

#define LOG(...) __android_log_print( ANDROID_LOG_INFO, "ArcticHost", __VA_ARGS__ )

static EGLDisplay egl = EGL_NO_DISPLAY;
static EGLContext context = EGL_NO_CONTEXT;
static EGLSurface surface = EGL_NO_SURFACE;
static GLuint textures[ENCODER_BUFFERS];
static EGLImageKHR images[ENCODER_BUFFERS];
static GLuint program;
static int width, height;

static PFNEGLGETNATIVECLIENTBUFFERANDROIDPROC get_client_buffer;
static PFNEGLCREATEIMAGEKHRPROC create_image;
static PFNEGLDESTROYIMAGEKHRPROC destroy_image;
static PFNGLEGLIMAGETARGETTEXTURE2DOESPROC image_target;
static PFNEGLCREATESYNCKHRPROC create_sync;
static PFNEGLDESTROYSYNCKHRPROC destroy_sync;
static PFNEGLWAITSYNCKHRPROC wait_sync;
static PFNEGLDUPNATIVEFENCEFDANDROIDPROC dup_fence;
static PFNEGLPRESENTATIONTIMEANDROIDPROC presentation_time;

static GLuint shader( GLenum type, const char *text )
{
    GLuint s = glCreateShader( type );
    GLint ok = 0;

    glShaderSource( s, 1, &text, NULL );
    glCompileShader( s );
    glGetShaderiv( s, GL_COMPILE_STATUS, &ok );
    return ok ? s : 0;
}

void encoder_close(void)
{
    if (egl == EGL_NO_DISPLAY) return;
    for (int i = 0; i < ENCODER_BUFFERS; i++) if (images[i]) destroy_image( egl, images[i] );
    memset( images, 0, sizeof(images) );
    eglMakeCurrent( egl, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT );
    if (surface != EGL_NO_SURFACE) eglDestroySurface( egl, surface );
    if (context != EGL_NO_CONTEXT) eglDestroyContext( egl, context );
    surface = EGL_NO_SURFACE;
    context = EGL_NO_CONTEXT;
    eglReleaseThread();
}

int encoder_open( ANativeWindow *window, AHardwareBuffer **buffers, int count )
{
    static const EGLint config_attribs[] =
    {
        EGL_SURFACE_TYPE, EGL_WINDOW_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT, EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8,
        EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8, EGL_RECORDABLE_ANDROID, EGL_TRUE, EGL_NONE
    };
    static const EGLint context_attribs[] = { EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE };
    static const EGLint image_attribs[] = { EGL_IMAGE_PRESERVED_KHR, EGL_TRUE, EGL_NONE };
    static const GLfloat corners[] = { -1, -1, 1, -1, -1, 1, 1, 1 };
    GLuint vertex, fragment;
    EGLConfig config;
    EGLint found = 0;
    GLint ok = 0;

    get_client_buffer = (void *)eglGetProcAddress( "eglGetNativeClientBufferANDROID" );
    create_image = (void *)eglGetProcAddress( "eglCreateImageKHR" );
    destroy_image = (void *)eglGetProcAddress( "eglDestroyImageKHR" );
    image_target = (void *)eglGetProcAddress( "glEGLImageTargetTexture2DOES" );
    create_sync = (void *)eglGetProcAddress( "eglCreateSyncKHR" );
    destroy_sync = (void *)eglGetProcAddress( "eglDestroySyncKHR" );
    wait_sync = (void *)eglGetProcAddress( "eglWaitSyncKHR" );
    dup_fence = (void *)eglGetProcAddress( "eglDupNativeFenceFDANDROID" );
    presentation_time = (void *)eglGetProcAddress( "eglPresentationTimeANDROID" );
    if (!get_client_buffer || !create_image || !destroy_image || !image_target || !create_sync || !destroy_sync ||
        !wait_sync || !dup_fence || !presentation_time) return 0;

    egl = eglGetDisplay( EGL_DEFAULT_DISPLAY );
    if (!eglInitialize( egl, NULL, NULL ) || !eglChooseConfig( egl, config_attribs, &config, 1, &found ) || !found) return 0;
    context = eglCreateContext( egl, config, EGL_NO_CONTEXT, context_attribs );
    surface = eglCreateWindowSurface( egl, config, window, NULL );
    if (context == EGL_NO_CONTEXT || surface == EGL_NO_SURFACE || !eglMakeCurrent( egl, surface, surface, context ))
    {
        LOG( "the encoder's surface is not drawn to: %#x", eglGetError() );
        encoder_close();
        return 0;
    }
    /* the colours as SurfaceFlinger tells the encoder of a virtual display */
    ANativeWindow_setBuffersDataSpace( window, ADATASPACE_SRGB );
    eglSwapInterval( egl, 0 );  /* dwm.exe has the beat */
    eglQuerySurface( egl, surface, EGL_WIDTH, &width );
    eglQuerySurface( egl, surface, EGL_HEIGHT, &height );

    vertex = shader( GL_VERTEX_SHADER, "attribute vec2 p; varying vec2 uv;"
                     "void main() { uv = vec2( p.x * 0.5 + 0.5, 0.5 - p.y * 0.5 ); gl_Position = vec4( p, 0.0, 1.0 ); }" );
    fragment = shader( GL_FRAGMENT_SHADER, "#extension GL_OES_EGL_image_external : require\n"
                       "precision mediump float; varying highp vec2 uv; uniform samplerExternalOES t;"
                       "void main() { gl_FragColor = vec4( texture2D( t, uv ).rgb, 1.0 ); }" );
    program = glCreateProgram();
    glAttachShader( program, vertex );
    glAttachShader( program, fragment );
    glBindAttribLocation( program, 0, "p" );
    glLinkProgram( program );
    glGetProgramiv( program, GL_LINK_STATUS, &ok );
    if (!vertex || !fragment || !ok)
    {
        encoder_close();
        return 0;
    }
    glUseProgram( program );
    glVertexAttribPointer( 0, 2, GL_FLOAT, GL_FALSE, 0, corners );
    glEnableVertexAttribArray( 0 );
    glViewport( 0, 0, width, height );

    glGenTextures( ENCODER_BUFFERS, textures );
    for (int i = 0; i < count && i < ENCODER_BUFFERS; i++)
    {
        images[i] = create_image( egl, EGL_NO_CONTEXT, EGL_NATIVE_BUFFER_ANDROID, get_client_buffer( buffers[i] ), image_attribs );
        if (!images[i])
        {
            encoder_close();
            return 0;
        }
        glBindTexture( GL_TEXTURE_EXTERNAL_OES, textures[i] );
        /* pixel for pixel, unless the video is of another size */
        glTexParameteri( GL_TEXTURE_EXTERNAL_OES, GL_TEXTURE_MIN_FILTER, GL_LINEAR );
        glTexParameteri( GL_TEXTURE_EXTERNAL_OES, GL_TEXTURE_MAG_FILTER, GL_LINEAR );
        glTexParameteri( GL_TEXTURE_EXTERNAL_OES, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE );
        glTexParameteri( GL_TEXTURE_EXTERNAL_OES, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE );
        image_target( GL_TEXTURE_EXTERNAL_OES, images[i] );
    }
    LOG( "frames go into the encoder, %dx%d", width, height );
    return 1;
}

/* takes the fence; returns once the buffer is read, so that dwm.exe may draw into it again */
int encoder_draw( int index, int fence )
{
    struct timespec ts;
    EGLSyncKHR sync;
    int drawn;

    if (surface == EGL_NO_SURFACE)
    {
        if (fence != -1) close( fence );
        return 0;
    }
    if (fence != -1)
    {
        EGLint attribs[] = { EGL_SYNC_NATIVE_FENCE_FD_ANDROID, fence, EGL_NONE };

        if ((sync = create_sync( egl, EGL_SYNC_NATIVE_FENCE_ANDROID, attribs )) != EGL_NO_SYNC_KHR)
        {
            wait_sync( egl, sync, 0 );  /* the GPU waits, the fence is the sync's now */
            destroy_sync( egl, sync );
        }
        else
        {
            struct pollfd pfd = { .fd = fence, .events = POLLIN };
            poll( &pfd, 1, 100 );
            close( fence );
        }
    }
    glBindTexture( GL_TEXTURE_EXTERNAL_OES, textures[index] );
    glDrawArrays( GL_TRIANGLE_STRIP, 0, 4 );
    sync = create_sync( egl, EGL_SYNC_NATIVE_FENCE_ANDROID, NULL );
    clock_gettime( CLOCK_MONOTONIC, &ts );
    presentation_time( egl, surface, ts.tv_sec * 1000000000ll + ts.tv_nsec );
    if (!eglSwapBuffers( egl, surface ))  /* scrcpy is gone */
    {
        LOG( "the encoder is gone: %#x", eglGetError() );
        if (sync != EGL_NO_SYNC_KHR) destroy_sync( egl, sync );
        encoder_close();
        return 0;
    }
    if (sync != EGL_NO_SYNC_KHR)
    {
        if ((drawn = dup_fence( egl, sync )) >= 0)
        {
            struct pollfd pfd = { .fd = drawn, .events = POLLIN };
            poll( &pfd, 1, 100 );
            close( drawn );
        }
        destroy_sync( egl, sync );
    }
    return 1;
}
