/*
 * Sound on Android: the speakers are the laptop's
 *
 * Every stream is made 48 kHz stereo float here and goes, as it plays, over
 * a socket of its own to the Android application, which mixes them and gives
 * the result to the scrcpy server (app/src/sound.c). The phone's own sound is
 * not touched. There is no sound card to ask how far it got: the clock says.
 *
 * Built on wineoss.drv, Copyright 2011 Andrew Eikum for CodeWeavers,
 * 2022 Huw Davies.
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
#include <math.h>
#include <pthread.h>

#include "ntstatus.h"
#define WIN32_NO_STATUS
#include "windef.h"
#include "winbase.h"
#include "winternl.h"
#include "initguid.h"
#include "audioclient.h"
#include "mmddk.h"

#include "wine/debug.h"
#include "wine/unixlib.h"
#include "wine/arctic_surface.h"
#include "../mmdevapi/unixlib.h"

WINE_DEFAULT_DEBUG_CHANNEL(phone);

#define RATE 48000

struct stream
{
    WAVEFORMATEXTENSIBLE *fmt;
    AUDCLNT_SHAREMODE share;
    UINT flags;
    HANDLE event, timer_thread;
    BOOL playing, please_quit;
    int fd;
    REFERENCE_TIME period;
    UINT32 period_frames, bufsize_frames, held_frames, lcl_offs_frames, tmp_buffer_frames;
    UINT64 written_frames, last_pos_frames;
    LONGLONG started, position_time;  /* in ticks of the performance counter */
    UINT64 played;                    /* frames since started */
    BYTE *local_buffer, *tmp_buffer;
    INT32 getbuf_last;                /* <0 when using tmp_buffer */
    float gain[2][8];                 /* what each channel gives to the left and the right one */
    float volume[8], target[8];
    double phase;                     /* between the last frame and the next one, for other rates */
    float last[2];
    float *out;
    UINT32 out_size;
    pthread_mutex_t lock;
};

static const REFERENCE_TIME def_period = 100000;
static const REFERENCE_TIME min_period = 50000;
static const char device_name[] = "laptop";

static struct stream *get_stream( stream_handle h ) { return (struct stream *)(UINT_PTR)h; }
static NTSTATUS not_implemented( void *args ) { return STATUS_SUCCESS; }

static NTSTATUS unlock_result( struct stream *stream, HRESULT *result, HRESULT value )
{
    *result = value;
    pthread_mutex_unlock( &stream->lock );
    return STATUS_SUCCESS;
}

static NTSTATUS test_connect_( void *args )
{
    struct test_connect_params *params = args;
    params->priority = getenv( "ARCTIC_HOST_SOCKET" ) ? Priority_Preferred : Priority_Unavailable;
    return STATUS_SUCCESS;
}

static NTSTATUS get_endpoint_ids_( void *args )
{
    static const WCHAR english[] = {'S','p','e','a','k','e','r','s',0};
    static const WCHAR ukrainian[] = {0x0414,0x0438,0x043d,0x0430,0x043c,0x0456,0x043a,0x0438,0};
    struct get_endpoint_ids_params *params = args;
    const char *lang = getenv( "LANG" );
    const WCHAR *name = lang && !strncmp( lang, "uk", 2 ) ? ukrainian : english;
    unsigned int size = sizeof(*params->endpoints) + sizeof(english) + sizeof(device_name) + 1;

    params->num = 0;
    params->default_idx = 0;
    params->result = S_OK;
    if (params->flow != eRender) return STATUS_SUCCESS;  /* no microphone */
    if (params->size < size)
    {
        params->size = size;
        params->result = HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER);
        return STATUS_SUCCESS;
    }
    params->endpoints->name = sizeof(*params->endpoints);
    params->endpoints->device = sizeof(*params->endpoints) + sizeof(english);
    memset( (char *)params->endpoints + params->endpoints->name, 0, sizeof(english) );
    lstrcpyW( (WCHAR *)((char *)params->endpoints + params->endpoints->name), name );
    strcpy( (char *)params->endpoints + params->endpoints->device, device_name );
    params->num = 1;
    return STATUS_SUCCESS;
}

static BOOL is_float( const WAVEFORMATEX *fmt )
{
    return fmt->wFormatTag == WAVE_FORMAT_IEEE_FLOAT ||
           (fmt->wFormatTag == WAVE_FORMAT_EXTENSIBLE && IsEqualGUID( &((const WAVEFORMATEXTENSIBLE *)fmt)->SubFormat, &KSDATAFORMAT_SUBTYPE_IEEE_FLOAT ));
}

static HRESULT check_format( const WAVEFORMATEX *fmt )
{
    const WAVEFORMATEXTENSIBLE *ext = (const WAVEFORMATEXTENSIBLE *)fmt;
    BOOL pcm = fmt->wFormatTag == WAVE_FORMAT_PCM ||
               (fmt->wFormatTag == WAVE_FORMAT_EXTENSIBLE && IsEqualGUID( &ext->SubFormat, &KSDATAFORMAT_SUBTYPE_PCM ));

    if (is_float( fmt ) ? fmt->wBitsPerSample != 32 : !pcm || (fmt->wBitsPerSample & 7) || !fmt->wBitsPerSample || fmt->wBitsPerSample > 32)
        return AUDCLNT_E_UNSUPPORTED_FORMAT;
    if (!fmt->nChannels || fmt->nChannels > 8 || fmt->nSamplesPerSec < 4000 || fmt->nSamplesPerSec > 384000)
        return AUDCLNT_E_UNSUPPORTED_FORMAT;
    if (fmt->wFormatTag == WAVE_FORMAT_EXTENSIBLE && (!fmt->nAvgBytesPerSec || !fmt->nBlockAlign || ext->Samples.wValidBitsPerSample > fmt->wBitsPerSample))
        return E_INVALIDARG;
    if (fmt->nBlockAlign != fmt->nChannels * fmt->wBitsPerSample / 8) return AUDCLNT_E_UNSUPPORTED_FORMAT;
    return S_OK;
}

static NTSTATUS is_format_supported_( void *args )
{
    struct is_format_supported_params *params = args;
    params->result = params->flow == eRender ? check_format( params->fmt_in ) : AUDCLNT_E_DEVICE_INVALIDATED;
    return STATUS_SUCCESS;
}

static NTSTATUS get_mix_format_( void *args )
{
    struct get_mix_format_params *params = args;
    WAVEFORMATEXTENSIBLE *fmt = params->fmt;

    fmt->Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE;
    fmt->Format.nChannels = 2;
    fmt->Format.nSamplesPerSec = RATE;
    fmt->Format.wBitsPerSample = 32;
    fmt->Format.nBlockAlign = 8;
    fmt->Format.nAvgBytesPerSec = RATE * 8;
    fmt->Format.cbSize = sizeof(*fmt) - sizeof(fmt->Format);
    fmt->Samples.wValidBitsPerSample = 32;
    fmt->dwChannelMask = KSAUDIO_SPEAKER_STEREO;
    fmt->SubFormat = KSDATAFORMAT_SUBTYPE_IEEE_FLOAT;
    params->result = params->flow == eRender ? S_OK : AUDCLNT_E_DEVICE_INVALIDATED;
    return STATUS_SUCCESS;
}

/* where the channels of a surround stream are heard */
static void set_gains( struct stream *stream )
{
    static const BYTE orders[9][8] = /* 0 left, 1 right, 2 both, 3 neither (low frequencies) */
        { {0}, {2}, {0,1}, {0,1,3}, {0,1,0,1}, {0,1,0,1,3}, {0,1,2,3,0,1}, {0,1,2,3,0,1,2}, {0,1,2,3,0,1,0,1} };
    UINT channels = stream->fmt->Format.nChannels;

    for (UINT i = 0; i < channels; i++)
    {
        BYTE side = orders[channels][i];
        float gain = i < 2 ? 1.0f : 0.707f;

        if (channels == 1) gain = 1.0f;
        stream->gain[0][i] = side == 0 || side == 2 ? gain : 0;
        stream->gain[1][i] = side == 1 || side == 2 ? gain : 0;
        stream->volume[i] = stream->target[i] = 1.0f;
    }
}

static NTSTATUS release_stream_( void *args )
{
    struct release_stream_params *params = args;
    struct stream *stream = get_stream( params->stream );
    SIZE_T size;

    if (stream->timer_thread)
    {
        stream->please_quit = TRUE;
        NtWaitForSingleObject( stream->timer_thread, FALSE, NULL );
        NtClose( stream->timer_thread );
    }
    if (stream->fd != -1) close( stream->fd );
    size = 0;
    if (stream->local_buffer) NtFreeVirtualMemory( GetCurrentProcess(), (void **)&stream->local_buffer, &size, MEM_RELEASE );
    size = 0;
    if (stream->tmp_buffer) NtFreeVirtualMemory( GetCurrentProcess(), (void **)&stream->tmp_buffer, &size, MEM_RELEASE );
    pthread_mutex_destroy( &stream->lock );
    free( stream->out );
    free( stream->fmt );
    free( stream );
    params->result = S_OK;
    return STATUS_SUCCESS;
}

static NTSTATUS create_stream_( void *args )
{
    struct create_stream_params *params = args;
    const WAVEFORMATEX *fmt = params->fmt;
    struct stream *stream;
    SIZE_T size;

    if (params->flow != eRender)
    {
        params->result = AUDCLNT_E_DEVICE_INVALIDATED;
        return STATUS_SUCCESS;
    }
    if (FAILED(params->result = check_format( fmt ))) return STATUS_SUCCESS;
    if (!(stream = calloc( 1, sizeof(*stream) )) || !(stream->fmt = calloc( 1, sizeof(*stream->fmt) )))
    {
        free( stream );
        params->result = E_OUTOFMEMORY;
        return STATUS_SUCCESS;
    }
    pthread_mutex_init( &stream->lock, NULL );
    memcpy( stream->fmt, fmt, fmt->wFormatTag == WAVE_FORMAT_EXTENSIBLE ? sizeof(*stream->fmt) : sizeof(*fmt) );
    stream->fd = -1;
    stream->share = params->share;
    stream->flags = params->flags;
    stream->period = params->period;
    stream->period_frames = (fmt->nSamplesPerSec * params->period + 5000000) / 10000000;
    stream->bufsize_frames = (fmt->nSamplesPerSec * params->duration + 5000000) / 10000000;
    if (stream->period_frames && params->share == AUDCLNT_SHAREMODE_EXCLUSIVE) stream->bufsize_frames -= stream->bufsize_frames % stream->period_frames;
    set_gains( stream );
    size = (SIZE_T)stream->bufsize_frames * fmt->nBlockAlign;
    if (!stream->period_frames || !size ||
        NtAllocateVirtualMemory( GetCurrentProcess(), (void **)&stream->local_buffer, 0, &size, MEM_COMMIT, PAGE_READWRITE ))
    {
        struct release_stream_params release = { (UINT_PTR)stream };

        stream->local_buffer = NULL;
        params->result = stream->period_frames ? E_OUTOFMEMORY : E_INVALIDARG;
        release_stream_( &release );
        return STATUS_SUCCESS;
    }
    *params->channel_count = fmt->nChannels;
    *params->stream = (UINT_PTR)stream;
    return STATUS_SUCCESS;
}

static float sample( const BYTE *p, UINT bits, BOOL is_float_ )
{
    switch (bits)
    {
    case 8:  return (p[0] - 128) / 128.0f;
    case 16: return *(const INT16 *)p / 32768.0f;
    case 24: return ((INT)((UINT)p[0] << 8 | (UINT)p[1] << 16 | (UINT)p[2] << 24)) / 2147483648.0f;
    default: return is_float_ ? *(const float *)p : *(const INT *)p / 2147483648.0f;
    }
}

/* the next frames of the buffer, as the laptop hears them */
static void play( struct stream *stream, UINT32 frames )
{
    const WAVEFORMATEX *fmt = &stream->fmt->Format;
    const UINT channels = fmt->nChannels, bytes = fmt->wBitsPerSample / 8;
    const double step = (double)fmt->nSamplesPerSec / RATE;
    const BOOL flt = is_float( fmt );
    UINT32 needed = frames / step + 4, count = 0;

    if (stream->out_size < needed)
    {
        free( stream->out );
        if (!(stream->out = malloc( needed * 2 * sizeof(float) )))
        {
            stream->out_size = 0;
            return;
        }
        stream->out_size = needed;
    }
    for (UINT32 i = 0; i < frames; i++)
    {
        const BYTE *p = stream->local_buffer + (SIZE_T)((stream->lcl_offs_frames + i) % stream->bufsize_frames) * fmt->nBlockAlign;
        float now[2] = { 0, 0 };

        for (UINT c = 0; c < channels; c++, p += bytes)
        {
            float value = sample( p, fmt->wBitsPerSample, flt );

            stream->volume[c] += (stream->target[c] - stream->volume[c]) * 0.01f;  /* no clicks */
            value *= stream->volume[c];
            now[0] += value * stream->gain[0][c];
            now[1] += value * stream->gain[1][c];
        }
        if (step == 1.0)
        {
            stream->out[count * 2] = now[0];
            stream->out[count++ * 2 + 1] = now[1];
        }
        else for (; stream->phase < 1.0 && count < needed; stream->phase += step, count++)
        {
            stream->out[count * 2] = stream->last[0] + (now[0] - stream->last[0]) * stream->phase;
            stream->out[count * 2 + 1] = stream->last[1] + (now[1] - stream->last[1]) * stream->phase;
        }
        if (step != 1.0) stream->phase -= 1.0;
        stream->last[0] = now[0];
        stream->last[1] = now[1];
    }
    stream->lcl_offs_frames = (stream->lcl_offs_frames + frames) % stream->bufsize_frames;
    stream->held_frames -= frames;

    if (stream->fd == -1)
    {
        UINT32 who = ARCTIC_HOST_SOUND;

        if ((stream->fd = arctic_connect( getenv( "ARCTIC_HOST_SOCKET" ) )) != -1 && arctic_write( stream->fd, &who, sizeof(who) ))
        {
            close( stream->fd );
            stream->fd = -1;
        }
    }
    /* never waited for: a listener that stopped loses the sound */
    if (stream->fd != -1 && count && send( stream->fd, stream->out, count * 2 * sizeof(float), MSG_NOSIGNAL | MSG_DONTWAIT ) == -1 &&
        errno != EAGAIN && errno != EINTR)
    {
        close( stream->fd );
        stream->fd = -1;
    }
}

static void timer_loop( void *args )
{
    struct stream *stream = args;
    LARGE_INTEGER delay, now, freq, next;

    pthread_mutex_lock( &stream->lock );
    NtQueryPerformanceCounter( &now, &freq );
    next = now;
    while (!stream->please_quit)
    {
        if (stream->playing)
        {
            UINT64 due = (now.QuadPart - stream->started) * stream->fmt->Format.nSamplesPerSec / freq.QuadPart;
            UINT32 frames = due > stream->played ? min( due - stream->played, stream->held_frames ) : 0;

            if (frames) play( stream, frames );
            stream->played += frames;
            stream->position_time = now.QuadPart;
            if (stream->played < due)  /* nothing more was there: it goes on from when there is */
            {
                stream->started = now.QuadPart;
                stream->played = 0;
            }
        }
        if (stream->event) NtSetEvent( stream->event, NULL );
        pthread_mutex_unlock( &stream->lock );

        next.QuadPart += stream->period * freq.QuadPart / 10000000;
        NtQueryPerformanceCounter( &now, NULL );
        if (next.QuadPart < now.QuadPart) next = now;
        delay.QuadPart = -((next.QuadPart - now.QuadPart) * 10000000 / freq.QuadPart) - 1;
        NtDelayExecution( FALSE, &delay );

        pthread_mutex_lock( &stream->lock );
        NtQueryPerformanceCounter( &now, NULL );
    }
    pthread_mutex_unlock( &stream->lock );
}

static NTSTATUS start_( void *args )
{
    static const WCHAR name[] = {'a','u','d','i','o','_','c','l','i','e','n','t','_','t','i','m','e','r',0};
    struct start_params *params = args;
    struct stream *stream = get_stream( params->stream );
    LARGE_INTEGER now;

    pthread_mutex_lock( &stream->lock );
    if ((stream->flags & AUDCLNT_STREAMFLAGS_EVENTCALLBACK) && !stream->event)
        return unlock_result( stream, &params->result, AUDCLNT_E_EVENTHANDLE_NOT_SET );
    if (stream->playing) return unlock_result( stream, &params->result, AUDCLNT_E_NOT_STOPPED );
    NtQueryPerformanceCounter( &now, NULL );
    stream->started = stream->position_time = now.QuadPart;
    stream->played = 0;
    stream->playing = TRUE;
    if (!stream->timer_thread) create_unix_thread( &stream->timer_thread, name, timer_loop, stream );
    return unlock_result( stream, &params->result, S_OK );
}

static NTSTATUS stop_( void *args )
{
    struct stop_params *params = args;
    struct stream *stream = get_stream( params->stream );

    pthread_mutex_lock( &stream->lock );
    if (!stream->playing) return unlock_result( stream, &params->result, S_FALSE );
    stream->playing = FALSE;
    return unlock_result( stream, &params->result, S_OK );
}

static NTSTATUS reset_( void *args )
{
    struct reset_params *params = args;
    struct stream *stream = get_stream( params->stream );

    pthread_mutex_lock( &stream->lock );
    if (stream->playing) return unlock_result( stream, &params->result, AUDCLNT_E_NOT_STOPPED );
    if (stream->getbuf_last) return unlock_result( stream, &params->result, AUDCLNT_E_BUFFER_OPERATION_PENDING );
    stream->written_frames = stream->last_pos_frames = 0;
    stream->held_frames = stream->lcl_offs_frames = 0;
    return unlock_result( stream, &params->result, S_OK );
}

static void silence( struct stream *stream, BYTE *buffer, UINT32 frames )
{
    memset( buffer, stream->fmt->Format.wBitsPerSample == 8 ? 128 : 0, (SIZE_T)frames * stream->fmt->Format.nBlockAlign );
}

static NTSTATUS get_render_buffer_( void *args )
{
    struct get_render_buffer_params *params = args;
    struct stream *stream = get_stream( params->stream );
    UINT32 write_pos, frames = params->frames;
    SIZE_T size;

    pthread_mutex_lock( &stream->lock );
    if (stream->getbuf_last) return unlock_result( stream, &params->result, AUDCLNT_E_OUT_OF_ORDER );
    if (!frames) return unlock_result( stream, &params->result, S_OK );
    if (stream->held_frames + frames > stream->bufsize_frames) return unlock_result( stream, &params->result, AUDCLNT_E_BUFFER_TOO_LARGE );

    write_pos = (stream->lcl_offs_frames + stream->held_frames) % stream->bufsize_frames;
    if (write_pos + frames > stream->bufsize_frames)
    {
        if (stream->tmp_buffer_frames < frames)
        {
            size = 0;
            if (stream->tmp_buffer) NtFreeVirtualMemory( GetCurrentProcess(), (void **)&stream->tmp_buffer, &size, MEM_RELEASE );
            stream->tmp_buffer = NULL;
            stream->tmp_buffer_frames = 0;
            size = (SIZE_T)frames * stream->fmt->Format.nBlockAlign;
            if (NtAllocateVirtualMemory( GetCurrentProcess(), (void **)&stream->tmp_buffer, 0, &size, MEM_COMMIT, PAGE_READWRITE ))
                return unlock_result( stream, &params->result, E_OUTOFMEMORY );
            stream->tmp_buffer_frames = frames;
        }
        *params->data = stream->tmp_buffer;
        stream->getbuf_last = -(INT32)frames;
    }
    else
    {
        *params->data = stream->local_buffer + (SIZE_T)write_pos * stream->fmt->Format.nBlockAlign;
        stream->getbuf_last = frames;
    }
    silence( stream, *params->data, frames );
    return unlock_result( stream, &params->result, S_OK );
}

static NTSTATUS release_render_buffer_( void *args )
{
    struct release_render_buffer_params *params = args;
    struct stream *stream = get_stream( params->stream );
    UINT32 written = params->written_frames, align = stream->fmt->Format.nBlockAlign, pos;

    pthread_mutex_lock( &stream->lock );
    if (!written)
    {
        stream->getbuf_last = 0;
        return unlock_result( stream, &params->result, S_OK );
    }
    if (!stream->getbuf_last) return unlock_result( stream, &params->result, AUDCLNT_E_OUT_OF_ORDER );
    if (written > abs( stream->getbuf_last )) return unlock_result( stream, &params->result, AUDCLNT_E_INVALID_SIZE );

    pos = (stream->lcl_offs_frames + stream->held_frames) % stream->bufsize_frames;
    if (stream->getbuf_last > 0)
    {
        if (params->flags & AUDCLNT_BUFFERFLAGS_SILENT) silence( stream, stream->local_buffer + (SIZE_T)pos * align, written );
    }
    else
    {
        UINT32 first = min( written, stream->bufsize_frames - pos );

        if (params->flags & AUDCLNT_BUFFERFLAGS_SILENT) silence( stream, stream->tmp_buffer, written );
        memcpy( stream->local_buffer + (SIZE_T)pos * align, stream->tmp_buffer, (SIZE_T)first * align );
        memcpy( stream->local_buffer, stream->tmp_buffer + (SIZE_T)first * align, (SIZE_T)(written - first) * align );
    }
    stream->held_frames += written;
    stream->written_frames += written;
    stream->getbuf_last = 0;
    return unlock_result( stream, &params->result, S_OK );
}

static NTSTATUS no_capture( void *args )
{
    struct release_capture_buffer_params *params = args;  /* the result of get_capture_buffer is at the same place */
    params->result = AUDCLNT_E_WRONG_ENDPOINT_TYPE;
    return STATUS_SUCCESS;
}

static NTSTATUS get_capture_buffer_( void *args )
{
    struct get_capture_buffer_params *params = args;
    params->result = AUDCLNT_E_WRONG_ENDPOINT_TYPE;
    return STATUS_SUCCESS;
}

static NTSTATUS get_device_period_( void *args )
{
    struct get_device_period_params *params = args;

    if (params->def_period) *params->def_period = def_period;
    if (params->min_period) *params->min_period = min_period;
    params->result = S_OK;
    return STATUS_SUCCESS;
}

static NTSTATUS get_buffer_size_( void *args )
{
    struct get_buffer_size_params *params = args;
    *params->frames = get_stream( params->stream )->bufsize_frames;
    params->result = S_OK;
    return STATUS_SUCCESS;
}

static NTSTATUS get_latency_( void *args )
{
    struct get_latency_params *params = args;
    *params->latency = get_stream( params->stream )->period + 6666;
    params->result = S_OK;
    return STATUS_SUCCESS;
}

static NTSTATUS get_current_padding_( void *args )
{
    struct get_current_padding_params *params = args;
    struct stream *stream = get_stream( params->stream );

    pthread_mutex_lock( &stream->lock );
    *params->padding = stream->held_frames;
    return unlock_result( stream, &params->result, S_OK );
}

static NTSTATUS get_next_packet_size_( void *args )
{
    struct get_next_packet_size_params *params = args;
    *params->frames = 0;
    params->result = AUDCLNT_E_WRONG_ENDPOINT_TYPE;
    return STATUS_SUCCESS;
}

static NTSTATUS get_frequency_( void *args )
{
    struct get_frequency_params *params = args;
    struct stream *stream = get_stream( params->stream );

    *params->freq = stream->fmt->Format.nSamplesPerSec;
    if (stream->share == AUDCLNT_SHAREMODE_SHARED) *params->freq *= stream->fmt->Format.nBlockAlign;
    params->result = S_OK;
    return STATUS_SUCCESS;
}

static NTSTATUS get_position_( void *args )
{
    struct get_position_params *params = args;
    struct stream *stream = get_stream( params->stream );
    LARGE_INTEGER now, freq;
    UINT64 pos;

    if (params->device)
    {
        params->result = E_NOTIMPL;
        return STATUS_SUCCESS;
    }
    pthread_mutex_lock( &stream->lock );
    NtQueryPerformanceCounter( &now, &freq );
    pos = max( stream->written_frames - stream->held_frames, stream->last_pos_frames );
    stream->last_pos_frames = pos;
    *params->pos = stream->share == AUDCLNT_SHAREMODE_SHARED ? pos * stream->fmt->Format.nBlockAlign : pos;
    /* the moment it was there: programs reckon from it how far the sound is now */
    if (params->qpctime) *params->qpctime = (stream->playing ? stream->position_time : now.QuadPart) * (INT64)10000000 / freq.QuadPart;
    return unlock_result( stream, &params->result, S_OK );
}

static NTSTATUS set_volumes_( void *args )
{
    struct set_volumes_params *params = args;
    struct stream *stream = get_stream( params->stream );

    pthread_mutex_lock( &stream->lock );
    for (UINT i = 0; i < stream->fmt->Format.nChannels; i++)
        stream->target[i] = params->master_volume * params->volumes[i] * params->session_volumes[i];
    pthread_mutex_unlock( &stream->lock );
    return STATUS_SUCCESS;
}

static NTSTATUS set_event_handle_( void *args )
{
    struct set_event_handle_params *params = args;
    struct stream *stream = get_stream( params->stream );

    pthread_mutex_lock( &stream->lock );
    if (!(stream->flags & AUDCLNT_STREAMFLAGS_EVENTCALLBACK)) return unlock_result( stream, &params->result, AUDCLNT_E_EVENTHANDLE_NOT_EXPECTED );
    if (stream->event) return unlock_result( stream, &params->result, HRESULT_FROM_WIN32(ERROR_INVALID_NAME) );
    stream->event = params->event;
    return unlock_result( stream, &params->result, S_OK );
}

static NTSTATUS is_started_( void *args )
{
    struct is_started_params *params = args;
    struct stream *stream = get_stream( params->stream );

    pthread_mutex_lock( &stream->lock );
    return unlock_result( stream, &params->result, stream->playing ? S_OK : S_FALSE );
}

static NTSTATUS get_prop_value_( void *args )
{
    struct get_prop_value_params *params = args;
    params->result = E_NOTIMPL;
    return STATUS_SUCCESS;
}

/* no MIDI and no auxiliary devices */
static NTSTATUS midi_message( void *args )
{
    struct midi_out_message_params *params = args;  /* as of midi_in_message */

    if (params->notify) params->notify->send_notify = FALSE;
    *params->err = params->msg == MODM_GETNUMDEVS || params->msg == MIDM_GETNUMDEVS || params->msg == DRVM_INIT || params->msg == DRVM_EXIT ?
                   MMSYSERR_NOERROR : MMSYSERR_NOTSUPPORTED;
    return STATUS_SUCCESS;
}

static NTSTATUS midi_notify_wait_( void *args )
{
    struct midi_notify_wait_params *params = args;
    *params->quit = TRUE;
    return STATUS_SUCCESS;
}

static NTSTATUS aux_message_( void *args )
{
    struct aux_message_params *params = args;
    *params->err = params->msg == AUXDM_GETNUMDEVS || params->msg == DRVM_INIT || params->msg == DRVM_EXIT ? MMSYSERR_NOERROR : MMSYSERR_NOTSUPPORTED;
    return STATUS_SUCCESS;
}

const unixlib_entry_t __wine_unix_call_funcs[] =
{
    not_implemented,  /* process_attach */
    not_implemented,  /* process_detach */
    not_implemented,  /* main_loop_start */
    not_implemented,  /* main_loop_stop */
    get_endpoint_ids_,
    create_stream_,
    release_stream_,
    start_,
    stop_,
    reset_,
    get_render_buffer_,
    release_render_buffer_,
    get_capture_buffer_,
    no_capture,
    is_format_supported_,
    not_implemented,  /* get_loopback_capture_device */
    get_mix_format_,
    get_device_period_,
    get_buffer_size_,
    get_latency_,
    get_current_padding_,
    get_next_packet_size_,
    get_frequency_,
    get_position_,
    set_volumes_,
    set_event_handle_,
    not_implemented,  /* set_sample_rate */
    test_connect_,
    is_started_,
    get_prop_value_,
    not_implemented,  /* midi_get_driver */
    not_implemented,  /* midi_init */
    not_implemented,  /* midi_release */
    midi_message,
    midi_message,
    midi_notify_wait_,
    aux_message_,
};

C_ASSERT(ARRAYSIZE(__wine_unix_call_funcs) == funcs_count);
