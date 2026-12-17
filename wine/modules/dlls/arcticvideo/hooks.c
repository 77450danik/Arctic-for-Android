/*
 * Video in Google Chrome by the phone's hardware
 *
 * Chrome for Windows decodes in hardware through Direct3D 11 alone, which is
 * not here: it draws with Vulkan. Its own decoders, dav1d for AV1 and libvpx
 * for VP9, are in chrome.dll; the calls its player makes to them are sent
 * here instead, and go to the phone's MediaCodec. Only those calls: pictures,
 * WebRTC and all else keep the libraries. The places are of one build of
 * Chrome (tools/chrome-video.py finds them by Google's symbols); in another
 * one, or for a video the phone cannot take, nothing changes.
 *
 * The decoder is fed several pictures ahead: one takes it 15 ms, but it works
 * on a few at a time. Each picture keeps its own time, so the sound stays
 * with it.
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 */

#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

#include "ntstatus.h"
#define WIN32_NO_STATUS
#include "windef.h"
#include "winbase.h"
#include "winternl.h"
#include "wine/debug.h"
#include "unixlib.h"
#include "places.h"

WINE_DEFAULT_DEBUG_CHANNEL(video);

#define AHEAD 4          /* pictures in the decoder at once */
#define EAGAIN_ (-11)

static BYTE *chrome;
static const struct places *places;

/**********************************************************************
 *          dav1d (include/dav1d of 1.5)
 */

struct dav1d_props
{
    INT64  timestamp, duration, offset;
    SIZE_T size;
    const void *user_data;
    void  *user_ref;
};

struct dav1d_data
{
    const BYTE *data;
    SIZE_T      sz;
    void       *ref;
    struct dav1d_props m;
};

struct dav1d_picture
{
    void  *seq_hdr, *frame_hdr, *data[3];
    INT64  stride[2];
    int    w, h, layout, bpc;
    struct dav1d_props m;
    void  *content_light, *mastering_display, *itut_t35;
    SIZE_T n_itut_t35;
    void  *reserved[4], *refs[5], *reserved_ref[4], *ref, *allocator_data;
};
C_ASSERT( sizeof(struct dav1d_data) == 0x48 );
C_ASSERT( sizeof(struct dav1d_picture) == 0x110 );

struct dav1d_settings
{
    int    n_threads, max_frame_delay, apply_grain, operating_point, all_layers;
    unsigned int frame_size_limit;
    void  *cookie;                                               /* Dav1dPicAllocator */
    int    (*alloc)( struct dav1d_picture *pic, void *cookie );
    void   (*release)( struct dav1d_picture *pic, void *cookie );
};

/**********************************************************************
 *          libvpx (vpx_image.h, vpx_frame_buffer.h)
 */

struct vpx_image
{
    int    fmt, cs, range;
    unsigned int w, h, bit_depth, d_w, d_h, r_w, r_h, x_chroma_shift, y_chroma_shift;
    BYTE  *planes[4];
    int    stride[4], bps;
    void  *user_priv;
    BYTE  *img_data;
    int    img_data_owner, self_allocd;
    void  *fb_priv;
};
C_ASSERT( offsetof( struct vpx_image, fb_priv ) == 128 );

struct vpx_buffer
{
    BYTE  *data;
    SIZE_T size;
    void  *priv;
};

typedef int (*vpx_get_buffer)( void *priv, SIZE_T min_size, struct vpx_buffer *buffer );
typedef int (*vpx_release_buffer)( void *priv, struct vpx_buffer *buffer );

/**********************************************************************
 *          What is known of each decoder of Chrome
 */

enum state { UNDECIDED, HARDWARE, SOFTWARE };

struct context
{
    void      *ctx;           /* NULL: free */
    enum state state;
    UINT64     handle;
    int        waiting;       /* pictures in the decoder */
    INT64      last_time;
    /* dav1d */
    struct dav1d_settings settings;
    /* libvpx */
    vpx_get_buffer     get_buffer;
    vpx_release_buffer release_buffer;
    void              *buffer_priv;
    struct vpx_buffer  shown;  /* Chrome has taken it over by the next call */
    struct vpx_image   image;
    int        cs, range;
};

static struct context contexts[32];
static SRWLOCK lock = SRWLOCK_INIT;

static struct context *find_context( void *ctx, BOOL create )
{
    struct context *found = NULL;

    AcquireSRWLockExclusive( &lock );
    for (int i = 0; i < ARRAY_SIZE(contexts) && !found; i++) if (contexts[i].ctx == ctx) found = &contexts[i];
    for (int i = 0; i < ARRAY_SIZE(contexts) && !found && create; i++)
    {
        if (contexts[i].ctx) continue;
        found = &contexts[i];
        memset( found, 0, sizeof(*found) );
        found->ctx = ctx;
    }
    ReleaseSRWLockExclusive( &lock );
    return found;
}

static void decoder_open( struct context *c, enum video_codec codec, int width, int height )
{
    struct open_params params = { codec, width, height };

    c->state = SOFTWARE;
    if (width < 320 || height < 180) return;  /* not worth one of the phone's decoders */
    WINE_UNIX_CALL( unix_open, &params );
    if (!params.handle) return;
    c->handle = params.handle;
    c->state = HARDWARE;
    c->waiting = 0;
    MESSAGE( "video: %s %dx%d in hardware\n", codec == VIDEO_AV1 ? "AV1" : "VP9", width, height );
}

static void decoder_close( struct context *c )
{
    struct handle_params params = { c->handle };

    if (c->state == HARDWARE) WINE_UNIX_CALL( unix_close, &params );
    AcquireSRWLockExclusive( &lock );
    memset( c, 0, sizeof(*c) );
    ReleaseSRWLockExclusive( &lock );
}

static void decoder_give_up( struct context *c )
{
    struct handle_params params = { c->handle };

    ERR( "back to software\n" );
    WINE_UNIX_CALL( unix_close, &params );
    c->state = SOFTWARE;
}

static void decoder_flush( struct context *c )
{
    struct handle_params params = { c->handle };

    WINE_UNIX_CALL( unix_flush, &params );
    c->waiting = 0;
}

static BOOL decoder_send( struct context *c, const BYTE *data, SIZE_T size, INT64 time, BOOL shows )
{
    struct send_params params = { c->handle, data, size, time, 500 };

    if (WINE_UNIX_CALL( unix_send, &params ) || !params.taken) return FALSE;
    c->waiting += shows;
    return TRUE;
}

/* whether a picture is there: it is waited for only when enough are on their way */
static BOOL decoder_peek( struct context *c, struct peek_params *params, BOOL *failed )
{
    params->handle = c->handle;
    params->wait = c->waiting >= AHEAD ? 300 : 0;
    *failed = !!WINE_UNIX_CALL( unix_peek, params );
    if (*failed || !params->width)
    {
        if (params->wait && !*failed) c->waiting--;  /* it shows fewer than were sent */
        return FALSE;
    }
    if (c->waiting) c->waiting--;
    return TRUE;
}

/**********************************************************************
 *          AV1
 */

struct bits
{
    const BYTE *data;
    SIZE_T size, at;
};

static unsigned int get_bits( struct bits *b, int count )
{
    unsigned int value = 0;

    while (count--)
    {
        value = value << 1 | (b->at / 8 < b->size ? b->data[b->at / 8] >> (7 - (b->at & 7)) & 1 : 0);
        b->at++;
    }
    return value;
}

/* the size in the sequence header; FALSE: there is none. usable: 8 bits, 4:2:0 */
static BOOL av1_sequence( const BYTE *data, SIZE_T size, int *width, int *height, BOOL *usable )
{
    while (size >= 2)
    {
        int type = data[0] >> 3 & 15, header = 1 + !!(data[0] & 4), shift = 0;
        SIZE_T length = 0;

        if (data[0] & 2)
        {
            do
            {
                if (header >= size || shift > 28) return FALSE;
                length |= (SIZE_T)(data[header] & 0x7f) << shift;
                shift += 7;
            } while (data[header++] & 0x80);
        }
        else length = size - header;
        if (header + length > size) return FALSE;
        if (type == 1)
        {
            struct bits b = { data + header, length };
            unsigned int profile = get_bits( &b, 3 ), wbits, hbits, reduced, buffer_delay = 0, decoder_model = 0;

            get_bits( &b, 1 );  /* still picture */
            if ((reduced = get_bits( &b, 1 ))) get_bits( &b, 5 );  /* its level */
            else
            {
                unsigned int points, delay;

                if (get_bits( &b, 1 ))  /* timing */
                {
                    get_bits( &b, 32 );
                    get_bits( &b, 32 );
                    if (get_bits( &b, 1 ))
                    {
                        int zeros = 0;
                        while (zeros < 32 && !get_bits( &b, 1 )) zeros++;
                        get_bits( &b, zeros );
                    }
                    if ((decoder_model = get_bits( &b, 1 )))
                    {
                        buffer_delay = get_bits( &b, 5 ) + 1;
                        get_bits( &b, 32 );
                        get_bits( &b, 10 );
                    }
                }
                delay = get_bits( &b, 1 );
                points = get_bits( &b, 5 ) + 1;
                while (points--)
                {
                    get_bits( &b, 12 );
                    if (get_bits( &b, 5 ) > 7) get_bits( &b, 1 );
                    if (decoder_model && get_bits( &b, 1 )) get_bits( &b, buffer_delay * 2 + 1 );
                    if (delay && get_bits( &b, 1 )) get_bits( &b, 4 );
                }
            }
            wbits = get_bits( &b, 4 ) + 1;
            hbits = get_bits( &b, 4 ) + 1;
            *width = get_bits( &b, wbits ) + 1;
            *height = get_bits( &b, hbits ) + 1;
            if (!reduced && get_bits( &b, 1 )) get_bits( &b, 7 );  /* frame ids */
            get_bits( &b, 3 );  /* 128x128 superblocks, filter intra, intra edge */
            if (!reduced)
            {
                unsigned int order_hint, screen_content;

                get_bits( &b, 4 );  /* inter intra, masked, warped, dual filter */
                if ((order_hint = get_bits( &b, 1 ))) get_bits( &b, 2 );
                screen_content = get_bits( &b, 1 ) ? 2 : get_bits( &b, 1 );
                if (screen_content && !get_bits( &b, 1 )) get_bits( &b, 1 );
                if (order_hint) get_bits( &b, 3 );
            }
            get_bits( &b, 3 );  /* superres, cdef, restoration */
            *usable = !profile && !get_bits( &b, 1 ) /* 10 bits */ && !get_bits( &b, 1 ) /* no colour */;
            return TRUE;
        }
        data += header + length;
        size -= header + length;
    }
    return FALSE;
}

static int hook_av1_open( void **out, const struct dav1d_settings *settings )
{
    int (*open)( void **, const struct dav1d_settings * ) = (void *)(chrome + places->dav1d_open);
    int ret = open( out, settings );
    struct context *c;

    if (!ret && *out && (c = find_context( *out, TRUE ))) c->settings = *settings;
    return ret;
}

static void hook_av1_close( void **ctx )
{
    void (*close_internal)( void **, int ) = (void *)(chrome + places->dav1d_close_internal);
    struct context *c;

    if (!ctx) return;
    if (*ctx && (c = find_context( *ctx, FALSE ))) decoder_close( c );
    close_internal( ctx, 1 );
}

static void hook_av1_flush( void *ctx )
{
    void (*flush)( void * ) = (void *)(chrome + places->dav1d_flush);
    struct context *c = find_context( ctx, FALSE );

    if (c && c->state == HARDWARE) decoder_flush( c );
    else flush( ctx );
}

static int hook_av1_send( void *ctx, struct dav1d_data *data )
{
    int (*send)( void *, struct dav1d_data * ) = (void *)(chrome + places->dav1d_send_data);
    struct context *c = find_context( ctx, FALSE );

    if (c && c->state == UNDECIDED)
    {
        BOOL usable = FALSE;
        int width, height;

        if (av1_sequence( data->data, data->sz, &width, &height, &usable ))
        {
            if (usable && c->settings.alloc) decoder_open( c, VIDEO_AV1, width, height );
            else c->state = SOFTWARE;
        }
    }
    if (!c || c->state != HARDWARE) return send( ctx, data );
    if (!decoder_send( c, data->data, data->sz, data->m.timestamp, TRUE ))
    {
        decoder_give_up( c );
        return send( ctx, data );
    }
    data->sz = 0;  /* Chrome lets the rest of it go itself */
    return 0;
}

static int hook_av1_picture( void *ctx, struct dav1d_picture *pic )
{
    int (*get)( void *, struct dav1d_picture * ) = (void *)(chrome + places->dav1d_get_picture);
    struct context *c = find_context( ctx, FALSE );
    struct peek_params peek;
    struct get_params params;
    BOOL failed;

    if (!c || c->state != HARDWARE) return get( ctx, pic );
    if (!decoder_peek( c, &peek, &failed ))
    {
        if (failed) decoder_give_up( c );
        return EAGAIN_;
    }
    memset( pic, 0, sizeof(*pic) );
    pic->w = peek.width;
    pic->h = peek.height;
    pic->layout = 1;  /* I420 */
    pic->bpc = 8;
    pic->m.timestamp = peek.time;
    memset( &params, 0, sizeof(params) );
    params.handle = c->handle;
    if (c->settings.alloc( pic, c->settings.cookie ))
    {
        WINE_UNIX_CALL( unix_get, &params );
        memset( pic, 0, sizeof(*pic) );
        return EAGAIN_;
    }
    for (int i = 0; i < 3; i++)
    {
        params.planes[i] = pic->data[i];
        params.strides[i] = pic->stride[!!i];
    }
    WINE_UNIX_CALL( unix_get, &params );
    pic->ref = c;  /* ours: hook_av1_unref */
    return 0;
}

static void hook_av1_unref( struct dav1d_picture *pic )
{
    void (*unref)( struct dav1d_picture * ) = (void *)(chrome + places->dav1d_picture_unref);

    if (pic && (BYTE *)pic->ref >= (BYTE *)contexts && (BYTE *)pic->ref < (BYTE *)(contexts + ARRAY_SIZE(contexts)))
    {
        struct context *c = pic->ref;

        if (c->settings.release) c->settings.release( pic, c->settings.cookie );
        memset( pic, 0, sizeof(*pic) );
    }
    else unref( pic );
}

/**********************************************************************
 *          VP9
 */

struct vp9_frame
{
    BOOL key, shown, usable;
    int  width, height, cs, range;
};

static BOOL vp9_frame( const BYTE *data, SIZE_T size, struct vp9_frame *f )
{
    struct bits b = { data, size };
    unsigned int profile;

    memset( f, 0, sizeof(*f) );
    if (!size || get_bits( &b, 2 ) != 2) return FALSE;
    profile = get_bits( &b, 1 );
    profile |= get_bits( &b, 1 ) << 1;
    f->usable = !profile;
    if (profile == 3) get_bits( &b, 1 );
    if (get_bits( &b, 1 ))  /* one that was decoded before */
    {
        f->shown = TRUE;
        return TRUE;
    }
    f->key = !get_bits( &b, 1 );
    f->shown = get_bits( &b, 1 );
    get_bits( &b, 1 );
    if (!f->key || profile) return TRUE;
    if (get_bits( &b, 24 ) != 0x498342) return FALSE;
    f->cs = get_bits( &b, 3 );
    f->range = f->cs == 7 || get_bits( &b, 1 );
    f->width = get_bits( &b, 16 ) + 1;
    f->height = get_bits( &b, 16 ) + 1;
    return TRUE;
}

/* a packet may be several frames, all but the last one not shown */
static BOOL vp9_packet( const BYTE *data, SIZE_T size, struct vp9_frame *first, BOOL *shows )
{
    BYTE last = size ? data[size - 1] : 0;

    if (!vp9_frame( data, size, first )) return FALSE;
    *shows = first->shown;
    if ((last & 0xe0) == 0xc0)
    {
        int count = (last & 7) + 1, bytes = (last >> 3 & 3) + 1, index = 2 + count * bytes;

        if (size >= index && data[size - index] == last)
        {
            const BYTE *p = data + size - index + 1;

            for (SIZE_T at = 0; count--;)
            {
                struct vp9_frame f;
                SIZE_T length = 0;

                for (int i = 0; i < bytes; i++) length |= (SIZE_T)*p++ << (i * 8);
                if (at + length > size) break;
                if (length && vp9_frame( data + at, length, &f ) && f.shown) *shows = TRUE;
                at += length;
            }
        }
    }
    return TRUE;
}

static int hook_vp9_buffers( void *ctx, vpx_get_buffer get, vpx_release_buffer release, void *priv )
{
    int (*set)( void *, vpx_get_buffer, vpx_release_buffer, void * ) = (void *)(chrome + places->vpx_set_buffers);
    struct context *c = find_context( ctx, TRUE );

    if (c)
    {
        c->get_buffer = get;
        c->release_buffer = release;
        c->buffer_priv = priv;
    }
    return set( ctx, get, release, priv );
}

static void let_go( struct context *c )
{
    if (c->shown.priv) c->release_buffer( c->buffer_priv, &c->shown );
    memset( &c->shown, 0, sizeof(c->shown) );
}

/* buffer is media::DecoderBuffer, from a register of the caller (see start) */
static int hook_vp9_decode( void *ctx, const BYTE *data, unsigned int size, void *priv, long deadline, BYTE *buffer )
{
    int (*decode)( void *, const BYTE *, unsigned int, void *, long ) = (void *)(chrome + places->vpx_decode);
    struct context *c = find_context( ctx, FALSE );
    struct vp9_frame f;
    BOOL shows = TRUE;
    INT64 time;

    if (!c || c->state == SOFTWARE || !data || !size) return decode( ctx, data, size, priv, deadline );
    let_go( c );
    if (!vp9_packet( data, size, &f, &shows )) memset( &f, 0, sizeof(f) );
    if (f.key)
    {
        if (c->state == UNDECIDED && f.width)
        {
            if (f.usable && c->get_buffer) decoder_open( c, VIDEO_VP9, f.width, f.height );
            else c->state = SOFTWARE;
        }
        c->cs = f.cs;
        c->range = f.range;
    }
    if (c->state != HARDWARE) return decode( ctx, data, size, priv, deadline );
    time = *(INT64 *)(buffer + places->buffer_time);
    /* the viewer went elsewhere in the video: what is still inside is of the old place */
    if (f.key && c->waiting && (time < c->last_time || time > c->last_time + 1000000)) decoder_flush( c );
    c->last_time = time;
    if (decoder_send( c, data, size, time, shows )) return 0;
    decoder_give_up( c );
    return decode( ctx, data, size, priv, deadline );
}

static struct vpx_image *hook_vp9_picture( void *ctx, const void **iter, BYTE *buffer )
{
    struct vpx_image *(*get)( void *, const void ** ) = (void *)(chrome + places->vpx_get_frame);
    struct context *c = find_context( ctx, FALSE );
    struct peek_params peek;
    struct get_params params = { 0 };
    int stride, half, rows;
    BOOL failed;

    if (!c || c->state != HARDWARE) return get( ctx, iter );
    if (*iter) return NULL;
    if (!decoder_peek( c, &peek, &failed ))
    {
        if (failed) decoder_give_up( c );
        return NULL;
    }
    *iter = c;
    let_go( c );
    params.handle = c->handle;
    stride = (peek.width + 63) & ~63;
    half = stride / 2;
    rows = (peek.height + 1) & ~1;
    if (c->get_buffer( c->buffer_priv, (SIZE_T)stride * rows * 3 / 2, &c->shown ) || !c->shown.data)
    {
        memset( &c->shown, 0, sizeof(c->shown) );
        WINE_UNIX_CALL( unix_get, &params );
        return NULL;
    }
    params.planes[0] = c->shown.data;
    params.planes[1] = params.planes[0] + (SIZE_T)stride * rows;
    params.planes[2] = params.planes[1] + (SIZE_T)half * rows / 2;
    params.strides[0] = stride;
    params.strides[1] = params.strides[2] = half;
    WINE_UNIX_CALL( unix_get, &params );

    memset( &c->image, 0, sizeof(c->image) );
    c->image.fmt = 0x102;  /* I420 */
    c->image.cs = c->cs;
    c->image.range = c->range;
    c->image.w = stride;
    c->image.h = rows;
    c->image.bit_depth = 8;
    c->image.d_w = c->image.r_w = peek.width;
    c->image.d_h = c->image.r_h = peek.height;
    c->image.x_chroma_shift = c->image.y_chroma_shift = 1;
    c->image.bps = 12;
    for (int i = 0; i < 3; i++)
    {
        c->image.planes[i] = params.planes[i];
        c->image.stride[i] = params.strides[i];
    }
    c->image.fb_priv = c->shown.priv;
    *(INT64 *)(buffer + places->buffer_time) = peek.time;  /* where Chrome takes the picture's time from */
    return &c->image;
}

static int hook_vp9_destroy( void *ctx )
{
    int (*destroy)( void * ) = (void *)(chrome + places->vpx_destroy);
    struct context *c = find_context( ctx, FALSE );

    if (c)
    {
        let_go( c );
        decoder_close( c );
    }
    return destroy( ctx );
}

/**********************************************************************
 *          The calls of chrome.dll
 */

static UINT *island;
static int island_used;

/* a jump near chrome.dll: its calls reach 128 MB. extra is an instruction before it */
static UINT *make_jump( void *target, UINT extra )
{
    UINT *code = island + island_used;

    code[0] = extra ? extra : 0xd503201f;  /* nop */
    code[1] = 0x58000070;                  /* ldr x16, code + 4 */
    code[2] = 0xd61f0200;                  /* br x16 */
    memcpy( code + 4, &target, sizeof(target) );
    island_used += 6;
    return code;
}

/* the call at rva, which must be one of function, goes to code */
static BOOL patch( UINT rva, UINT function, const UINT *code, BOOL write )
{
    UINT *place = (UINT *)(chrome + rva), old = *place;
    INT64 distance = ((INT64)code - (INT64)place) / 4;
    DWORD protect;

    if (!write && ((old & 0x7c000000) != 0x14000000 || (INT64)rva / 4 + ((INT)(old << 6) >> 6) != function / 4)) return FALSE;
    if (distance >= 1 << 25 || distance < -(1 << 25)) return FALSE;
    if (!write) return TRUE;
    if (!VirtualProtect( place, 4, PAGE_EXECUTE_READWRITE, &protect )) return FALSE;
    InterlockedExchange( (LONG *)place, (old & 0xfc000000) | (distance & 0x3ffffff) );
    VirtualProtect( place, 4, protect, &protect );
    FlushInstructionCache( GetCurrentProcess(), place, 4 );
    return TRUE;
}

static BOOL start(void)
{
    const IMAGE_NT_HEADERS *nt;
    DWORD protect;
    BYTE *at;

    if (!(chrome = (BYTE *)GetModuleHandleW( L"chrome.dll" ))) return FALSE;
    nt = (const IMAGE_NT_HEADERS *)(chrome + ((const IMAGE_DOS_HEADER *)chrome)->e_lfanew);
    for (int i = 0; i < ARRAY_SIZE(builds) && !places; i++)
        if (builds[i].stamp == nt->FileHeader.TimeDateStamp && builds[i].size == nt->OptionalHeader.SizeOfImage) places = &builds[i];
    if (!places)
    {
        MESSAGE( "video: another Chrome, %#lx %#lx: decoding in software\n", nt->FileHeader.TimeDateStamp, nt->OptionalHeader.SizeOfImage );
        return FALSE;
    }
    if (__wine_init_unix_call()) return FALSE;
    for (at = chrome - 0x10000; at > chrome - 0x1000000 && !island; at -= 0x10000)
        island = VirtualAlloc( at, 0x1000, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE );
    if (!island)
    {
        MESSAGE( "video: no room next to chrome.dll: decoding in software\n" );
        return FALSE;
    }
    {
        /* mov x5, x21 and mov x2, x21: the compiler keeps the DecoderBuffer there (tools/chrome-video.py checks it) */
        const UINT *open = make_jump( hook_av1_open, 0 ), *close = make_jump( hook_av1_close, 0 ), *flush = make_jump( hook_av1_flush, 0 );
        const UINT *send = make_jump( hook_av1_send, 0 ), *picture = make_jump( hook_av1_picture, 0 ), *unref = make_jump( hook_av1_unref, 0 );
        const UINT *buffers = make_jump( hook_vp9_buffers, 0 ), *decode = make_jump( hook_vp9_decode, 0xaa1503e5 );
        const UINT *frame = make_jump( hook_vp9_picture, 0xaa1503e2 ), *destroy = make_jump( hook_vp9_destroy, 0 );
        const struct { UINT at, function; const UINT *code; } calls[] =
        {
            { places->call_open, places->dav1d_open, open }, { places->call_close, places->dav1d_close, close },
            { places->call_flush, places->dav1d_flush, flush }, { places->call_send, places->dav1d_send_data, send },
            { places->call_picture, places->dav1d_get_picture, picture }, { places->call_unref, places->dav1d_picture_unref, unref },
            { places->call_buffers[0], places->vpx_set_buffers, buffers }, { places->call_buffers[1], places->vpx_set_buffers, buffers },
            { places->call_decode, places->vpx_decode, decode }, { places->call_frame, places->vpx_get_frame, frame },
            { places->call_destroy, places->vpx_destroy, destroy },
        };

        VirtualProtect( island, 0x1000, PAGE_EXECUTE_READ, &protect );
        FlushInstructionCache( GetCurrentProcess(), island, 0x1000 );
        for (int i = 0; i < ARRAY_SIZE(calls); i++)  /* all of them, or none */
        {
            if (patch( calls[i].at, calls[i].function, calls[i].code, FALSE )) continue;
            MESSAGE( "video: %#x of chrome.dll is something else: decoding in software\n", calls[i].at );
            return FALSE;
        }
        for (int i = 0; i < ARRAY_SIZE(calls); i++) patch( calls[i].at, calls[i].function, calls[i].code, TRUE );
        /* a decoder is closed from code that others share too: the whole of dav1d_close (cbnz, ret, mov, b) */
        {
            UINT *whole = (UINT *)(chrome + places->dav1d_close), jump[4] = { 0x58000050, 0xd61f0200 };
            void *target = hook_av1_close;

            memcpy( jump + 2, &target, sizeof(target) );
            if (whole[0] == 0xb5000040 && whole[1] == 0xd65f03c0 && VirtualProtect( whole, sizeof(jump), PAGE_EXECUTE_READWRITE, &protect ))
            {
                memcpy( whole, jump, sizeof(jump) );
                VirtualProtect( whole, sizeof(jump), protect, &protect );
                FlushInstructionCache( GetCurrentProcess(), whole, sizeof(jump) );
            }
        }
    }
    TRACE( "ready\n" );
    return TRUE;
}

BOOL WINAPI DllMain( HINSTANCE instance, DWORD reason, void *reserved )
{
    if (reason == DLL_PROCESS_ATTACH)
    {
        DisableThreadLibraryCalls( instance );
        start();
    }
    return TRUE;
}
