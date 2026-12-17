/*
 * Video decoding by the phone's hardware, through its MediaCodec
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
#include <string.h>
#include <dlfcn.h>
#include <pthread.h>
#include <arm_neon.h>
#include <media/NdkMediaCodec.h>

#include "ntstatus.h"
#define WIN32_NO_STATUS
#include "windef.h"
#include "winbase.h"
#include "winternl.h"
#include "wine/debug.h"
#include "unixlib.h"

WINE_DEFAULT_DEBUG_CHANNEL(video);

/* libmediandk.so comes with the first video */
#define FUNCS \
    F(AMediaCodec_createDecoderByType) F(AMediaCodec_delete) F(AMediaCodec_configure) F(AMediaCodec_start) F(AMediaCodec_stop) \
    F(AMediaCodec_flush) F(AMediaCodec_getInputBuffer) F(AMediaCodec_getOutputBuffer) F(AMediaCodec_dequeueInputBuffer) \
    F(AMediaCodec_queueInputBuffer) F(AMediaCodec_dequeueOutputBuffer) F(AMediaCodec_getOutputFormat) F(AMediaCodec_releaseOutputBuffer) \
    F(AMediaCodec_getName) F(AMediaCodec_releaseName) F(AMediaFormat_new) F(AMediaFormat_delete) F(AMediaFormat_setInt32) \
    F(AMediaFormat_setString) F(AMediaFormat_getInt32) F(AMediaFormat_getRect)
#define F(f) static typeof(f) *p_##f;
FUNCS
#undef F

struct decoder
{
    AMediaCodec *codec;
    int width, height, stride, rows, left, top;  /* of its pictures */
    ssize_t ready;                               /* the one peek found, -1: none */
    AMediaCodecBufferInfo info;
    BOOL failed;
};

static BOOL load(void)
{
    static pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER;
    static int state;

    pthread_mutex_lock( &mutex );
    if (!state)
    {
        void *lib = dlopen( "libmediandk.so", RTLD_NOW ), *binder = dlopen( "libbinder_ndk.so", RTLD_NOW );
        void (*pool)(void) = binder ? dlsym( binder, "ABinderProcess_startThreadPool" ) : NULL;

        state = lib ? 1 : -1;
#define F(f) if (lib && !(p_##f = dlsym( lib, #f ))) state = -1;
        FUNCS
#undef F
        /* what the codec service answers comes on threads that only an application's own process has from the start */
        if (pool) pool();
        if (state < 0) ERR( "no media library\n" );
    }
    pthread_mutex_unlock( &mutex );
    return state > 0;
}

static void read_format( struct decoder *d )
{
    AMediaFormat *format = p_AMediaCodec_getOutputFormat( d->codec );
    int color = 0, left = 0, top = 0, right = -1, bottom = -1;

    p_AMediaFormat_getInt32( format, "width", &d->width );
    p_AMediaFormat_getInt32( format, "height", &d->height );
    d->stride = d->width;
    d->rows = d->height;
    p_AMediaFormat_getInt32( format, "stride", &d->stride );
    p_AMediaFormat_getInt32( format, "slice-height", &d->rows );
    p_AMediaFormat_getInt32( format, "color-format", &color );
    if (p_AMediaFormat_getRect( format, "crop", &left, &top, &right, &bottom ) && right > left && bottom > top)
    {
        d->width = right - left + 1;
        d->height = bottom - top + 1;
    }
    d->left = left;
    d->top = top;
    p_AMediaFormat_delete( format );
    TRACE( "%dx%d, stride %d, rows %d, format %#x\n", d->width, d->height, d->stride, d->rows, color );
    if (color != 21 /* COLOR_FormatYUV420SemiPlanar */)
    {
        ERR( "pictures of format %#x\n", color );
        d->failed = TRUE;
    }
}

static NTSTATUS video_open( void *args )
{
    struct open_params *params = args;
    struct decoder *d;
    AMediaFormat *format;
    const char *mime = params->codec == VIDEO_VP9 ? "video/x-vnd.on2.vp9" : "video/av01";
    char *name = NULL;
    BOOL software;

    params->handle = 0;
    if (!load() || !(d = calloc( 1, sizeof(*d) ))) return STATUS_SUCCESS;
    d->ready = -1;
    if (!(d->codec = p_AMediaCodec_createDecoderByType( mime ))) goto failed;
    p_AMediaCodec_getName( d->codec, &name );
    software = !name || strstr( name, ".android." );
    TRACE( "%s: %s\n", mime, debugstr_a( name ) );
    if (name) p_AMediaCodec_releaseName( d->codec, name );
    if (software) goto failed;  /* the program's own one is better */

    format = p_AMediaFormat_new();
    p_AMediaFormat_setString( format, "mime", mime );
    p_AMediaFormat_setInt32( format, "width", params->width );
    p_AMediaFormat_setInt32( format, "height", params->height );
    p_AMediaFormat_setInt32( format, "max-width", max( params->width, 1920 ) );
    p_AMediaFormat_setInt32( format, "max-height", max( params->height, 1080 ) );
    p_AMediaFormat_setInt32( format, "color-format", 21 );
    p_AMediaFormat_setInt32( format, "low-latency", 1 );
    p_AMediaFormat_setInt32( format, "priority", 0 );
    if (p_AMediaCodec_configure( d->codec, format, NULL, NULL, 0 ) || p_AMediaCodec_start( d->codec ))
    {
        p_AMediaFormat_delete( format );
        goto failed;
    }
    p_AMediaFormat_delete( format );
    params->handle = (UINT_PTR)d;
    return STATUS_SUCCESS;

failed:
    WARN( "no decoder for %s %dx%d\n", mime, params->width, params->height );
    if (d->codec) p_AMediaCodec_delete( d->codec );
    free( d );
    return STATUS_SUCCESS;
}

static NTSTATUS video_send( void *args )
{
    struct send_params *params = args;
    struct decoder *d = (struct decoder *)(UINT_PTR)params->handle;
    size_t size = 0;
    ssize_t index;
    uint8_t *buffer;

    params->taken = FALSE;
    if (d->failed) return STATUS_UNSUCCESSFUL;
    index = p_AMediaCodec_dequeueInputBuffer( d->codec, params->wait * 1000 );
    if (index == AMEDIACODEC_INFO_TRY_AGAIN_LATER) return STATUS_SUCCESS;
    if (index < 0 || !(buffer = p_AMediaCodec_getInputBuffer( d->codec, index, &size )) || size < params->size)
    {
        ERR( "a piece of %lu bytes is not taken: %ld, %zu\n", params->size, (long)index, size );
        d->failed = TRUE;
        return STATUS_UNSUCCESSFUL;
    }
    memcpy( buffer, params->data, params->size );
    if (p_AMediaCodec_queueInputBuffer( d->codec, index, 0, params->size, params->time, 0 ))
    {
        d->failed = TRUE;
        return STATUS_UNSUCCESSFUL;
    }
    params->taken = TRUE;
    return STATUS_SUCCESS;
}

static NTSTATUS video_peek( void *args )
{
    struct peek_params *params = args;
    struct decoder *d = (struct decoder *)(UINT_PTR)params->handle;

    params->width = params->height = 0;
    if (d->failed) return STATUS_UNSUCCESSFUL;
    while (d->ready == -1)
    {
        ssize_t index = p_AMediaCodec_dequeueOutputBuffer( d->codec, &d->info, params->wait * 1000 );

        if (index == AMEDIACODEC_INFO_TRY_AGAIN_LATER) return STATUS_SUCCESS;
        if (index == AMEDIACODEC_INFO_OUTPUT_FORMAT_CHANGED) read_format( d );
        else if (index >= 0 && !d->info.size) p_AMediaCodec_releaseOutputBuffer( d->codec, index, 0 );
        else if (index >= 0) d->ready = index;
        else if (index != AMEDIACODEC_INFO_OUTPUT_BUFFERS_CHANGED)
        {
            ERR( "the decoder failed: %ld\n", (long)index );
            d->failed = TRUE;
        }
        if (d->failed) return STATUS_UNSUCCESSFUL;
    }
    params->width = d->width;
    params->height = d->height;
    params->time = d->info.presentationTimeUs;
    return STATUS_SUCCESS;
}

/* Y as it is, and the pairs of U and V apart */
static NTSTATUS video_get( void *args )
{
    struct get_params *params = args;
    struct decoder *d = (struct decoder *)(UINT_PTR)params->handle;
    const uint8_t *data;
    size_t size = 0;

    if (d->ready == -1) return STATUS_UNSUCCESSFUL;
    data = p_AMediaCodec_getOutputBuffer( d->codec, d->ready, &size );
    if (params->planes[0] && data && d->info.size >= (size_t)d->stride * d->rows + (size_t)d->stride * (d->height / 2 - 1))
    {
        const uint8_t *y = data + d->info.offset, *uv = y + (size_t)d->stride * d->rows;
        const int half = (d->width + 1) / 2;

        y += (size_t)d->top * d->stride + d->left;
        uv += (size_t)(d->top / 2) * d->stride + (d->left & ~1);
        for (int row = 0; row < d->height; row++)
            memcpy( params->planes[0] + row * params->strides[0], y + (size_t)row * d->stride, d->width );
        for (int row = 0; row < (d->height + 1) / 2; row++)
        {
            const uint8_t *src = uv + (size_t)row * d->stride;
            uint8_t *u = params->planes[1] + row * params->strides[1], *v = params->planes[2] + row * params->strides[2];
            int x = 0;

            for (; x + 32 <= half; x += 32)
            {
                uint8x16x2_t a = vld2q_u8( src + x * 2 ), b = vld2q_u8( src + x * 2 + 32 );
                vst1q_u8( u + x, a.val[0] );
                vst1q_u8( u + x + 16, b.val[0] );
                vst1q_u8( v + x, a.val[1] );
                vst1q_u8( v + x + 16, b.val[1] );
            }
            for (; x < half; x++)
            {
                u[x] = src[x * 2];
                v[x] = src[x * 2 + 1];
            }
        }
    }
    else if (params->planes[0]) ERR( "a picture of %d bytes for %dx%d\n", d->info.size, d->stride, d->rows );
    p_AMediaCodec_releaseOutputBuffer( d->codec, d->ready, 0 );
    d->ready = -1;
    return STATUS_SUCCESS;
}

static NTSTATUS video_flush( void *args )
{
    struct handle_params *params = args;
    struct decoder *d = (struct decoder *)(UINT_PTR)params->handle;

    if (d->ready != -1) p_AMediaCodec_releaseOutputBuffer( d->codec, d->ready, 0 );
    d->ready = -1;
    if (p_AMediaCodec_flush( d->codec )) d->failed = TRUE;
    return STATUS_SUCCESS;
}

static NTSTATUS video_close( void *args )
{
    struct handle_params *params = args;
    struct decoder *d = (struct decoder *)(UINT_PTR)params->handle;

    p_AMediaCodec_stop( d->codec );
    p_AMediaCodec_delete( d->codec );
    free( d );
    return STATUS_SUCCESS;
}

const unixlib_entry_t __wine_unix_call_funcs[] = { video_open, video_send, video_peek, video_get, video_flush, video_close };
C_ASSERT( ARRAYSIZE(__wine_unix_call_funcs) == unix_count );
