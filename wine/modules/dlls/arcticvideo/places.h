/* tools/chrome-video.py wrote this: places of chrome.dll, by its build */
static const struct places
{
    UINT stamp, size;
    UINT buffer_time;  /* media::DecoderBuffer: its time, in microseconds */
    UINT dav1d_open;
    UINT dav1d_close;
    UINT dav1d_close_internal;
    UINT dav1d_flush;
    UINT dav1d_send_data;
    UINT dav1d_get_picture;
    UINT dav1d_picture_unref;
    UINT vpx_set_buffers;
    UINT vpx_decode;
    UINT vpx_get_frame;
    UINT vpx_destroy;
    UINT call_open;
    UINT call_close;
    UINT call_flush;
    UINT call_send;
    UINT call_picture;
    UINT call_unref;
    UINT call_decode;
    UINT call_frame;
    UINT call_destroy;
    UINT call_buffers[2];
} builds[] =
{
    {  /* 159.0.8154.108 */
        .stamp = 0x6b2077ac, .size = 0x11e14000, .buffer_time = 0x20,
        .dav1d_open = 0xa96f658,
        .dav1d_close = 0xa970b38,
        .dav1d_close_internal = 0xa96fb30,
        .dav1d_flush = 0xa9706d4,
        .dav1d_send_data = 0xa970018,
        .dav1d_get_picture = 0xa97014c,
        .dav1d_picture_unref = 0xa970b48,
        .vpx_set_buffers = 0xa8e22ec,
        .vpx_decode = 0xa8e2230,
        .vpx_get_frame = 0xa8e22a8,
        .vpx_destroy = 0xa8e23e8,
        .call_open = 0x69fc878,
        .call_close = 0x69fc89c,
        .call_flush = 0x69fc9b4,
        .call_send = 0x69fcc2c,
        .call_picture = 0x69fcb34,
        .call_unref = 0x69fcc04,
        .call_decode = 0x69fb7ec,
        .call_frame = 0x69fb868,
        .call_destroy = 0x695d93c,
        .call_buffers = { 0x5c2f414, 0x5c2f4a8 },
    },
};
