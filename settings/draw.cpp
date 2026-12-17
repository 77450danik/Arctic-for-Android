#include "draw.h"
#include <wincodec.h>

float scale = 1;
static HFONT fonts[F_COUNT];

bool Picture::create( int w, int h )
{
    BITMAPINFO info = {};

    if (bitmap && w == width && h == height) return true;
    destroy();
    if (w <= 0 || h <= 0) return false;
    info.bmiHeader.biSize = sizeof(info.bmiHeader);
    info.bmiHeader.biWidth = w;
    info.bmiHeader.biHeight = -h;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    dc = CreateCompatibleDC( nullptr );
    if (!(bitmap = CreateDIBSection( dc, &info, DIB_RGB_COLORS, (void **)&pixels, nullptr, 0 ))) return destroy(), false;
    SelectObject( dc, bitmap );
    SetBkMode( dc, TRANSPARENT );
    width = w;
    height = h;
    return true;
}

void Picture::destroy()
{
    if (dc) DeleteDC( dc );
    if (bitmap) DeleteObject( bitmap );
    dc = nullptr;
    bitmap = nullptr;
    pixels = nullptr;
    width = height = 0;
}

/* c over the pixel, as much of it as cover says */
static inline void blend( uint32_t *pixel, Color c, float cover )
{
    uint32_t a = (uint32_t)((c >> 24) * cover + 0.5f), d = *pixel, rb, g;

    if (!a) return;
    if (a >= 255)
    {
        *pixel = c | 0xff000000;
        return;
    }
    rb = ((c & 0xff00ff) * a + (d & 0xff00ff) * (255 - a) + 0x800080) >> 8;
    g = ((c & 0x00ff00) * a + (d & 0x00ff00) * (255 - a) + 0x008000) >> 8;
    *pixel = 0xff000000 | (rb & 0xff00ff) | (g & 0x00ff00);
}

static inline float clamp01( float v )
{
    return v < 0 ? 0 : v > 1 ? 1 : v;
}

/* the distance from a rounded rectangle, negative inside */
static inline float box( float x, float y, float cx, float cy, float hw, float hh, float radius )
{
    float qx = fabsf( x - cx ) - hw + radius, qy = fabsf( y - cy ) - hh + radius;
    float ox = qx > 0 ? qx : 0, oy = qy > 0 ? qy : 0;

    return sqrtf( ox * ox + oy * oy ) + (qx > qy ? (qx < 0 ? qx : 0) : (qy < 0 ? qy : 0)) - radius;
}

struct Span { int left, top, right, bottom; };

static Span clip_to( const Picture &p, float left, float top, float right, float bottom )
{
    Span s = { (int)floorf( left ) - 1, (int)floorf( top ) - 1, (int)ceilf( right ) + 1, (int)ceilf( bottom ) + 1 };

    if (s.left < 0) s.left = 0;
    if (s.top < 0) s.top = 0;
    if (s.right > p.width) s.right = p.width;
    if (s.bottom > p.height) s.bottom = p.height;
    return s;
}

void fill( Picture &p, const RECT &r, Color c )
{
    round_rect( p, r.left, r.top, r.right, r.bottom, 0, c );
}

void round_rect( Picture &p, float left, float top, float right, float bottom, float radius, Color c )
{
    Span s = clip_to( p, left, top, right, bottom );
    float cx = (left + right) / 2, cy = (top + bottom) / 2, hw = (right - left) / 2, hh = (bottom - top) / 2;

    for (int y = s.top; y < s.bottom; y++)
    {
        uint32_t *row = p.pixels + (size_t)y * p.width;
        /* between the corners only the first and the last pixels have an edge */
        bool middle = y > top + radius + 1 && y < bottom - radius - 2;
        int inner_left = (int)ceilf( left ) + 1, inner_right = (int)floorf( right ) - 1;

        for (int x = s.left; x < s.right; x++)
        {
            if (middle && x >= inner_left && x < inner_right) blend( row + x, c, 1 );
            else blend( row + x, c, clamp01( 0.5f - box( x + 0.5f, y + 0.5f, cx, cy, hw, hh, radius ) ) );
        }
    }
}

void round_frame( Picture &p, float left, float top, float right, float bottom, float radius, float width, Color c )
{
    Span s = clip_to( p, left, top, right, bottom );
    float cx = (left + right) / 2, cy = (top + bottom) / 2, hw = (right - left) / 2, hh = (bottom - top) / 2;

    for (int y = s.top; y < s.bottom; y++)
    {
        uint32_t *row = p.pixels + (size_t)y * p.width;
        bool middle = y > top + radius + width + 1 && y < bottom - radius - width - 2;

        for (int x = s.left; x < s.right; x++)
        {
            float d;

            if (middle && x > left + width + 1 && x < right - width - 2)
            {
                x = (int)(right - width - 2);
                continue;
            }
            d = box( x + 0.5f, y + 0.5f, cx, cy, hw, hh, radius );
            blend( row + x, c, clamp01( 0.5f - d ) - clamp01( 0.5f - d - width ) );
        }
    }
}

void line( Picture &p, float x0, float y0, float x1, float y1, float width, Color c )
{
    float r = width / 2, dx = x1 - x0, dy = y1 - y0, len = dx * dx + dy * dy;
    Span s = clip_to( p, fminf( x0, x1 ) - r, fminf( y0, y1 ) - r, fmaxf( x0, x1 ) + r, fmaxf( y0, y1 ) + r );

    for (int y = s.top; y < s.bottom; y++)
        for (int x = s.left; x < s.right; x++)
        {
            float px_ = x + 0.5f - x0, py = y + 0.5f - y0, t = len > 0 ? clamp01( (px_ * dx + py * dy) / len ) : 0;
            float ex = px_ - t * dx, ey = py - t * dy;

            blend( &p.pixels[(size_t)y * p.width + x], c, clamp01( r + 0.5f - sqrtf( ex * ex + ey * ey ) ) );
        }
}

void circle( Picture &p, float x, float y, float radius, Color c )
{
    round_rect( p, x - radius, y - radius, x + radius, y + radius, radius, c );
}

void ring( Picture &p, float x, float y, float radius, float width, Color c )
{
    round_frame( p, x - radius, y - radius, x + radius, y + radius, radius, width, c );
}

void image( Picture &p, const Picture &from, float left, float top, float right, float bottom, float radius )
{
    Span s = clip_to( p, left, top, right, bottom );
    float cx = (left + right) / 2, cy = (top + bottom) / 2, hw = (right - left) / 2, hh = (bottom - top) / 2;

    if (!from.pixels) return;
    for (int y = s.top; y < s.bottom; y++)
        for (int x = s.left; x < s.right; x++)
        {
            int sx = (int)((x + 0.5f - left) * from.width / (right - left)), sy = (int)((y + 0.5f - top) * from.height / (bottom - top));

            sx = sx < 0 ? 0 : sx >= from.width ? from.width - 1 : sx;
            sy = sy < 0 ? 0 : sy >= from.height ? from.height - 1 : sy;
            blend( &p.pixels[(size_t)y * p.width + x], from.pixels[(size_t)sy * from.width + sx] | 0xff000000,
                   clamp01( 0.5f - box( x + 0.5f, y + 0.5f, cx, cy, hw, hh, radius ) ) );
        }
}

/**********************************************************************
 *          Text
 */

void fonts_create()
{
    static const struct { float size; int weight; const WCHAR *face; } styles[F_COUNT] =
    {
        { 12, FW_NORMAL, L"Segoe UI" }, { 14, FW_NORMAL, L"Segoe UI" }, { 14, FW_SEMIBOLD, L"Segoe UI Semibold" },
        { 20, FW_SEMIBOLD, L"Segoe UI Semibold" }, { 28, FW_SEMIBOLD, L"Segoe UI Semibold" },
    };

    for (int i = 0; i < F_COUNT; i++)
    {
        if (fonts[i]) DeleteObject( fonts[i] );
        fonts[i] = CreateFontW( -px( styles[i].size ), 0, 0, 0, styles[i].weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0,
                                ANTIALIASED_QUALITY, 0, styles[i].face );
    }
}

static HDC measure_dc( Font font )
{
    static HDC dc = CreateCompatibleDC( nullptr );

    SelectObject( dc, fonts[font] );
    return dc;
}

int text_width( const WCHAR *string, Font font )
{
    SIZE size = {};

    GetTextExtentPoint32W( measure_dc( font ), string, wcslen( string ), &size );
    return size.cx;
}

int text_height( const WCHAR *string, Font font, int width )
{
    RECT r = { 0, 0, width, 0 };

    if (!string || !*string) return 0;
    DrawTextW( measure_dc( font ), string, -1, &r, DT_WORDBREAK | DT_CALCRECT | DT_NOPREFIX );
    return r.bottom;
}

void text( Picture &p, const WCHAR *string, RECT r, Font font, Color c, UINT format )
{
    GdiFlush();
    SelectObject( p.dc, fonts[font] );
    SetTextColor( p.dc, RGB( c >> 16 & 0xff, c >> 8 & 0xff, c & 0xff ) );
    DrawTextW( p.dc, string, -1, &r, format | DT_NOPREFIX );
    GdiFlush();
}

/**********************************************************************
 *          Pictures from files
 */

bool load_image( const WCHAR *path, int width, int height, Picture &out )
{
    IWICImagingFactory *factory = nullptr;
    IWICBitmapDecoder *decoder = nullptr;
    IWICBitmapFrameDecode *frame = nullptr;
    IWICFormatConverter *converter = nullptr;
    UINT w = 0, h = 0;
    uint32_t *data = nullptr;
    bool ok = false;

    if (SUCCEEDED(CoCreateInstance( CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_IWICImagingFactory, (void **)&factory )) &&
        SUCCEEDED(factory->CreateDecoderFromFilename( path, nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &decoder )) &&
        SUCCEEDED(decoder->GetFrame( 0, &frame )) && SUCCEEDED(factory->CreateFormatConverter( &converter )) &&
        SUCCEEDED(converter->Initialize( frame, GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom )) &&
        SUCCEEDED(converter->GetSize( &w, &h )) && w && h && (data = (uint32_t *)malloc( (size_t)w * h * 4 )) &&
        SUCCEEDED(converter->CopyPixels( nullptr, w * 4, w * h * 4, (BYTE *)data )) && out.create( width, height ))
    {
        /* the part that covers the rectangle, every pixel the mean of what falls into it */
        float ratio = fminf( (float)w / width, (float)h / height );
        float left = (w - width * ratio) / 2, top = (h - height * ratio) / 2;

        for (int y = 0; y < height; y++)
            for (int x = 0; x < width; x++)
            {
                int x0 = (int)(left + x * ratio), x1 = (int)(left + (x + 1) * ratio), y0 = (int)(top + y * ratio), y1 = (int)(top + (y + 1) * ratio);
                uint32_t r = 0, g = 0, b = 0, n = 0;
                int step_x, step_y;

                if (x1 <= x0) x1 = x0 + 1;
                if (y1 <= y0) y1 = y0 + 1;
                step_x = 1 + (x1 - x0) / 12;
                step_y = 1 + (y1 - y0) / 12;
                for (int sy = y0; sy < y1 && sy < (int)h; sy += step_y)
                    for (int sx = x0; sx < x1 && sx < (int)w; sx += step_x, n++)
                    {
                        uint32_t c = data[(size_t)sy * w + sx];
                        r += c >> 16 & 0xff;
                        g += c >> 8 & 0xff;
                        b += c & 0xff;
                    }
                if (!n) n = 1;
                out.pixels[(size_t)y * width + x] = 0xff000000 | (r / n) << 16 | (g / n) << 8 | (b / n);
            }
        ok = true;
    }
    free( data );
    if (converter) converter->Release();
    if (frame) frame->Release();
    if (decoder) decoder->Release();
    if (factory) factory->Release();
    return ok;
}

void make_mica( const WCHAR *wallpaper, Color flat, Color tint, Picture &out )
{
    enum { W = 64, H = 36 };
    Picture small;
    float *from, *to;

    out.create( W, H );
    if (!wallpaper || !*wallpaper || !load_image( wallpaper, W, H, small ))
    {
        for (int i = 0; i < W * H; i++) out.pixels[i] = flat;
        return;
    }
    from = (float *)malloc( W * H * 3 * sizeof(float) );
    to = (float *)malloc( W * H * 3 * sizeof(float) );
    for (int i = 0; i < W * H; i++) for (int c = 0; c < 3; c++) from[i * 3 + c] = small.pixels[i] >> (c * 8) & 0xff;
    for (int pass = 0; pass < 6; pass++)  /* box after box: nearly a Gaussian */
    {
        bool across = pass & 1;

        for (int y = 0; y < H; y++)
            for (int x = 0; x < W; x++)
                for (int c = 0; c < 3; c++)
                {
                    float sum = 0;

                    for (int d = -5; d <= 5; d++)
                    {
                        int sx = across ? x + d : x, sy = across ? y : y + d;

                        sx = sx < 0 ? 0 : sx >= W ? W - 1 : sx;
                        sy = sy < 0 ? 0 : sy >= H ? H - 1 : sy;
                        sum += from[(sy * W + sx) * 3 + c];
                    }
                    to[(y * W + x) * 3 + c] = sum / 11;
                }
        float *swap = from;
        from = to;
        to = swap;
    }
    for (int i = 0; i < W * H; i++)
    {
        float a = (tint >> 24) / 255.0f;
        uint32_t c = 0xff000000;

        /* the tint's lightness with the picture's colour, then the tint: what Mica does, or a dark picture makes the window grey */
        float light = 0.114f * (tint & 0xff) + 0.587f * (tint >> 8 & 0xff) + 0.299f * (tint >> 16 & 0xff);
        float own = 0.114f * from[i * 3] + 0.587f * from[i * 3 + 1] + 0.299f * from[i * 3 + 2];
        for (int k = 0; k < 3; k++)
        {
            float v = from[i * 3 + k] + light - own;

            v = v < 0 ? 0 : v > 255 ? 255 : v;
            c |= (uint32_t)(v * (1 - a) + (tint >> (k * 8) & 0xff) * a + 0.5f) << (k * 8);
        }
        out.pixels[i] = c;
    }
    free( from );
    free( to );
    small.destroy();
}
