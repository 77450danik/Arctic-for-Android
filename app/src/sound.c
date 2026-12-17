/*
 * Arctic for Android: the sound of Windows, to the laptop
 *
 * winephone.drv sends each stream here as it plays, 48 kHz stereo float on a
 * socket of its own. They are mixed and go, as 16 bits, into the pipe that
 * the scrcpy server reads (OutputProvider "sound"). With nothing playing
 * nothing is sent, and the thread sleeps.
 */

#define _GNU_SOURCE
#include <jni.h>
#include <android/log.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#include "sound.h"

#define LOG(...) __android_log_print( ANDROID_LOG_INFO, "ArcticSound", __VA_ARGS__ )

#define RATE   48000
#define RING   (RATE / 2)            /* frames of a stream that can wait here */
#define AHEAD  (RATE * 15 / 1000)    /* that many before it starts: streams come in pieces of 10 ms */
#define TAIL   (RATE / 2)            /* silence after the last sound, so that nothing is cut on the laptop */
#define TICK   5000000               /* ns */

static struct stream
{
    int      fd;                     /* 0: free */
    int      playing, ended;
    uint32_t read, count;
    uint8_t  part[8];                /* of a frame that came in two pieces */
    uint32_t part_size;
    float    ring[RING][2];
} streams[24];

static pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t wake = PTHREAD_COND_INITIALIZER;
static int output = -1, running;

/* what came; 0 once the program closed its end */
static int receive( struct stream *s )
{
    uint8_t data[16384];

    for (;;)
    {
        ssize_t size;

        memcpy( data, s->part, s->part_size );
        size = recv( s->fd, data + s->part_size, sizeof(data) - s->part_size, MSG_DONTWAIT );
        if (!size) return 0;
        if (size < 0) return errno == EAGAIN || errno == EINTR;
        size += s->part_size;
        for (ssize_t i = 0; i + 8 <= size; i += 8)
        {
            if (s->count == RING)  /* nobody takes it: the oldest goes */
            {
                s->read = (s->read + 1) % RING;
                s->count--;
            }
            memcpy( s->ring[(s->read + s->count++) % RING], data + i, 8 );
        }
        s->part_size = size & 7;
        memcpy( s->part, data + size - s->part_size, s->part_size );
    }
}

static int16_t clip( float value )
{
    value *= 32767;
    return value > 32767 ? 32767 : value < -32768 ? -32768 : (int16_t)value;
}

static void *mix_thread( void *arg )
{
    uint64_t start = 0, sent = 0;
    uint64_t traced = 0;
    uint32_t quiet = TAIL;
    struct timespec now;
    int peak = 0;

    pthread_mutex_lock( &mutex );
    for (;;)
    {
        static float mix[RATE / 10][2];
        static int16_t out[RATE / 10][2];
        uint32_t frames;
        uint64_t time, due;
        int open = 0, sounding = 0;

        for (int i = 0; i < (int)(sizeof(streams) / sizeof(*streams)); i++)
        {
            struct stream *s = &streams[i];

            if (!s->fd) continue;
            open = 1;
            if (!s->ended && !receive( s )) s->ended = 1;
            if (s->count >= AHEAD || (s->ended && s->count)) s->playing = 1;
            if (s->playing) sounding = 1;
            else if (s->ended)
            {
                close( s->fd );
                s->fd = 0;
            }
        }
        if (!open && quiet >= TAIL)
        {
            pthread_cond_wait( &wake, &mutex );
            start = 0;
            continue;
        }
        clock_gettime( CLOCK_MONOTONIC, &now );
        time = now.tv_sec * 1000000000ull + now.tv_nsec;
        if (!start || (sounding && quiet >= TAIL))
        {
            start = time - TICK;
            sent = 0;
        }
        due = (time - start) * RATE / 1000000000;
        frames = due - sent > RATE / 10 ? RATE / 10 : due - sent;
        sent = due;
        quiet = sounding ? 0 : quiet < TAIL ? quiet + frames : quiet;

        if (quiet < TAIL && frames)
        {
            memset( mix, 0, frames * sizeof(*mix) );
            for (int i = 0; i < (int)(sizeof(streams) / sizeof(*streams)); i++)
            {
                struct stream *s = &streams[i];
                uint32_t n;

                if (!s->fd || !s->playing) continue;
                /* it waited here for long: back to the usual distance */
                if (s->count > AHEAD * 6)
                {
                    uint32_t drop = s->count - AHEAD * 2;
                    s->read = (s->read + drop) % RING;
                    s->count -= drop;
                }
                n = s->count < frames ? s->count : frames;
                for (uint32_t f = 0; f < n; f++)
                {
                    const float *from = s->ring[(s->read + f) % RING];
                    mix[f][0] += from[0];
                    mix[f][1] += from[1];
                }
                s->read = (s->read + n) % RING;
                if (!(s->count -= n)) s->playing = 0;
            }
            for (uint32_t f = 0; f < frames; f++)
            {
                out[f][0] = clip( mix[f][0] );
                out[f][1] = clip( mix[f][1] );
                if (abs( out[f][0] ) > peak) peak = abs( out[f][0] );
            }
            /* setprop log.tag.ArcticSound VERBOSE: how loud it is, also with nobody listening */
            if (time - traced > 500000000)
            {
                if (__android_log_is_loggable( ANDROID_LOG_VERBOSE, "ArcticSound", ANDROID_LOG_INFO ))
                    __android_log_print( ANDROID_LOG_VERBOSE, "ArcticSound", "peak %d", peak );
                traced = time;
                peak = 0;
            }
            if (output != -1 && write( output, out, frames * sizeof(*out) ) == -1 && errno == EPIPE)
            {
                LOG( "the laptop no longer listens" );
                close( output );
                output = -1;
            }
        }
        pthread_mutex_unlock( &mutex );
        {
            struct timespec tick = { 0, quiet < TAIL ? TICK : TICK * 2 };
            nanosleep( &tick, NULL );
        }
        pthread_mutex_lock( &mutex );
    }
    return NULL;
}

static void run(void)
{
    pthread_t thread;

    if (!running && !pthread_create( &thread, NULL, mix_thread, NULL )) running = 1;
    pthread_cond_signal( &wake );
}

int sound_stream( int fd )
{
    int ok = 0;

    pthread_mutex_lock( &mutex );
    for (int i = 0; i < (int)(sizeof(streams) / sizeof(*streams)) && !ok; i++)
    {
        if (streams[i].fd) continue;
        memset( &streams[i], 0, sizeof(streams[i]) );
        streams[i].fd = fd;
        ok = 1;
    }
    run();
    pthread_mutex_unlock( &mutex );
    return ok;
}

/* the end the scrcpy server reads; the one before it hears nothing more */
JNIEXPORT jint JNICALL Java_com_arctic_windows_Host_openSound( JNIEnv *env, jclass class )
{
    int fds[2];

    if (pipe2( fds, O_CLOEXEC )) return -1;
    fcntl( fds[1], F_SETFL, O_NONBLOCK );
    fcntl( fds[1], F_SETPIPE_SZ, 16384 );  /* 85 ms at most: late sound is worse than lost sound */
    pthread_mutex_lock( &mutex );
    if (output != -1) close( output );
    output = fds[1];
    pthread_mutex_unlock( &mutex );
    LOG( "the laptop listens" );
    return fds[0];
}
