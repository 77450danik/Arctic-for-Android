/* arcticvideo: between its Windows side and the phone's decoder (LGPL 2.1 or later) */
#include "windef.h"
#include "wine/unixlib.h"

enum video_codec { VIDEO_VP9, VIDEO_AV1 };

struct open_params
{
    enum video_codec codec;
    int width, height;
    UINT64 handle;        /* out: 0 if the phone has no decoder in hardware for it */
};

struct send_params
{
    UINT64 handle;
    const void *data;
    SIZE_T size;
    INT64 time;
    int wait;             /* ms, for room */
    BOOL taken;           /* out */
};

/* the next picture: peek tells its size, then get copies it out */
struct peek_params
{
    UINT64 handle;
    int wait;             /* ms */
    int width, height;    /* out, 0: none is ready */
    INT64 time;           /* out */
};

struct get_params
{
    UINT64 handle;
    BYTE *planes[3];      /* Y, U, V; NULL: it is thrown away */
    INT64 strides[3];
};

struct handle_params
{
    UINT64 handle;
};

enum video_funcs { unix_open, unix_send, unix_peek, unix_get, unix_flush, unix_close, unix_count };
