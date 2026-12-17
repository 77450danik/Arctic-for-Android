/*
 * Arctic for Android: what Windows asks of the phone
 *
 * Android hides the load of the processor, the disk, the graphics chip and the
 * network from applications, but shows it to adb. The scrcpy server runs as adb's
 * user: it answers here through two pipes (OutputProvider "phone"), when it is
 * asked and only then. What the application itself knows (the kind of network, the
 * size of the storage) comes from SessionService.
 *
 * The session also goes back to the faster cores here. wine/boost.c starts it on
 * them, but whenever Android moves the application to another group of processes
 * (it slept, another window came in front) the kernel gives every process all the
 * cores again, and the thousand short requests of a window that opens end up on the
 * slowest ones: Explorer took 2 s to open instead of half a second.
 */

#define _GNU_SOURCE
#include <jni.h>
#include <EGL/egl.h>
#include <GLES2/gl2.h>
#include <android/log.h>
#include <ctype.h>
#include <dirent.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <time.h>

#include "../../wine/modules/include/wine/arctic_surface.h"
#include "phone.h"

#define LOG(...) __android_log_print( ANDROID_LOG_INFO, "ArcticPhone", __VA_ARGS__ )

#define ANSWER_MAX 65536

static pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER;
static int ask = -1, answer = -1;    /* the pipes to the scrcpy server */
static char network[256], storage[256];

/* what the server is asked by one letter, and for how long its answer is good, in ms */
static struct question
{
    const char *name;
    char letter;
    int good;
    char *text;
    uint64_t time;
} questions[] =
{
    { "stat", 's', 200 }, { "diskstats", 'd', 200 }, { "netdev", 'n', 200 }, { "gpu", 'g', 200 }, { "wifi", 'w', 60000 },
};

static uint64_t now_ms(void)
{
    struct timespec ts;

    clock_gettime( CLOCK_MONOTONIC, &ts );
    return ts.tv_sec * 1000ull + ts.tv_nsec / 1000000;
}

static void hang_up(void)
{
    if (ask != -1) close( ask );
    if (answer != -1) close( answer );
    ask = answer = -1;
}

static int read_all( void *data, size_t size )
{
    char *p = data;

    while (size)
    {
        struct pollfd pfd = { .fd = answer, .events = POLLIN };
        ssize_t ret;

        if (poll( &pfd, 1, 1500 ) <= 0) return 0;
        if ((ret = read( answer, p, size )) <= 0) return 0;
        p += ret;
        size -= ret;
    }
    return 1;
}

/* with the mutex; what it says stays the question's */
static const char *ask_server( struct question *q )
{
    uint32_t size;
    char *text;

    if (q->text && now_ms() - q->time < q->good) return q->text;
    if (ask == -1) return NULL;
    if (write( ask, &q->letter, 1 ) != 1 || !read_all( &size, sizeof(size) ) || size > ANSWER_MAX ||
        !(text = malloc( size + 1 )))
    {
        LOG( "the server does not answer" );
        hang_up();
        return NULL;
    }
    if (!read_all( text, size ))
    {
        free( text );
        hang_up();
        return NULL;
    }
    text[size] = 0;
    free( q->text );
    q->text = text;
    q->time = now_ms();
    return text;
}

/* the name of the graphics chip, as its driver says it */
static const char *renderer(void)
{
    static char name[128];
    const EGLint config_attr[] = { EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT, EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_NONE };
    const EGLint context_attr[] = { EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE }, size[] = { EGL_WIDTH, 1, EGL_HEIGHT, 1, EGL_NONE };
    EGLDisplay display;
    EGLContext context;
    EGLSurface surface;
    EGLConfig config;
    EGLint count = 0;

    if (name[0]) return name;
    display = eglGetDisplay( EGL_DEFAULT_DISPLAY );
    if (!eglInitialize( display, NULL, NULL ) || !eglChooseConfig( display, config_attr, &config, 1, &count ) || !count) return name;
    context = eglCreateContext( display, config, EGL_NO_CONTEXT, context_attr );
    surface = eglCreatePbufferSurface( display, config, size );
    if (eglMakeCurrent( display, surface, surface, context ))
    {
        const char *text = (const char *)glGetString( GL_RENDERER );
        if (text) snprintf( name, sizeof(name), "%s", text );
        eglMakeCurrent( display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT );
    }
    if (surface != EGL_NO_SURFACE) eglDestroySurface( display, surface );
    if (context != EGL_NO_CONTEXT) eglDestroyContext( display, context );
    return name;
}

static void *serve_request( void *arg )
{
    int fd = (int)(intptr_t)arg;
    struct timeval limit = { 2, 0 };
    char name[16], *reply = NULL;
    const char *more = "", *text = NULL;
    uint32_t size = 0;

    setsockopt( fd, SOL_SOCKET, SO_RCVTIMEO, &limit, sizeof(limit) );
    if (arctic_read( fd, name, sizeof(name) )) goto done;
    name[sizeof(name) - 1] = 0;

    pthread_mutex_lock( &mutex );
    for (int i = 0; i < (int)(sizeof(questions) / sizeof(*questions)); i++)
        if (!strcmp( name, questions[i].name )) text = ask_server( &questions[i] );
    if (!strcmp( name, "gpu" ) && text) more = renderer();
    if (!strcmp( name, "wifi" )) more = network;
    if (!strcmp( name, "network" )) text = network;
    if (!strcmp( name, "storage" )) text = storage;
    if ((text || more[0]) && asprintf( &reply, "%s%s%s", text ? text : "", !strcmp( name, "gpu" ) ? "name " : "", more ) == -1)
        reply = NULL;
    pthread_mutex_unlock( &mutex );

    if (reply) size = strlen( reply );
    if (!arctic_write( fd, &size, sizeof(size) ) && size) arctic_write( fd, reply, size );
done:
    free( reply );
    close( fd );
    return NULL;
}

void phone_request( int fd )
{
    pthread_attr_t attr;
    pthread_t thread;

    /* the server may take a moment: whoever comes next does not wait for it */
    pthread_attr_init( &attr );
    pthread_attr_setdetachstate( &attr, PTHREAD_CREATE_DETACHED );
    if (pthread_create( &thread, &attr, serve_request, (void *)(intptr_t)fd )) close( fd );
    pthread_attr_destroy( &attr );
}

/* the ends of the scrcpy server: where it reads the questions, where it writes the answers */
JNIEXPORT jintArray JNICALL Java_com_arctic_windows_Host_openPhone( JNIEnv *env, jclass class )
{
    int in[2], out[2];
    jintArray ret;
    jint ends[2];

    if (pipe2( in, O_CLOEXEC )) return NULL;
    if (pipe2( out, O_CLOEXEC ))
    {
        close( in[0] );
        close( in[1] );
        return NULL;
    }
    pthread_mutex_lock( &mutex );
    hang_up();
    ask = in[1];
    answer = out[0];
    pthread_mutex_unlock( &mutex );
    LOG( "the server answers" );
    ends[0] = in[0];
    ends[1] = out[1];
    if ((ret = (*env)->NewIntArray( env, 2 ))) (*env)->SetIntArrayRegion( env, ret, 0, 2, ends );
    return ret;
}

static void set_text( JNIEnv *env, char *to, size_t size, jstring from )
{
    const char *text = (*env)->GetStringUTFChars( env, from, NULL );

    snprintf( to, size, "%s", text );
    (*env)->ReleaseStringUTFChars( env, from, text );
}

JNIEXPORT void JNICALL Java_com_arctic_windows_Host_setNetwork( JNIEnv *env, jclass class, jstring text )
{
    pthread_mutex_lock( &mutex );
    if (!network[0]) questions[4].time = 0;  /* after none, maybe another one, with another name */
    set_text( env, network, sizeof(network), text );
    pthread_mutex_unlock( &mutex );
}

JNIEXPORT void JNICALL Java_com_arctic_windows_Host_setStorage( JNIEnv *env, jclass class, jstring text )
{
    pthread_mutex_lock( &mutex );
    set_text( env, storage, sizeof(storage), text );
    pthread_mutex_unlock( &mutex );
}

/**********************************************************************
 *          The cores
 */

static pthread_cond_t woken = PTHREAD_COND_INITIALIZER;
static int awake, keeper;

/* all but the slowest kind, as wine/boost.c chooses; none when there is one kind */
static cpu_set_t fast_cores(void)
{
    long freq[64], slowest = 0;
    cpu_set_t fast;

    CPU_ZERO( &fast );
    for (int i = 0; i < 64; i++)
    {
        char path[96];
        FILE *f;

        freq[i] = 0;
        snprintf( path, sizeof(path), "/sys/devices/system/cpu/cpu%d/cpufreq/cpuinfo_max_freq", i );
        if (!(f = fopen( path, "re" ))) continue;
        if (fscanf( f, "%ld", &freq[i] ) != 1) freq[i] = 0;
        fclose( f );
        if (freq[i] && (!slowest || freq[i] < slowest)) slowest = freq[i];
    }
    for (int i = 0; i < 64; i++) if (freq[i] > slowest) CPU_SET( i, &fast );
    return fast;
}

static int keep_on( pid_t pid, const cpu_set_t *fast )
{
    char path[32];
    struct dirent *de;
    cpu_set_t now, left;
    DIR *dir;

    if (sched_getaffinity( pid, sizeof(now), &now )) return 0;
    CPU_XOR( &left, &now, fast );
    CPU_AND( &left, &left, &now );
    if (!CPU_COUNT( &left )) return 0;  /* only fast ones, maybe not all: Android keeps some from this group */
    snprintf( path, sizeof(path), "/proc/%d/task", pid );
    if (!(dir = opendir( path ))) return 0;
    while ((de = readdir( dir )))
        if (isdigit( de->d_name[0] )) sched_setaffinity( atoi( de->d_name ), sizeof(*fast), fast );
    closedir( dir );
    return 1;
}

static void *keep_cores( void *arg )
{
    const cpu_set_t fast = fast_cores();

    if (CPU_COUNT( &fast ) < 2) return NULL;
    pthread_mutex_lock( &mutex );
    for (;;)
    {
        struct timespec pause = { 2, 0 };
        struct dirent *de;
        int moved = 0;
        DIR *dir;

        while (!awake) pthread_cond_wait( &woken, &mutex );
        pthread_mutex_unlock( &mutex );
        /* Android shows here the processes of this application alone */
        if ((dir = opendir( "/proc" )))
        {
            while ((de = readdir( dir )))
            {
                pid_t pid = atoi( de->d_name );
                struct stat st;
                char path[32];

                if (pid <= 0 || pid == getpid()) continue;
                snprintf( path, sizeof(path), "/proc/%d", pid );
                if (!stat( path, &st ) && st.st_uid == getuid()) moved += keep_on( pid, &fast );
            }
            closedir( dir );
        }
        if (moved) LOG( "%d processes back on the fast cores", moved );
        nanosleep( &pause, NULL );
        pthread_mutex_lock( &mutex );
    }
    return NULL;
}

JNIEXPORT void JNICALL Java_com_arctic_windows_Host_keepFast( JNIEnv *env, jclass class, jboolean on )
{
    pthread_t thread;

    pthread_mutex_lock( &mutex );
    awake = on;
    if (on && !keeper && !pthread_create( &thread, NULL, keep_cores, NULL )) keeper = 1;
    pthread_cond_signal( &woken );
    pthread_mutex_unlock( &mutex );
}
