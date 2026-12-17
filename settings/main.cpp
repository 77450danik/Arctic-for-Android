/* Settings of Windows 11, the part that has something to set here: personalization, the display, about.
 * It stands in for control.exe too: the shell opens desk.cpl, sysdm.cpl, the taskbar's page with it. */
#include "state.h"
#include <shellapi.h>
#include <commdlg.h>
#include <dwmapi.h>
#include <shlobj.h>

enum Page { P_PERSONALIZATION, P_BACKGROUND, P_COLORS, P_THEMES, P_START, P_TASKBAR, P_SYSTEM, P_DISPLAY, P_ABOUT, P_COUNT };
enum Kind
{
    K_NONE, K_MIN, K_MAX, K_CLOSE, K_BACK, K_NAV, K_LINK, K_PARENT, K_TOGGLE, K_COMBO, K_BUTTON, K_PICTURE, K_THEME, K_SWATCH,
    K_LAYOUT, K_RADIO,
};
enum Combo { C_BACKGROUND, C_FIT, C_MODE, C_SEARCH, C_ALIGN, C_COMBINE, C_SCALE, C_WIDGETS };
enum Toggle { T_TRANSPARENT, T_TASKVIEW, T_AUTOHIDE, T_SECONDS, T_ADDED, T_RECENT, T_SYSTEM_LIGHT, T_APPS_LIGHT };
enum Icon { I_PICTURE, I_PALETTE, I_BRUSH, I_START, I_TASKBAR, I_DISPLAY, I_INFO, I_SCALE, I_RESOLUTION, I_REFRESH, I_MOON, I_GLASS, I_LIST, I_GEAR };

struct Hit
{
    RECT r;
    Kind kind;
    int  id;
};

struct Colors
{
    Color text, dim, accent, on_accent, flat, tint, card, card_hot, card_down, border, control, control_hot, nav_hot, nav_on,
          strong, flyout, flyout_border;
};
static const Colors light_colors =
{
    0xff1b1b1b, 0xff5d5d5d, 0xff0067c0, 0xffffffff, 0xfff3f3f3, 0xd9f3f3f3, 0xb3ffffff, 0x80f9f9f9, 0x4df9f9f9, 0x0f000000, 0xb3ffffff,
    0x80f9f9f9, 0x09000000, 0x0f000000, 0x9c000000, 0xfff9f9f9, 0x1f000000,
};
static const Colors dark_colors =
{
    0xffffffff, 0xffc5c5c5, 0xff4cc2ff, 0xff000000, 0xff202020, 0xdb202020, 0x0dffffff, 0x15ffffff, 0x08ffffff, 0x1a000000, 0x0fffffff,
    0x15ffffff, 0x0fffffff, 0x15ffffff, 0x8bffffff, 0xff2c2c2c, 0x33000000,
};

struct Theme
{
    const WCHAR *uk, *en, *picture;
    bool light;
};
static const Theme themes[] =
{
    { L"Arctic", L"Arctic", L"Arctic\\img0.jpg", true }, { L"Arctic, темна", L"Arctic, dark", L"Arctic\\img0.jpg", false },
    { L"Хвиля", L"Wave", L"Wave\\img1.jpg", true }, { L"Хвиля, темна", L"Wave, dark", L"Wave\\img2.jpg", false },
    { L"Світанок", L"Dawn", L"Dawn\\img3.jpg", true }, { L"Сяйво", L"Glow", L"Glow\\img4.jpg", false },
};
static const COLORREF swatches[] =
{
    RGB(255,140,0), RGB(232,17,35), RGB(209,52,56), RGB(195,0,82), RGB(191,0,119), RGB(154,0,137), RGB(136,23,152), RGB(116,77,169),
    RGB(16,137,62), RGB(1,133,116), RGB(45,125,154), RGB(0,99,177), RGB(107,105,214), RGB(142,140,216), RGB(135,100,184), RGB(56,49,121),
    RGB(81,92,107), RGB(86,124,115), RGB(72,104,96), RGB(73,130,5), RGB(118,118,118), RGB(76,74,72), RGB(105,121,126), RGB(0,0,0),
};

static HWND window;
static Colors col;
static bool light;
static Picture canvas, mica, preview, pictures[8], theme_pictures[ARRAYSIZE(themes)];
static WCHAR picture_paths[8][MAX_PATH], wallpaper[MAX_PATH];
static int picture_count;
static bool is_picture;
static Page page, history[32];
static int history_count;
static int scroll, content_height;
static Hit hits[160];
static int hit_count;
static Hit hot, pressed;
static int focused = -1;       /* of hits; with the keyboard only */
static DWORD entered;          /* when the page came: it slides in */
static struct { int id; bool to; DWORD start; } knob = { -1 };

static int y;                  /* where the next card goes */
static int left_edge, right_edge;

static bool same( const Hit &a, const Hit &b ) { return a.kind == b.kind && a.id == b.id; }
static bool is_hot( Kind kind, int id ) { return hot.kind == kind && hot.id == id; }
static bool is_down( Kind kind, int id ) { return pressed.kind == kind && pressed.id == id && is_hot( kind, id ); }

static void add_hit( const RECT &r, Kind kind, int id )
{
    if (hit_count == ARRAYSIZE(hits)) return;
    hits[hit_count] = { r, kind, id };
    if (focused == hit_count)
        round_frame( canvas, r.left - px( 1 ), r.top - px( 1 ), r.right + px( 1 ), r.bottom + px( 1 ), px( 5 ), 2 * scale, col.text );
    hit_count++;
}

/**********************************************************************
 *          Icons: lines in a square of 20
 */

static void draw_icon( Icon icon, float x, float y_, Color c )
{
    const float s = scale, w = 1.2f * s;
    #define L( x0, y0, x1, y1 ) line( canvas, x + (x0) * s, y_ + (y0) * s, x + (x1) * s, y_ + (y1) * s, w, c )
    #define R( x0, y0, x1, y1, r ) round_frame( canvas, x + (x0) * s, y_ + (y0) * s, x + (x1) * s, y_ + (y1) * s, (r) * s, w, c )
    #define O( x0, y0, r ) ring( canvas, x + (x0) * s, y_ + (y0) * s, (r) * s, w, c )
    #define D( x0, y0, r ) circle( canvas, x + (x0) * s, y_ + (y0) * s, (r) * s, c )

    switch (icon)
    {
    case I_PICTURE: R( 2, 2, 18, 18, 3 ); O( 13.2f, 6.8f, 1.6f ); L( 4, 16.5f, 9, 11.4f ); L( 9, 11.4f, 11, 11.4f ); L( 11, 11.4f, 16, 16.5f ); break;
    case I_PALETTE:
        O( 10, 10, 8 ); D( 6.2f, 9, 1.2f ); D( 9, 5.8f, 1.2f ); D( 13, 6.4f, 1.2f ); D( 14.6f, 10, 1.2f ); O( 10.6f, 14, 1.7f );
        break;
    case I_BRUSH: L( 17, 3, 9, 11.5f ); L( 14.6f, 2.6f, 7.6f, 10.4f ); L( 14.6f, 2.6f, 17, 3 ); L( 7.6f, 10.4f, 9, 11.5f ); O( 5.8f, 14, 3 ); L( 3, 17, 7, 17 ); break;
    case I_START: R( 2, 2, 9.4f, 9.4f, 1 ); R( 10.6f, 2, 18, 9.4f, 1 ); R( 2, 10.6f, 9.4f, 18, 1 ); R( 10.6f, 10.6f, 18, 18, 1 ); break;
    case I_TASKBAR: R( 2, 3, 18, 17, 2.5f ); L( 2.5f, 13, 17.5f, 13 ); D( 7.5f, 15, 0.7f ); D( 10, 15, 0.7f ); D( 12.5f, 15, 0.7f ); break;
    case I_DISPLAY: R( 2, 3, 18, 14, 2 ); L( 10, 14, 10, 17 ); L( 6.5f, 17.2f, 13.5f, 17.2f ); break;
    case I_INFO: O( 10, 10, 8 ); L( 10, 9.2f, 10, 14 ); D( 10, 6.3f, 0.9f ); break;
    case I_SCALE: R( 2, 3, 18, 17, 2.5f ); L( 5, 8.5f, 5, 6 ); L( 5, 6, 7.5f, 6 ); L( 15, 11.5f, 15, 14 ); L( 15, 14, 12.5f, 14 ); break;
    case I_RESOLUTION: R( 2, 3, 18, 14, 2 ); L( 6, 8.5f, 14, 8.5f ); L( 6, 8.5f, 8, 6.5f ); L( 6, 8.5f, 8, 10.5f ); L( 14, 8.5f, 12, 6.5f ); L( 14, 8.5f, 12, 10.5f ); L( 6.5f, 17.2f, 13.5f, 17.2f ); break;
    case I_REFRESH: O( 10, 10, 7.2f ); L( 10, 5.8f, 10, 10 ); L( 10, 10, 13, 11.8f ); break;
    case I_MOON: O( 10, 10, 8 ); for (float a = -7; a <= 7; a += 1) { float h = sqrtf( 49.5f - a * a ); L( 10, 10 + a, 10 + h, 10 + a ); } break;
    case I_GLASS: R( 2, 2, 13.5f, 13.5f, 2.5f ); R( 6.5f, 6.5f, 18, 18, 2.5f ); break;
    case I_LIST: D( 4, 5, 1 ); D( 4, 10, 1 ); D( 4, 15, 1 ); L( 7.5f, 5, 17, 5 ); L( 7.5f, 10, 17, 10 ); L( 7.5f, 15, 17, 15 ); break;
    case I_GEAR: O( 10, 10, 5.4f ); O( 10, 10, 2.2f ); for (int i = 0; i < 8; i++) { float a = i * 0.7854f; L( 10 + 5.6f * cosf( a ), 10 + 5.6f * sinf( a ), 10 + 7.9f * cosf( a ), 10 + 7.9f * sinf( a ) ); } break;
    }
    #undef L
    #undef R
    #undef O
    #undef D
}

static void chevron( float cx, float cy, bool down, Color c )
{
    const float s = scale, w = 1.2f * s;

    if (down) line( canvas, cx - 4 * s, cy - 2 * s, cx, cy + 2 * s, w, c ), line( canvas, cx, cy + 2 * s, cx + 4 * s, cy - 2 * s, w, c );
    else line( canvas, cx - 2 * s, cy - 4 * s, cx + 2 * s, cy, w, c ), line( canvas, cx + 2 * s, cy, cx - 2 * s, cy + 4 * s, w, c );
}

/**********************************************************************
 *          Cards
 */

enum Place { ALONE, FIRST, MIDDLE, LAST };

static void card_shape( const RECT &r, Place place, Color fill_, bool shown = true )
{
    float radius = 4 * scale, top = r.top, bottom = r.bottom;

    if (!shown) return;
    /* the corners of rows within a group are outside of what is drawn */
    if (place == ALONE)
    {
        round_rect( canvas, r.left, top, r.right, bottom, radius, fill_ );
        round_frame( canvas, r.left, top, r.right, bottom, radius, scale, col.border );
        return;
    }
    HRGN clip = nullptr;
    (void)clip;
    if (place == FIRST)
    {
        round_rect( canvas, r.left, top, r.right, bottom, radius, fill_ );
        round_frame( canvas, r.left, top, r.right, bottom, radius, scale, col.border );
    }
    else
    {
        round_rect( canvas, r.left, top, r.right, bottom, place == LAST ? radius : 0, fill_ );
        round_frame( canvas, r.left, top - scale, r.right, bottom, place == LAST ? radius : 0, scale, col.border );
    }
}

/* a row with an icon, a title and what it is for; its controls come after, from *right leftwards */
static RECT row( Place place, int icon, const WCHAR *title, const WCHAR *hint, int control_width, Kind kind = K_NONE, int id = 0, float indent = 0 )
{
    int inner_left = left_edge + px( icon >= 0 ? 58 : indent ? indent : 16 ), width = right_edge - inner_left - control_width - px( 24 );
    int title_height = text_height( title, F_BODY, width ), hint_height = text_height( hint, F_CAPTION, width );
    int height = max( px( place == ALONE || place == FIRST ? 69 : 60 ), title_height + hint_height + px( 26 ) ), top;
    RECT r = { left_edge, y, right_edge, y + height }, t;
    Color c = kind == K_NONE ? col.card : is_down( kind, id ) ? col.card_down : is_hot( kind, id ) ? col.card_hot : col.card;

    if (place == MIDDLE || place == LAST) r.top = y;
    card_shape( r, place, c );
    if (kind != K_NONE) add_hit( r, kind, id );
    if (icon >= 0) draw_icon( (Icon)icon, left_edge + px( 19 ), r.top + (height - 20 * scale) / 2, col.text );
    top = r.top + (height - title_height - hint_height) / 2;
    t = { inner_left, top, inner_left + width, top + title_height };
    text( canvas, title, t, F_BODY, col.text, DT_LEFT | DT_WORDBREAK );
    t.top = t.bottom;
    t.bottom += hint_height;
    if (hint && *hint) text( canvas, hint, t, F_CAPTION, col.dim, DT_LEFT | DT_WORDBREAK );
    y += height + (place == ALONE || place == LAST ? px( 4 ) : 0);
    return r;
}

static void link_row( int icon, const WCHAR *title, const WCHAR *hint, Page to )
{
    RECT r = row( ALONE, icon, title, hint, px( 30 ), K_LINK, to );

    chevron( r.right - px( 24 ), (r.top + r.bottom) / 2.0f, false, col.dim );
}

static void toggle( const RECT &r, int id, bool on )
{
    const float s = scale, w = 40 * s, h = 20 * s, x = r.right - px( 16 ) - w, t = floorf( (r.top + r.bottom - h) / 2 );
    const WCHAR *word = on ? T( "Увімкнуто", "On" ) : T( "Вимкнуто", "Off" );
    float at = on ? 1 : 0, radius = (is_hot( K_TOGGLE, id ) ? 7 : 6) * s;
    RECT label = { r.left, r.top, (LONG)x - px( 12 ), r.bottom }, whole = { label.right - text_width( word, F_BODY ), (LONG)t - px( 6 ), r.right - px( 12 ), (LONG)(t + h) + px( 6 ) };

    if (knob.id == id)
    {
        float k = (GetTickCount() - knob.start) / 130.0f;

        if (k < 1) at = knob.to ? k * (2 - k) : 1 - k * (2 - k);
    }
    if (on) round_rect( canvas, x, t, x + w, t + h, h / 2, col.accent );
    else
    {
        round_rect( canvas, x, t, x + w, t + h, h / 2, light ? 0x06000000 : 0x19000000 );
        round_frame( canvas, x, t, x + w, t + h, h / 2, s, col.strong );
    }
    circle( canvas, x + 10 * s + at * 20 * s, t + h / 2, radius, on ? col.on_accent : col.dim );
    text( canvas, word, label, F_BODY, col.text, DT_RIGHT | DT_VCENTER | DT_SINGLELINE );
    add_hit( whole, K_TOGGLE, id );
}

static void control_box( const RECT &r, Kind kind, int id )
{
    bool over = is_hot( kind, id );

    round_rect( canvas, r.left, r.top, r.right, r.bottom, 4 * scale, over ? col.control_hot : col.control );
    round_frame( canvas, r.left, r.top, r.right, r.bottom, 4 * scale, scale, light ? 0x14000000 : 0x18ffffff );
    if (light) line( canvas, r.left + 4 * scale, r.bottom - 0.5f * scale, r.right - 4 * scale, r.bottom - 0.5f * scale, scale, 0x29000000 );
    add_hit( r, kind, id );
}

static RECT beside( const RECT &r, float width )
{
    int middle = (r.top + r.bottom) / 2;

    return { r.right - px( 16 ) - px( width ), middle - px( 16 ), r.right - px( 16 ), middle + px( 16 ) };
}

static void combo( const RECT &r, int id, const WCHAR *value, float width )
{
    RECT box = beside( r, width ), label;

    control_box( box, K_COMBO, id );
    label = { box.left + px( 11 ), box.top, box.right - px( 30 ), box.bottom };
    text( canvas, value, label, F_BODY, col.text, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS );
    chevron( box.right - px( 16 ), (box.top + box.bottom) / 2.0f, true, col.dim );
}

static void button( const RECT &r, int id, const WCHAR *value, float width )
{
    RECT box = beside( r, width );

    control_box( box, K_BUTTON, id );
    text( canvas, value, box, F_BODY, is_down( K_BUTTON, id ) ? col.dim : col.text, DT_CENTER | DT_VCENTER | DT_SINGLELINE );
}

static void value_text( RECT r, const WCHAR *value )
{
    r.right -= px( 18 );
    text( canvas, value, r, F_BODY, col.dim, DT_RIGHT | DT_VCENTER | DT_SINGLELINE );
}

static void section( const WCHAR *name )
{
    RECT r = { left_edge, y + px( 22 ), right_edge, y + px( 46 ) };

    text( canvas, name, r, F_STRONG, col.text );
    y = r.bottom + px( 6 );
}

/* the desktop in small: the background, a window and the taskbar in the modes */
static void desktop_preview( float left, float top, float width, float height )
{
    float r = 8 * scale, bar = floorf( height * 0.075f ), u = width / 100;
    bool system_light, apps_light;
    Color window_color, title;

    modes_get( &system_light, &apps_light );
    if (is_picture && preview.pixels) image( canvas, preview, left, top, left + width, top + height, r );
    else
    {
        COLORREF c = desktop_color();
        round_rect( canvas, left, top, left + width, top + height, r, 0xff000000 | GetRValue( c ) << 16 | GetGValue( c ) << 8 | GetBValue( c ) );
    }
    /* Start over the taskbar, as Windows 11 shows it */
    window_color = system_light ? 0xeaf3f3f3 : 0xea262626;
    title = system_light ? 0x66000000 : 0x80ffffff;
    round_rect( canvas, left + 12 * u, top + height * 0.2f, left + 44 * u, top + height * 0.85f, 2 * u, window_color );
    round_rect( canvas, left + 15 * u, top + height * 0.26f, left + 41 * u, top + height * 0.31f, u, system_light ? 0xffffffff : 0xff3a3a3a );
    for (int i = 0; i < 12; i++)
        round_rect( canvas, left + (15.5f + i % 4 * 6.6f) * u, top + height * (0.37f + i / 4 * 0.1f), left + (19.5f + i % 4 * 6.6f) * u, top + height * (0.37f + i / 4 * 0.1f) + 4 * u, 0.8f * u, i % 5 ? title : col.accent );
    /* a program's window */
    round_rect( canvas, left + 49 * u, top + height * 0.2f, left + 89 * u, top + height * 0.74f, 2 * u, apps_light ? 0xfffbfbfb : 0xff272727 );
    round_rect( canvas, left + 53 * u, top + height * 0.29f, left + 68 * u, top + height * 0.33f, u, apps_light ? 0xff1b1b1b : 0xffffffff );
    for (int i = 0; i < 3; i++)
        round_rect( canvas, left + 53 * u, top + height * (0.41f + i * 0.07f), left + (85 - i * 6) * u, top + height * (0.435f + i * 0.07f), u, apps_light ? 0x40000000 : 0x55ffffff );
    round_rect( canvas, left + 75 * u, top + height * 0.64f, left + 85 * u, top + height * 0.695f, u, col.accent );
    /* the taskbar */
    for (int py = (int)(top + height - bar); py < (int)(top + height); py++)
    {
        float cut = 0, dy = py + 0.5f - (top + height - r);
        if (dy > 0) cut = r - sqrtf( fmaxf( r * r - dy * dy, 0 ) );
        line( canvas, left + cut + 0.5f, py + 0.5f, left + width - cut - 0.5f, py + 0.5f, 1, system_light ? 0xe6eeeeee : 0xe61f1f1f );
    }
    for (int i = 0; i < 5; i++)
    {
        float x = bar_get( BAR_CENTER ) ? left + width / 2 + (i - 2.5f) * bar * 1.1f : left + (i + 0.4f) * bar * 1.1f;
        round_rect( canvas, x, top + height - bar * 0.78f, x + bar * 0.56f, top + height - bar * 0.22f, bar * 0.12f, i ? title : col.accent );
    }
    round_frame( canvas, left, top, left + width, top + height, r, scale, light ? 0x24000000 : 0x30ffffff );
}

/**********************************************************************
 *          Pages
 */

static const WCHAR *page_name( Page p )
{
    switch (p)
    {
    case P_PERSONALIZATION: return T( "Персоналізація", "Personalization" );
    case P_BACKGROUND: return T( "Тло", "Background" );
    case P_COLORS: return T( "Кольори", "Colors" );
    case P_THEMES: return T( "Теми", "Themes" );
    case P_START: return T( "Пуск", "Start" );
    case P_TASKBAR: return T( "Панель завдань", "Taskbar" );
    case P_SYSTEM: return T( "Система", "System" );
    case P_DISPLAY: return T( "Екран", "Display" );
    case P_ABOUT: return T( "Відомості", "About" );
    default: return L"";
    }
}

static Page parent_of( Page p )
{
    return p >= P_SYSTEM ? P_SYSTEM : P_PERSONALIZATION;
}

static const WCHAR *fit_name( int fit )
{
    switch (fit)
    {
    case FIT_FIT: return T( "За розміром", "Fit" );
    case FIT_STRETCH: return T( "Розтягнути", "Stretch" );
    case FIT_TILE: return T( "Замостити", "Tile" );
    case FIT_CENTER: return T( "По центру", "Center" );
    default: return T( "Заповнення", "Fill" );
    }
}

static const WCHAR *mode_name( int mode )
{
    return mode == 0 ? T( "Світлий", "Light" ) : mode == 1 ? T( "Темний", "Dark" ) : T( "Власний", "Custom" );
}

static int custom_mode = -1;  /* chosen, though both are the same still */

static int mode_now()
{
    bool system_light, apps_light;

    modes_get( &system_light, &apps_light );
    return custom_mode == 1 || system_light != apps_light ? 2 : system_light ? 0 : 1;
}

static void combo_options( int id, const WCHAR **names, int *count, int *current )
{
    static WCHAR scales[12][64];
    int low, now, high;

    *count = 0;
    *current = -1;
    #define ADD( name, is ) ( *current = (is) ? *count : *current, names[(*count)++] = (name) )
    switch (id)
    {
    case C_BACKGROUND: ADD( T( "Зображення", "Picture" ), is_picture ); ADD( T( "Суцільний колір", "Solid color" ), !is_picture ); break;
    case C_FIT: for (int i = 0; i < FIT_COUNT; i++) ADD( fit_name( i ), i == wallpaper_fit() ); break;
    case C_MODE: for (int i = 0; i < 3; i++) ADD( mode_name( i ), i == mode_now() ); break;
    case C_SEARCH:
        ADD( T( "Приховати", "Hide" ), search_mode() == 0 );
        ADD( T( "Лише піктограма пошуку", "Search icon only" ), search_mode() == 1 );
        ADD( T( "Поле пошуку", "Search box" ), search_mode() == 2 );
        ADD( T( "Піктограма та підпис", "Search icon and label" ), search_mode() == 3 );
        break;
    case C_ALIGN: ADD( T( "Ліворуч", "Left" ), !bar_get( BAR_CENTER ) ); ADD( T( "По центру", "Center" ), bar_get( BAR_CENTER ) ); break;
    case C_WIDGETS:
        ADD( T( "Приховати", "Hide" ), bar_get( BAR_WIDGETS ) == 0 );
        ADD( T( "Піктограма", "Icon" ), bar_get( BAR_WIDGETS ) == 1 );
        ADD( T( "Піктограма й погода", "Icon and weather" ), bar_get( BAR_WIDGETS ) == 2 );
        break;
    case C_COMBINE:
        now = (tray_bits() & TRAY_COMBINE) >> 4;
        ADD( T( "Завжди", "Always" ), now == 0 );
        ADD( T( "Якщо панель завдань заповнена", "When taskbar is full" ), now == 1 );
        ADD( T( "Ніколи", "Never" ), now == 2 );
        break;
    case C_SCALE:
        if (!scale_get( &low, &now, &high )) break;
        for (int i = low; i <= high && i - low < 12; i++)
        {
            swprintf( scales[i - low], 64, i ? L"%d%%" : T( "%d%% (рекомендовано)", "%d%% (Recommended)" ), scale_steps[i - low] );
            ADD( scales[i - low], i == now );
        }
        break;
    }
    #undef ADD
}

static const WCHAR *combo_value( int id )
{
    const WCHAR *names[16];
    int count, current;

    combo_options( id, names, &count, &current );
    return current >= 0 ? names[current] : L"";
}

static void page_personalization()
{
    float w = fminf( (right_edge - left_edge) * 0.36f, 300 * scale ), h = w * 9 / 16;
    int x = left_edge + (int)w + px( 32 ), space = right_edge - x, gap = px( 8 ), cell = (space - 2 * gap) / 3, cell_height = cell * 9 / 16;
    RECT r = { x, y, right_edge, y + px( 22 ) };

    if (cell > px( 150 )) cell = px( 150 ), cell_height = cell * 9 / 16;
    desktop_preview( left_edge, y, w, h );
    text( canvas, T( "Виберіть тему, яку потрібно застосувати", "Select a theme to apply" ), r, F_STRONG, col.text );
    for (int i = 0; i < ARRAYSIZE(themes); i++)
    {
        RECT t = { x + i % 3 * (cell + gap), r.bottom + px( 8 ) + i / 3 * (cell_height + gap) };
        bool system_light, apps_light;

        t.right = t.left + cell;
        t.bottom = t.top + cell_height;
        image( canvas, theme_pictures[i], t.left, t.top, t.right, t.bottom, 4 * scale );
        round_rect( canvas, t.right - cell * 0.34f, t.bottom - cell_height * 0.42f, t.right - 6 * scale, t.bottom - 6 * scale, 3 * scale, themes[i].light ? 0xfff5f5f5 : 0xff242424 );
        round_rect( canvas, t.right - cell * 0.29f, t.bottom - cell_height * 0.27f, t.right - 11 * scale, t.bottom - cell_height * 0.2f, 2 * scale, col.accent );
        modes_get( &system_light, &apps_light );
        if (is_picture && wcsstr( wallpaper, themes[i].picture ) && system_light == themes[i].light && apps_light == themes[i].light)
            round_frame( canvas, t.left - px( 3 ), t.top - px( 3 ), t.right + px( 3 ), t.bottom + px( 3 ), 6 * scale, 2 * scale, col.accent );
        else if (is_hot( K_THEME, i )) round_frame( canvas, t.left, t.top, t.right, t.bottom, 4 * scale, 2 * scale, 0x80808080 );
        add_hit( t, K_THEME, i );
    }
    y = max( y + (int)h, (int)r.bottom + px( 8 ) + 2 * (cell_height + gap) ) + px( 24 );
    link_row( I_PICTURE, page_name( P_BACKGROUND ), T( "Фонове зображення, колір", "Background image, color" ), P_BACKGROUND );
    link_row( I_PALETTE, page_name( P_COLORS ), T( "Ефекти прозорості, колірна тема", "Transparency effects, color theme" ), P_COLORS );
    link_row( I_BRUSH, page_name( P_THEMES ), T( "Тло й кольори разом", "Background and colors together" ), P_THEMES );
    link_row( I_START, page_name( P_START ), T( "Нещодавні програми та елементи", "Recent apps and items" ), P_START );
    link_row( I_TASKBAR, page_name( P_TASKBAR ), T( "Поведінка панелі завдань, системні піктограми", "Taskbar behaviors, system pins" ), P_TASKBAR );
}

static void top_preview()
{
    float w = fminf( (right_edge - left_edge) * 0.46f, 340 * scale ), h = w * 9 / 16;

    desktop_preview( left_edge, y, w, h );
    y += (int)h + px( 24 );
}

static void page_background()
{
    RECT r;

    top_preview();
    r = row( FIRST, -1, T( "Персоналізувати тло", "Personalize your background" ),
             T( "Зображення або суцільний колір застосовуються до робочого стола.", "A picture or a solid color is applied to your desktop." ), px( 190 ) );
    combo( r, C_BACKGROUND, combo_value( C_BACKGROUND ), 174 );
    if (is_picture)
    {
        int size = px( 112 ), gap = px( 8 ), fits = (right_edge - left_edge - px( 32 ) + gap) / (size + gap), shown = min( picture_count, min( fits, 5 ) );
        int top = y;

        r = { left_edge, y, right_edge, y + px( 46 ) + size + px( 16 ) };
        card_shape( r, MIDDLE, col.card );
        r = { left_edge + px( 16 ), y + px( 10 ), right_edge, y + px( 38 ) };
        text( canvas, T( "Нещодавні зображення", "Recent images" ), r, F_BODY, col.text );
        for (int i = 0; i < shown; i++)
        {
            RECT t = { left_edge + px( 16 ) + i * (size + gap), top + px( 44 ) };

            t.right = t.left + size;
            t.bottom = t.top + size;
            image( canvas, pictures[i], t.left, t.top, t.right, t.bottom, 4 * scale );
            if (!_wcsicmp( picture_paths[i], wallpaper )) round_frame( canvas, t.left, t.top, t.right, t.bottom, 4 * scale, 2 * scale, col.accent );
            else if (is_hot( K_PICTURE, i )) round_frame( canvas, t.left, t.top, t.right, t.bottom, 4 * scale, 2 * scale, 0x80808080 );
            add_hit( t, K_PICTURE, i );
        }
        y = top + px( 46 ) + size + px( 16 );
        r = row( MIDDLE, -1, T( "Вибрати фотографію", "Choose a photo" ), nullptr, px( 190 ) );
        button( r, 0, T( "Огляд фотографій", "Browse photos" ), 174 );
        r = row( LAST, -1, T( "Виберіть розташування зображення робочого стола", "Choose a fit for your desktop image" ), nullptr, px( 190 ) );
        combo( r, C_FIT, combo_value( C_FIT ), 174 );
    }
    else
    {
        int size = px( 40 ), gap = px( 4 ), top = y, per = 8, rows = ARRAYSIZE(swatches) / per;

        r = { left_edge, y, right_edge, y + px( 46 ) + rows * (size + gap) + px( 12 ) };
        card_shape( r, MIDDLE, col.card );
        r = { left_edge + px( 16 ), y + px( 10 ), right_edge, y + px( 38 ) };
        text( canvas, T( "Виберіть колір тла", "Choose your background color" ), r, F_BODY, col.text );
        for (int i = 0; i < ARRAYSIZE(swatches); i++)
        {
            RECT t = { left_edge + px( 16 ) + i % per * (size + gap), top + px( 44 ) + i / per * (size + gap) };
            Color c = 0xff000000 | GetRValue( swatches[i] ) << 16 | GetGValue( swatches[i] ) << 8 | GetBValue( swatches[i] );

            t.right = t.left + size;
            t.bottom = t.top + size;
            round_rect( canvas, t.left, t.top, t.right, t.bottom, 4 * scale, c );
            if (swatches[i] == desktop_color())
            {
                round_frame( canvas, t.left, t.top, t.right, t.bottom, 4 * scale, 2 * scale, col.text );
                line( canvas, t.left + size * 0.32f, t.top + size * 0.52f, t.left + size * 0.45f, t.top + size * 0.65f, 1.6f * scale, 0xffffffff );
                line( canvas, t.left + size * 0.45f, t.top + size * 0.65f, t.left + size * 0.7f, t.top + size * 0.37f, 1.6f * scale, 0xffffffff );
            }
            else if (is_hot( K_SWATCH, i )) round_frame( canvas, t.left, t.top, t.right, t.bottom, 4 * scale, 2 * scale, 0x80808080 );
            add_hit( t, K_SWATCH, i );
        }
        y = top + px( 46 ) + rows * (size + gap) + px( 12 );
        r = row( LAST, -1, T( "Настроювані кольори", "Custom colors" ), nullptr, px( 190 ) );
        button( r, 1, T( "Переглянути кольори", "View colors" ), 174 );
    }
}

static void radio( const RECT &r, int id, bool on, float x, const WCHAR *name )
{
    float cy = (r.top + r.bottom) / 2.0f;
    RECT label = { (LONG)x + px( 28 ), r.top, (LONG)x + px( 130 ), r.bottom }, whole = { (LONG)x - px( 4 ), (LONG)cy - px( 16 ), (LONG)x + px( 112 ), (LONG)cy + px( 16 ) };

    if (on)
    {
        circle( canvas, x + 10 * scale, cy, 10 * scale, col.accent );
        circle( canvas, x + 10 * scale, cy, (is_hot( K_RADIO, id ) ? 6 : 5) * scale, col.on_accent );
    }
    else ring( canvas, x + 10 * scale, cy, 10 * scale, scale, col.strong );
    text( canvas, name, label, F_BODY, col.text );
    add_hit( whole, K_RADIO, id );
}

static void page_colors()
{
    bool system_light, apps_light, custom = mode_now() == 2;
    RECT r;

    modes_get( &system_light, &apps_light );
    top_preview();
    r = row( custom ? FIRST : ALONE, I_PALETTE, T( "Вибрати режим", "Choose your mode" ),
             T( "Змінення кольорів, які відображаються у Windows і програмах", "Change the colors that appear in Windows and your apps" ), px( 190 ) );
    combo( r, C_MODE, combo_value( C_MODE ), 150 );
    if (custom)
    {
        r = row( MIDDLE, -1, T( "Виберіть стандартний режим Windows", "Choose your default Windows mode" ), nullptr, px( 250 ), K_NONE, 0, 58 );
        radio( r, 0, system_light, r.right - px( 246 ), mode_name( 0 ) );
        radio( r, 1, !system_light, r.right - px( 126 ), mode_name( 1 ) );
        r = row( LAST, -1, T( "Виберіть стандартний режим програм", "Choose your default app mode" ), nullptr, px( 250 ), K_NONE, 0, 58 );
        radio( r, 2, apps_light, r.right - px( 246 ), mode_name( 0 ) );
        radio( r, 3, !apps_light, r.right - px( 126 ), mode_name( 1 ) );
    }
    r = row( ALONE, I_GLASS, T( "Ефекти прозорості", "Transparency effects" ),
             T( "Вікна та поверхні виглядають напівпрозорими", "Windows and surfaces appear translucent" ), px( 150 ) );
    toggle( r, T_TRANSPARENT, transparency_get() );
}

static void page_themes()
{
    int gap = px( 12 ), columns = max( 2, (right_edge - left_edge + gap) / (px( 220 ) + gap) );
    int cell = (right_edge - left_edge - (columns - 1) * gap) / columns, picture = cell * 9 / 16, height = picture + px( 40 ), top;
    bool system_light, apps_light;

    top_preview();
    section( T( "Поточна тема", "Current theme" ) );
    modes_get( &system_light, &apps_light );
    top = y;
    for (int i = 0; i < ARRAYSIZE(themes); i++)
    {
        RECT t = { left_edge + i % columns * (cell + gap), top + i / columns * (height + gap) }, name;
        bool on = is_picture && wcsstr( wallpaper, themes[i].picture ) && system_light == themes[i].light && apps_light == themes[i].light;

        t.right = t.left + cell;
        t.bottom = t.top + height;
        round_rect( canvas, t.left, t.top, t.right, t.bottom, 4 * scale, is_hot( K_THEME, i ) ? col.card_hot : col.card );
        image( canvas, theme_pictures[i], t.left, t.top, t.right, t.top + picture, 4 * scale );
        round_rect( canvas, t.right - cell * 0.36f, t.top + picture * 0.55f, t.right - 10 * scale, t.top + picture - 10 * scale, 4 * scale, themes[i].light ? 0xfff5f5f5 : 0xff242424 );
        round_rect( canvas, t.right - cell * 0.31f, t.top + picture * 0.76f, t.right - 18 * scale, t.top + picture * 0.83f, 2 * scale, col.accent );
        round_frame( canvas, t.left, t.top, t.right, t.bottom, 4 * scale, (on ? 2 : 1) * scale, on ? col.accent : col.border );
        name = { t.left + px( 12 ), t.top + picture, t.right - px( 8 ), t.bottom };
        text( canvas, ukrainian() ? themes[i].uk : themes[i].en, name, F_BODY, col.text );
        add_hit( t, K_THEME, i );
    }
    y = top + (ARRAYSIZE(themes) + columns - 1) / columns * (height + gap);
}

static void page_start()
{
    static const struct { const WCHAR *uk, *en; } names[] =
    {
        { L"Більше закріплених", L"More pins" }, { L"За замовчуванням", L"Default" }, { L"Більше рекомендацій", L"More recommendations" },
    };
    int gap = px( 12 ), cell = (right_edge - left_edge - px( 32 ) - 2 * gap) / 3, picture = px( 130 ), top = y;
    int now = start_get( START_LAYOUT );
    RECT r = { left_edge, y, right_edge, y + px( 46 ) + picture + px( 48 ) };

    card_shape( r, ALONE, col.card );
    r = { left_edge + px( 16 ), top + px( 10 ), right_edge, top + px( 38 ) };
    text( canvas, T( "Макет", "Layout" ), r, F_BODY, col.text );
    if (cell > px( 220 )) cell = px( 220 );
    for (int i = 0; i < 3; i++)
    {
        static const int pins[] = { 4, 3, 2 };
        RECT t = { left_edge + px( 16 ) + i * (cell + gap), top + px( 44 ) }, name;
        float cx, u = scale;

        t.right = t.left + cell;
        t.bottom = t.top + picture + px( 36 );
        cx = (t.left + t.right) / 2.0f;
        if (is_hot( K_LAYOUT, i )) round_rect( canvas, t.left, t.top, t.right, t.bottom, 4 * u, col.nav_hot );
        round_rect( canvas, cx - 46 * u, t.top + 8 * u, cx + 46 * u, t.top + 122 * u, 6 * u, light ? 0xfff9f9f9 : 0xff323232 );
        round_frame( canvas, cx - 46 * u, t.top + 8 * u, cx + 46 * u, t.top + 122 * u, 6 * u, u, light ? 0x24000000 : 0x24ffffff );
        round_rect( canvas, cx - 36 * u, t.top + 16 * u, cx + 36 * u, t.top + 22 * u, 2 * u, light ? 0x1a000000 : 0x2affffff );
        for (int k = 0; k < pins[i] * 5; k++)
            round_rect( canvas, cx + (k % 5 * 15 - 34.5f) * u, t.top + (30 + k / 5 * 13) * u, cx + (k % 5 * 15 - 25.5f) * u, t.top + (39 + k / 5 * 13) * u, 2 * u, col.accent );
        for (int k = 0; k < 4 - pins[i] + 1; k++)
        {
            float at = t.top + (34 + pins[i] * 13 + k * 13) * u;
            for (int side = 0; side < 2; side++)
            {
                circle( canvas, cx + (side ? 6 : -31) * u, at + 3 * u, 3 * u, light ? 0x60000000 : 0x80ffffff );
                round_rect( canvas, cx + (side ? 12 : -25) * u, at + 1.5f * u, cx + (side ? 34 : -4) * u, at + 4.5f * u, 1.5f * u, light ? 0x30000000 : 0x40ffffff );
            }
        }
        if (i == now) round_frame( canvas, t.left, t.top, t.right, t.bottom, 4 * u, 2 * u, col.accent );
        name = { t.left, t.top + picture, t.right, t.bottom };
        text( canvas, ukrainian() ? names[i].uk : names[i].en, name, F_BODY, col.text, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS );
        add_hit( t, K_LAYOUT, i );
    }
    y = top + px( 46 ) + picture + px( 52 );
    r = row( ALONE, -1, T( "Показувати нещодавно додані програми", "Show recently added apps" ), nullptr, px( 150 ) );
    toggle( r, T_ADDED, start_get( START_ADDED ) );
    r = row( ALONE, -1, T( "Показувати нещодавно відкриті елементи в меню «Пуск»", "Show recently opened items in Start" ), nullptr, px( 150 ) );
    toggle( r, T_RECENT, start_get( START_RECENT ) );
}

static void page_taskbar()
{
    DWORD bits = tray_bits();
    RECT r;

    section( T( "Елементи панелі завдань", "Taskbar items" ) );
    r = row( FIRST, -1, T( "Пошук", "Search" ), nullptr, px( 246 ) );
    combo( r, C_SEARCH, combo_value( C_SEARCH ), 230 );
    r = row( MIDDLE, -1, T( "Подання завдань", "Task view" ), nullptr, px( 150 ) );
    toggle( r, T_TASKVIEW, task_view_get() );
    r = row( LAST, -1, T( "Віджети", "Widgets" ), nullptr, px( 246 ) );
    combo( r, C_WIDGETS, combo_value( C_WIDGETS ), 230 );
    section( T( "Поведінка панелі завдань", "Taskbar behaviors" ) );
    r = row( FIRST, -1, T( "Вирівнювання панелі завдань", "Taskbar alignment" ), nullptr, px( 246 ) );
    combo( r, C_ALIGN, combo_value( C_ALIGN ), 230 );
    r = row( MIDDLE, -1, T( "Автоматично приховувати панель завдань", "Automatically hide the taskbar" ), nullptr, px( 150 ) );
    toggle( r, T_AUTOHIDE, bits & TRAY_AUTOHIDE );
    r = row( MIDDLE, -1, T( "Показувати секунди в годиннику системного трея", "Show seconds in system tray clock" ), nullptr, px( 150 ) );
    toggle( r, T_SECONDS, bits & TRAY_SECONDS );
    r = row( LAST, -1, T( "Об’єднувати кнопки панелі завдань і приховувати підписи", "Combine taskbar buttons and hide labels" ), nullptr, px( 286 ) );
    combo( r, C_COMBINE, combo_value( C_COMBINE ), 270 );
}

static void page_system()
{
    WCHAR name[128], model[128];
    RECT r;

    about_text( ABOUT_NAME, name, 128 );
    about_text( ABOUT_MODEL, model, 128 );
    if (is_picture && preview.pixels) image( canvas, preview, left_edge, y, left_edge + px( 128 ), y + px( 80 ), 6 * scale );
    round_frame( canvas, left_edge, y, left_edge + px( 128 ), y + px( 80 ), 6 * scale, 2 * scale, light ? 0xff3a3a3a : 0xff8a8a8a );
    r = { left_edge + px( 146 ), y + px( 14 ), right_edge, y + px( 44 ) };
    text( canvas, name, r, F_SUBTITLE, col.text );
    r = { r.left, r.bottom, r.right, r.bottom + px( 22 ) };
    text( canvas, model, r, F_BODY, col.dim );
    y += px( 108 );
    link_row( I_DISPLAY, page_name( P_DISPLAY ), T( "Масштаб, роздільна здатність, частота", "Scale, resolution, refresh rate" ), P_DISPLAY );
    link_row( I_INFO, page_name( P_ABOUT ), T( "Характеристики пристрою, версія Windows", "Device specifications, Windows specifications" ), P_ABOUT );
}

static void page_display()
{
    DEVMODEW mode = {};
    WCHAR value[64];
    RECT r;

    mode.dmSize = sizeof(mode);
    EnumDisplaySettingsW( nullptr, ENUM_CURRENT_SETTINGS, &mode );
    section( T( "Масштаб і макет", "Scale & layout" ) );
    r = row( ALONE, I_SCALE, T( "Масштаб", "Scale" ), T( "Змінення розміру тексту, програм та інших елементів", "Change the size of text, apps, and other items" ), px( 246 ) );
    combo( r, C_SCALE, combo_value( C_SCALE ), 220 );
    r = row( ALONE, I_RESOLUTION, T( "Роздільна здатність", "Display resolution" ), T( "Така, як на екрані комп’ютера", "As the computer's screen has it" ), px( 180 ) );
    swprintf( value, 64, L"%lu × %lu", mode.dmPelsWidth, mode.dmPelsHeight );
    value_text( r, value );
    r = row( ALONE, I_REFRESH, T( "Частота оновлення", "Refresh rate" ), T( "Така, як на екрані комп’ютера", "As the computer's screen has it" ), px( 180 ) );
    swprintf( value, 64, T( "%lu Гц", "%lu Hz" ), mode.dmDisplayFrequency );
    value_text( r, value );
}

static void about_rows( const int *lines, const WCHAR *const *names, int count )
{
    for (int i = 0; i < count; i++)
    {
        WCHAR value[256];
        RECT r = { left_edge, y, right_edge, y + px( i == count - 1 ? 40 : 34 ) }, t;

        about_text( lines[i], value, 256 );
        card_shape( r, count == 1 ? ALONE : i == 0 ? FIRST : i == count - 1 ? LAST : MIDDLE, col.card );
        t = { r.left + px( 58 ), r.top, r.left + px( 240 ), r.bottom };
        text( canvas, names[i], t, F_BODY, col.text );
        t = { r.left + px( 250 ), r.top, r.right - px( 12 ), r.bottom };
        text( canvas, value, t, F_BODY, col.dim, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS );
        y = r.bottom;
    }
}

static void page_about()
{
    static const int device[] = { ABOUT_NAME, ABOUT_MODEL, ABOUT_CPU, ABOUT_MEMORY, ABOUT_DISK, ABOUT_TYPE }, windows[] = { ABOUT_EDITION, ABOUT_VERSION, ABOUT_BUILD };
    const WCHAR *const device_names[] = { T( "Ім’я пристрою", "Device name" ), T( "Телефон", "Phone" ), T( "Процесор", "Processor" ), T( "Оперативна пам’ять", "Installed RAM" ), T( "Диск C:", "Disk C:" ), T( "Тип системи", "System type" ) };
    const WCHAR *const windows_names[] = { T( "Випуск", "Edition" ), T( "Версія", "Version" ), T( "Збірка ОС", "OS build" ) };

    section( T( "Характеристики пристрою", "Device specifications" ) );
    about_rows( device, device_names, 6 );
    section( T( "Характеристики Windows", "Windows specifications" ) );
    about_rows( windows, windows_names, 3 );
}

/**********************************************************************
 *          The window
 */

static const int BAR_HEIGHT = 48;  /* the title bar's, in dips */

static void draw_frame()
{
    static const Page nav[] = { P_SYSTEM, P_PERSONALIZATION };
    RECT client, r;
    POINT origin = {};
    float s = scale;
    int nav_width = canvas.width < px( 820 ) ? px( 220 ) : px( 300 );
    int sw = GetSystemMetrics( SM_CXSCREEN ), sh = GetSystemMetrics( SM_CYSCREEN );

    /* Mica: the blurred wallpaper as if the window were a hole over it */
    GetClientRect( window, &client );
    ClientToScreen( window, &origin );
    for (int py = 0; py < canvas.height; py++)
    {
        float fy = fminf( fmaxf( (py + origin.y + 0.5f) * mica.height / sh - 0.5f, 0 ), mica.height - 1.001f );
        int y0 = (int)fy;
        float ty = fy - y0;
        uint32_t *out = canvas.pixels + (size_t)py * canvas.width;
        const uint32_t *a = mica.pixels + y0 * mica.width, *b = a + (mica.height > 1 ? mica.width : 0);

        for (int x = 0; x < canvas.width; x++)
        {
            float fx = fminf( fmaxf( (x + origin.x + 0.5f) * mica.width / sw - 0.5f, 0 ), mica.width - 1.001f );
            int x0 = (int)fx, tx = (int)((fx - x0) * 256), tv = (int)(ty * 256);
            uint32_t c = 0xff000000;

            for (int k = 0; k < 24; k += 8)
            {
                int top = (a[x0] >> k & 255) * (256 - tx) + (a[x0 + 1] >> k & 255) * tx;
                int low = (b[x0] >> k & 255) * (256 - tx) + (b[x0 + 1] >> k & 255) * tx;
                c |= (uint32_t)((top * (256 - tv) + low * tv + 32768) >> 16) << k;
            }
            out[x] = c;
        }
    }

    hit_count = 0;

    /* the pages */
    left_edge = nav_width + px( 32 );
    right_edge = canvas.width - px( 40 );
    if (right_edge - left_edge > px( 1000 )) left_edge += (right_edge - left_edge - px( 1000 )) / 2, right_edge = left_edge + px( 1000 );
    {
        float k = (GetTickCount() - entered) / 220.0f;
        int slide = k < 1 ? (int)(px( 28 ) * (1 - k) * (1 - k) * (1 - k)) : 0, start;

        y = start = px( BAR_HEIGHT + 4 ) - scroll + slide;
        r = { left_edge, y, right_edge, y + px( 44 ) };
        if (page != P_PERSONALIZATION && page != P_SYSTEM)
        {
            const WCHAR *up = page_name( parent_of( page ) );
            RECT u = { r.left, r.top, r.left + text_width( up, F_TITLE ), r.bottom };

            text( canvas, up, u, F_TITLE, is_hot( K_PARENT, 0 ) ? col.text : col.dim );
            add_hit( u, K_PARENT, 0 );
            chevron( u.right + px( 18 ), (u.top + u.bottom) / 2.0f + scale, false, col.dim );
            r.left = u.right + px( 36 );
        }
        text( canvas, page_name( page ), r, F_TITLE, col.text );
        y += px( 60 );
        switch (page)
        {
        case P_PERSONALIZATION: page_personalization(); break;
        case P_BACKGROUND: page_background(); break;
        case P_COLORS: page_colors(); break;
        case P_THEMES: page_themes(); break;
        case P_START: page_start(); break;
        case P_TASKBAR: page_taskbar(); break;
        case P_SYSTEM: page_system(); break;
        case P_DISPLAY: page_display(); break;
        case P_ABOUT: page_about(); break;
        default: break;
        }
        content_height = y - start + px( 32 );
    }

    /* what scrolled under the title bar goes; hits there too */
    if (scroll)
    {
        int bar = px( BAR_HEIGHT );
        static Picture strip;

        strip.create( 1, 1 );
        for (int py = 0; py < bar; py++)
            for (int x = nav_width; x < canvas.width; x++)
            {
                float fy = fminf( fmaxf( (py + origin.y + 0.5f) * mica.height / sh, 0 ), mica.height - 1 ), fx = fminf( fmaxf( (x + origin.x + 0.5f) * mica.width / sw, 0 ), mica.width - 1 );
                canvas.pixels[(size_t)py * canvas.width + x] = mica.pixels[(int)fy * mica.width + (int)fx];
            }
        for (int i = 0; i < hit_count; i++) if (hits[i].r.top < bar) hits[i].r.top = bar;
    }
    /* the scroll bar, thin, as Windows 11 has it at rest */
    if (content_height > canvas.height - px( BAR_HEIGHT ))
    {
        float room = canvas.height - px( BAR_HEIGHT ) - 8 * s, size = room * (canvas.height - px( BAR_HEIGHT )) / content_height, at = px( BAR_HEIGHT ) + 4 * s + room * scroll / content_height;
        round_rect( canvas, canvas.width - 7 * s, at, canvas.width - 4 * s, at + size, 1.5f * s, col.strong );
    }

    /* the title bar */
    r = { 0, 0, px( 46 ), px( BAR_HEIGHT ) };
    if (history_count && is_hot( K_BACK, 0 )) round_rect( canvas, 5 * s, 6 * s, 42 * s, 42 * s, 4 * s, col.nav_hot );
    {
        Color c = history_count ? col.text : (light ? 0x5c000000 : 0x5dffffff);
        line( canvas, 17 * s, 24 * s, 30 * s, 24 * s, 1.2f * s, c );
        line( canvas, 17 * s, 24 * s, 22.5f * s, 18.5f * s, 1.2f * s, c );
        line( canvas, 17 * s, 24 * s, 22.5f * s, 29.5f * s, 1.2f * s, c );
    }
    if (history_count) add_hit( r, K_BACK, 0 );
    r = { px( 50 ), 0, px( 250 ), px( BAR_HEIGHT ) };
    text( canvas, T( "Параметри", "Settings" ), r, F_CAPTION, col.text );
    for (int i = 0; i < 3; i++)
    {
        static const Kind kinds[] = { K_MIN, K_MAX, K_CLOSE };
        RECT b = { canvas.width - px( 46 ) * (3 - i), 0, canvas.width - px( 46 ) * (2 - i), px( 32 ) };
        float cx = (b.left + b.right) / 2.0f, cy = (b.top + b.bottom) / 2.0f;
        bool over = is_hot( kinds[i], 0 );
        Color c = i == 2 && over ? 0xffffffff : col.text;

        if (over) round_rect( canvas, b.left, b.top, b.right, b.bottom, 0, i == 2 ? 0xffc42b1c : col.nav_hot );
        if (i == 0) line( canvas, cx - 5 * s, cy, cx + 5 * s, cy, s, c );
        else if (i == 1 && !IsZoomed( window )) round_frame( canvas, cx - 5 * s, cy - 5 * s, cx + 5 * s, cy + 5 * s, 1.5f * s, s, c );
        else if (i == 1)
        {
            round_frame( canvas, cx - 5 * s, cy - 3 * s, cx + 3 * s, cy + 5 * s, 1.5f * s, s, c );
            line( canvas, cx - 2.5f * s, cy - 5 * s, cx + 4 * s, cy - 5 * s, s, c );
            line( canvas, cx + 5 * s, cy - 4 * s, cx + 5 * s, cy + 2.5f * s, s, c );
        }
        else
        {
            line( canvas, cx - 4.5f * s, cy - 4.5f * s, cx + 4.5f * s, cy + 4.5f * s, s, c );
            line( canvas, cx + 4.5f * s, cy - 4.5f * s, cx - 4.5f * s, cy + 4.5f * s, s, c );
        }
        add_hit( b, kinds[i], 0 );
    }

    /* who it is, and the parts */
    {
        WCHAR user[128] = L"", name[128];
        DWORD size = 128;
        float cx = 46 * s, cy = (BAR_HEIGHT + 36) * s;

        GetUserNameW( user, &size );
        circle( canvas, cx, cy, 28 * s, light ? 0xffd9d9d9 : 0xff454545 );
        ring( canvas, cx, cy - 7 * s, 7.5f * s, 1.6f * s, col.text );
        for (float a = 3.35f; a < 6.1f; a += 0.06f)
            line( canvas, cx + 14 * s * cosf( a ), cy + 16 * s + 12 * s * sinf( a ), cx + 14 * s * cosf( a + 0.06f ), cy + 16 * s + 12 * s * sinf( a + 0.06f ), 1.6f * s, col.text );
        about_text( ABOUT_MODEL, name, 128 );
        r = { px( 88 ), (LONG)cy - px( name[0] ? 19 : 10 ), nav_width, (LONG)cy + px( name[0] ? 1 : 10 ) };
        text( canvas, user, r, F_STRONG, col.text );
        r = { r.left, r.bottom, r.right, r.bottom + px( 18 ) };
        text( canvas, name, r, F_CAPTION, col.dim, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS );
        for (int i = 0; i < ARRAYSIZE(nav); i++)
        {
            RECT b = { px( 14 ), px( BAR_HEIGHT + 92 ) + i * px( 40 ), nav_width - px( 4 ), px( BAR_HEIGHT + 92 ) + i * px( 40 ) + px( 36 ) };
            bool on = parent_of( page ) == nav[i];
            float ix = b.left + px( 13 ), iy = (b.top + b.bottom) / 2.0f;

            if (on || is_hot( K_NAV, nav[i] )) round_rect( canvas, b.left, b.top, b.right, b.bottom, 4 * s, on ? col.nav_on : col.nav_hot );
            if (on) round_rect( canvas, b.left, iy - 8 * s, b.left + 3 * s, iy + 8 * s, 1.5f * s, col.accent );
            if (nav[i] == P_SYSTEM)
            {
                round_rect( canvas, ix, iy - 8 * s, ix + 18 * s, iy + 4 * s, 2 * s, 0xff1b82d6 );
                round_rect( canvas, ix + 1.5f * s, iy - 6.5f * s, ix + 16.5f * s, iy + 2.5f * s, s, 0xff57c1f3 );
                round_rect( canvas, ix + 7.5f * s, iy + 4 * s, ix + 10.5f * s, iy + 7 * s, 0, 0xff8a8a8a );
                round_rect( canvas, ix + 4 * s, iy + 6.5f * s, ix + 14 * s, iy + 8 * s, 0.7f * s, 0xff8a8a8a );
            }
            else
            {
                line( canvas, ix + 16 * s, iy - 7 * s, ix + 8 * s, iy + 1.5f * s, 3.6f * s, 0xff4a90d9 );
                circle( canvas, ix + 5.2f * s, iy + 4.4f * s, 3.8f * s, 0xffe8833a );
                circle( canvas, ix + 3 * s, iy + 7 * s, 1.6f * s, 0xffe8833a );
            }
            r = { b.left + px( 46 ), b.top, b.right, b.bottom };
            text( canvas, page_name( nav[i] ), r, F_BODY, col.text );
            add_hit( b, K_NAV, nav[i] );
        }
    }
}

static void invalidate()
{
    InvalidateRect( window, nullptr, FALSE );
}

static void load_colors()
{
    bool system_light, apps_light;

    modes_get( &system_light, &apps_light );
    light = apps_light;
    col = light ? light_colors : dark_colors;
    make_mica( wallpaper_is_picture() && wallpaper_current( wallpaper ) ? wallpaper : nullptr, col.flat, col.tint, mica );
}

static void load_background()
{
    is_picture = wallpaper_is_picture();
    if (!wallpaper_current( wallpaper )) wallpaper[0] = 0;
    if (is_picture) load_image( wallpaper, px( 340 ), px( 340 ) * 9 / 16, preview );
}

static void load_pictures()
{
    WCHAR folder[MAX_PATH], path[MAX_PATH];

    picture_count = wallpaper_recent( picture_paths, 5 );
    for (int i = 0; i < picture_count; i++) load_image( picture_paths[i], px( 112 ), px( 112 ), pictures[i] );
    GetWindowsDirectoryW( folder, MAX_PATH );
    for (int i = 0; i < ARRAYSIZE(themes); i++)
    {
        if (theme_pictures[i].pixels) continue;
        swprintf( path, MAX_PATH, L"%ls\\Web\\Wallpaper\\%ls", folder, themes[i].picture );
        load_image( path, px( 240 ), px( 135 ), theme_pictures[i] );
    }
}

static void limit_scroll()
{
    int most = max( 0, content_height - (canvas.height - px( BAR_HEIGHT )) );

    scroll = scroll < 0 ? 0 : scroll > most ? most : scroll;
}

static void animate()
{
    SetTimer( window, 1, 10, nullptr );
}

static void show_page( Page to, bool back = false )
{
    if (to == page && !back) return;
    if (!back && history_count < ARRAYSIZE(history)) history[history_count++] = page;
    page = to;
    scroll = 0;
    focused = -1;
    entered = GetTickCount();
    if (to == P_BACKGROUND || to == P_PERSONALIZATION) load_pictures();
    animate();
    invalidate();
}

/**********************************************************************
 *          Lists of the combo boxes
 */

static Picture list_canvas;
static const WCHAR *list_names[16];
static int list_count, list_current, list_hot, list_result;

static void list_paint( HWND hwnd )
{
    PAINTSTRUCT ps;
    RECT r;
    HDC dc = BeginPaint( hwnd, &ps );

    GetClientRect( hwnd, &r );
    if (list_canvas.create( r.right, r.bottom ))
    {
        fill( list_canvas, r, col.flyout );
        round_frame( list_canvas, 0, 0, r.right, r.bottom, 8 * scale, scale, col.flyout_border );
        for (int i = 0; i < list_count; i++)
        {
            RECT b = { px( 5 ), px( 4 ) + i * px( 40 ), r.right - px( 5 ), px( 4 ) + i * px( 40 ) + px( 36 ) }, t = { b.left + px( 11 ), b.top, b.right, b.bottom };

            if (i == list_current || i == list_hot) round_rect( list_canvas, b.left, b.top, b.right, b.bottom, 4 * scale, i == list_hot ? col.nav_on : col.nav_hot );
            if (i == list_current) round_rect( list_canvas, b.left, b.top + px( 10 ), b.left + 3 * scale, b.bottom - px( 10 ), 1.5f * scale, col.accent );
            text( list_canvas, list_names[i], t, F_BODY, col.text );
        }
        BitBlt( dc, 0, 0, r.right, r.bottom, list_canvas.dc, 0, 0, SRCCOPY );
    }
    EndPaint( hwnd, &ps );
}

static LRESULT CALLBACK list_proc( HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam )
{
    POINT at = { GET_X_LPARAM( lparam ), GET_Y_LPARAM( lparam ) };
    RECT r;
    int over;

    GetClientRect( hwnd, &r );
    over = PtInRect( &r, at ) ? (at.y - px( 4 )) / px( 40 ) : -1;
    if (over >= list_count) over = -1;
    switch (message)
    {
    case WM_PAINT: list_paint( hwnd ); return 0;
    case WM_ERASEBKGND: return 1;
    case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
    case WM_MOUSEMOVE:
        if (over != list_hot) list_hot = over, InvalidateRect( hwnd, nullptr, FALSE );
        return 0;
    case WM_LBUTTONDOWN:
        if (over < 0) list_result = -2;
        return 0;
    case WM_LBUTTONUP:
        if (over >= 0) list_result = over;
        return 0;
    case WM_CAPTURECHANGED:
        if ((HWND)lparam != hwnd && list_result == -1) list_result = -2;
        return 0;
    }
    return DefWindowProcW( hwnd, message, wparam, lparam );
}

/* the list over the box, the item chosen now at the box's place, as Windows 11 opens it */
static int choose( int id, const RECT &box )
{
    DWORD corner = 2 /* DWMWCP_ROUND */;
    int width = box.right - box.left, height;
    POINT at = { box.left, box.top };
    MONITORINFO monitor = { sizeof(monitor) };
    HWND list;
    MSG msg;

    combo_options( id, list_names, &list_count, &list_current );
    if (!list_count) return -1;
    for (int i = 0; i < list_count; i++) width = max( width, text_width( list_names[i], F_BODY ) + px( 40 ) );
    height = list_count * px( 40 ) + px( 4 );
    ClientToScreen( window, &at );
    at.x -= width - (box.right - box.left);
    at.y -= px( 6 ) + max( list_current, 0 ) * px( 40 );
    GetMonitorInfoW( MonitorFromWindow( window, MONITOR_DEFAULTTONEAREST ), &monitor );
    at.y = min( max( at.y, monitor.rcWork.top + px( 4 ) ), monitor.rcWork.bottom - height - px( 4 ) );
    list_hot = -1;
    list_result = -1;
    list = CreateWindowExW( WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"ArcticSettingsList", L"", WS_POPUP, at.x, at.y, width, height,
                            window, nullptr, GetModuleHandleW( nullptr ), nullptr );
    DwmSetWindowAttribute( list, 33, &corner, sizeof(corner) );
    ShowWindow( list, SW_SHOWNOACTIVATE );
    SetCapture( list );
    while (list_result == -1 && GetMessageW( &msg, nullptr, 0, 0 ))
    {
        if (msg.message == WM_KEYDOWN)
        {
            if (msg.wParam == VK_ESCAPE) list_result = -2;
            else if (msg.wParam == VK_DOWN || msg.wParam == VK_UP)
            {
                list_hot = list_hot < 0 ? max( list_current, 0 ) : (list_hot + (msg.wParam == VK_DOWN ? 1 : list_count - 1)) % list_count;
                InvalidateRect( list, nullptr, FALSE );
            }
            else if (msg.wParam == VK_RETURN || msg.wParam == VK_SPACE) list_result = list_hot < 0 ? -2 : list_hot;
            continue;
        }
        TranslateMessage( &msg );
        DispatchMessageW( &msg );
    }
    ReleaseCapture();
    DestroyWindow( list );
    return list_result >= 0 && list_result != list_current ? list_result : -1;
}

/**********************************************************************
 *          What is done
 */

static void background_changed()
{
    load_background();
    load_colors();
    load_pictures();
    invalidate();
}

static void browse_picture()
{
    WCHAR path[MAX_PATH] = L"", folder[MAX_PATH];
    OPENFILENAMEW open = { sizeof(open) };

    open.hwndOwner = window;
    open.lpstrFilter = ukrainian() ? L"Зображення\0*.jpg;*.jpeg;*.png;*.bmp;*.gif;*.tif;*.tiff;*.webp\0" : L"Pictures\0*.jpg;*.jpeg;*.png;*.bmp;*.gif;*.tif;*.tiff;*.webp\0";
    open.lpstrFile = path;
    open.nMaxFile = MAX_PATH;
    open.lpstrTitle = T( "Відкриття", "Open" );
    if (!SHGetFolderPathW( nullptr, CSIDL_MYPICTURES, nullptr, SHGFP_TYPE_CURRENT, folder )) open.lpstrInitialDir = folder;
    open.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY | OFN_EXPLORER;
    if (!GetOpenFileNameW( &open )) return;
    wallpaper_set( path, wallpaper_fit() );
    background_changed();
}

static void browse_color()
{
    static COLORREF custom[16];
    CHOOSECOLORW choose_ = { sizeof(choose_) };

    choose_.hwndOwner = window;
    choose_.rgbResult = desktop_color();
    choose_.lpCustColors = custom;
    choose_.Flags = CC_RGBINIT | CC_FULLOPEN;
    if (!ChooseColorW( &choose_ )) return;
    desktop_color_set( choose_.rgbResult );
    background_changed();
}

static void apply_theme( const Theme &theme )
{
    WCHAR folder[MAX_PATH], path[MAX_PATH];

    GetWindowsDirectoryW( folder, MAX_PATH );
    swprintf( path, MAX_PATH, L"%ls\\Web\\Wallpaper\\%ls", folder, theme.picture );
    custom_mode = -1;
    modes_set( theme.light, theme.light );
    wallpaper_set( path, FIT_FILL );
    background_changed();
}

static void combo_chosen( int id, int value )
{
    int low, now, high;

    switch (id)
    {
    case C_BACKGROUND:
        if (value) desktop_color_set( desktop_color() );
        else if (picture_count || (load_pictures(), picture_count)) wallpaper_set( picture_paths[0], wallpaper_fit() );
        background_changed();
        break;
    case C_FIT: wallpaper_set( nullptr, value ); break;
    case C_MODE:
        custom_mode = value == 2;
        if (value != 2) modes_set( value == 0, value == 0 );
        load_colors();
        break;
    case C_SEARCH: search_mode_set( value ); break;
    case C_ALIGN: bar_set( BAR_CENTER, value ); break;
    case C_WIDGETS: bar_set( BAR_WIDGETS, value ); break;
    case C_COMBINE: tray_bits_set( (tray_bits() & ~TRAY_COMBINE) | value << 4 ); break;
    case C_SCALE: if (scale_get( &low, &now, &high )) scale_set( low + value ); break;
    }
    invalidate();
}

static void toggled( int id )
{
    bool on = false;

    switch (id)
    {
    case T_TRANSPARENT: transparency_set( on = !transparency_get() ); break;
    case T_TASKVIEW: task_view_set( on = !task_view_get() ); break;
    case T_AUTOHIDE: on = !(tray_bits() & TRAY_AUTOHIDE); tray_bits_set( tray_bits() ^ TRAY_AUTOHIDE ); break;
    case T_SECONDS: on = !(tray_bits() & TRAY_SECONDS); tray_bits_set( tray_bits() ^ TRAY_SECONDS ); break;
    case T_ADDED: start_set( START_ADDED, on = !start_get( START_ADDED ) ); break;
    case T_RECENT: start_set( START_RECENT, on = !start_get( START_RECENT ) ); break;
    }
    knob.id = id;
    knob.to = on;
    knob.start = GetTickCount();
    animate();
}

static void act( const Hit &hit )
{
    bool system_light, apps_light;
    int chosen;

    switch (hit.kind)
    {
    case K_MIN: ShowWindow( window, SW_MINIMIZE ); break;
    case K_MAX: ShowWindow( window, IsZoomed( window ) ? SW_RESTORE : SW_MAXIMIZE ); break;
    case K_CLOSE: PostMessageW( window, WM_CLOSE, 0, 0 ); break;
    case K_BACK: if (history_count) show_page( history[--history_count], true ); break;
    case K_NAV: case K_LINK: show_page( (Page)hit.id ); break;
    case K_PARENT: show_page( parent_of( page ) ); break;
    case K_TOGGLE: toggled( hit.id ); break;
    case K_COMBO: if ((chosen = choose( hit.id, hit.r )) >= 0) combo_chosen( hit.id, chosen ); break;
    case K_BUTTON: if (hit.id) browse_color(); else browse_picture(); break;
    case K_PICTURE: wallpaper_set( picture_paths[hit.id], wallpaper_fit() ); background_changed(); break;
    case K_THEME: apply_theme( themes[hit.id] ); break;
    case K_SWATCH: desktop_color_set( swatches[hit.id] ); background_changed(); break;
    case K_LAYOUT: start_set( START_LAYOUT, hit.id ); break;
    case K_RADIO:
        modes_get( &system_light, &apps_light );
        if (hit.id < 2) system_light = hit.id == 0;
        else apps_light = hit.id == 2;
        modes_set( system_light, apps_light );
        load_colors();
        break;
    default: break;
    }
    invalidate();
}

static Hit hit_at( POINT at )
{
    for (int i = hit_count; i--;) if (PtInRect( &hits[i].r, at )) return hits[i];
    return {};
}

static Page page_of( const WCHAR *command )
{
    static const struct { const WCHAR *word; Page page; } words[] =
    {
        { L"personalization-background", P_BACKGROUND }, { L"background", P_BACKGROUND }, { L"colors", P_COLORS }, { L"themes", P_THEMES },
        { L"personalization-start", P_START }, { L"taskbar", P_TASKBAR }, { L"personalization", P_PERSONALIZATION }, { L"display", P_DISPLAY },
        { L"desk.cpl", P_PERSONALIZATION }, { L"sysdm.cpl", P_ABOUT }, { L"about", P_ABOUT }, { L"userpasswords", P_ABOUT }, { L"system", P_SYSTEM }, { L"start", P_START },
    };
    WCHAR lower[512];

    wcsncpy( lower, command, 511 );
    lower[511] = 0;
    _wcslwr( lower );
    for (auto &w : words) if (wcsstr( lower, w.word )) return w.page;
    return P_PERSONALIZATION;
}

static void set_scale( UINT dpi )
{
    scale = dpi / 96.0f;
    fonts_create();
    for (auto &p : theme_pictures) p.destroy();
    load_background();
    load_colors();
    load_pictures();
}

static LRESULT CALLBACK window_proc( HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam )
{
    switch (message)
    {
    case WM_NCCALCSIZE:
        /* the whole window is ours, the title bar too; maximized, its frame is outside the screen */
        if (wparam && IsZoomed( hwnd ))
        {
            RECT &r = ((NCCALCSIZE_PARAMS *)lparam)->rgrc[0];
            MONITORINFO monitor = { sizeof(monitor) };

            GetMonitorInfoW( MonitorFromRect( &r, MONITOR_DEFAULTTONEAREST ), &monitor );
            IntersectRect( &r, &r, &monitor.rcWork );
        }
        return 0;
    case WM_NCPAINT: return 0;
    case WM_NCACTIVATE: return TRUE;
    case WM_ERASEBKGND: return 1;
    case WM_NCHITTEST:
    {
        POINT at = { GET_X_LPARAM( lparam ), GET_Y_LPARAM( lparam ) };
        RECT r;
        int edge = px( 6 ), x, v;

        GetWindowRect( hwnd, &r );
        if (!IsZoomed( hwnd ))
        {
            x = at.x < r.left + edge ? 0 : at.x >= r.right - edge ? 2 : 1;
            v = at.y < r.top + edge ? 0 : at.y >= r.bottom - edge ? 2 : 1;
            static const int codes[3][3] = { { HTTOPLEFT, HTTOP, HTTOPRIGHT }, { HTLEFT, HTCLIENT, HTRIGHT }, { HTBOTTOMLEFT, HTBOTTOM, HTBOTTOMRIGHT } };
            if (codes[v][x] != HTCLIENT) return codes[v][x];
        }
        ScreenToClient( hwnd, &at );
        if (at.y < px( BAR_HEIGHT ) && hit_at( at ).kind == K_NONE) return HTCAPTION;
        return HTCLIENT;
    }
    case WM_GETMINMAXINFO:
        ((MINMAXINFO *)lparam)->ptMinTrackSize = { px( 620 ), px( 420 ) };
        break;
    case WM_PAINT:
    {
        PAINTSTRUCT ps;
        RECT r;
        HDC dc = BeginPaint( hwnd, &ps );

        GetClientRect( hwnd, &r );
        if (canvas.create( r.right, r.bottom ))
        {
            int before = scroll;

            draw_frame();
            limit_scroll();
            if (scroll != before) draw_frame();
            BitBlt( dc, 0, 0, r.right, r.bottom, canvas.dc, 0, 0, SRCCOPY );
        }
        EndPaint( hwnd, &ps );
        return 0;
    }
    case WM_SIZE: case WM_MOVE: invalidate(); return 0;
    case WM_TIMER:
        if (GetTickCount() - entered > 240 && (knob.id < 0 || GetTickCount() - knob.start > 150))
        {
            KillTimer( hwnd, 1 );
            knob.id = -1;
        }
        invalidate();
        return 0;
    case WM_MOUSEMOVE:
    {
        Hit over = hit_at( { GET_X_LPARAM( lparam ), GET_Y_LPARAM( lparam ) } );
        TRACKMOUSEEVENT track = { sizeof(track), TME_LEAVE, hwnd };

        TrackMouseEvent( &track );
        if (!same( over, hot )) hot = over, invalidate();
        return 0;
    }
    case WM_MOUSELEAVE: case WM_NCMOUSEMOVE:
        if (hot.kind != K_NONE) hot = {}, invalidate();
        break;
    case WM_LBUTTONDOWN:
        focused = -1;
        pressed = hit_at( { GET_X_LPARAM( lparam ), GET_Y_LPARAM( lparam ) } );
        hot = pressed;
        SetCapture( hwnd );
        invalidate();
        return 0;
    case WM_LBUTTONUP:
    {
        Hit up = hit_at( { GET_X_LPARAM( lparam ), GET_Y_LPARAM( lparam ) } ), was = pressed;

        if (GetCapture() == hwnd) ReleaseCapture();
        pressed = {};
        if (was.kind != K_NONE && same( up, was )) act( up );
        invalidate();
        return 0;
    }
    case WM_MOUSEWHEEL:
        scroll -= GET_WHEEL_DELTA_WPARAM( wparam ) * px( 64 ) / WHEEL_DELTA;
        limit_scroll();
        invalidate();
        return 0;
    case WM_KEYDOWN:
        if (wparam == VK_TAB && hit_count) focused = (focused + (GetKeyState( VK_SHIFT ) < 0 ? hit_count - 1 : 1)) % hit_count;
        else if ((wparam == VK_RETURN || wparam == VK_SPACE) && focused >= 0 && focused < hit_count) act( hits[focused] );
        else if (wparam == VK_BACK || wparam == VK_BROWSER_BACK) act( { {}, K_BACK, 0 } );
        else if (wparam == VK_NEXT || wparam == VK_DOWN) scroll += px( wparam == VK_NEXT ? 400 : 60 ), limit_scroll();
        else if (wparam == VK_PRIOR || wparam == VK_UP) scroll -= px( wparam == VK_PRIOR ? 400 : 60 ), limit_scroll();
        invalidate();
        return 0;
    case WM_XBUTTONUP: if (GET_XBUTTON_WPARAM( wparam ) == XBUTTON1) act( { {}, K_BACK, 0 } ); return TRUE;
    case WM_DPICHANGED:
    {
        const RECT *r = (const RECT *)lparam;

        set_scale( HIWORD( wparam ) );
        SetWindowPos( hwnd, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE );
        invalidate();
        return 0;
    }
    case WM_SETTINGCHANGE: case WM_SYSCOLORCHANGE:
        load_background();
        load_colors();
        invalidate();
        break;
    case WM_COPYDATA:  /* started again with a page */
        show_page( page_of( (const WCHAR *)((COPYDATASTRUCT *)lparam)->lpData ) );
        if (IsIconic( hwnd )) ShowWindow( hwnd, SW_RESTORE );
        SetForegroundWindow( hwnd );
        return TRUE;
    case WM_DESTROY: PostQuitMessage( 0 ); return 0;
    }
    return DefWindowProcW( hwnd, message, wparam, lparam );
}

/* a panel of somebody else's (timedate.cpl, mmsys.cpl) opens as ever */
static bool other_panel( const WCHAR *command )
{
    WCHAR name[MAX_PATH], path[MAX_PATH], parameters[512];
    const WCHAR *dot = StrStrIW( command, L".cpl" ), *start = dot;
    int len;

    if (!dot || StrStrIW( command, L"desk.cpl" ) || StrStrIW( command, L"sysdm.cpl" )) return false;
    while (start > command && !wcschr( L" \"\\/", start[-1] )) start--;
    len = dot + 4 - start;
    wcsncpy( name, start, len );
    name[len] = 0;
    if (!SearchPathW( nullptr, name, nullptr, MAX_PATH, path, nullptr )) return false;
    swprintf( parameters, 512, L"shell32.dll,Control_RunDLL %ls", start );
    ShellExecuteW( nullptr, nullptr, L"rundll32.exe", parameters, nullptr, SW_SHOWNORMAL );
    return true;
}

int WINAPI wWinMain( HINSTANCE instance, HINSTANCE, PWSTR command, int show )
{
    WNDCLASSW cls = {};
    MONITORINFO monitor = { sizeof(monitor) };
    POINT zero = {};
    HWND there;
    MSG msg;
    int width, height;

    if (other_panel( command )) return 0;
    if ((there = FindWindowW( L"ArcticSettings", nullptr )))
    {
        COPYDATASTRUCT data = { 1, (DWORD)(wcslen( command ) + 1) * 2, command };

        AllowSetForegroundWindow( ASFW_ANY );
        SendMessageW( there, WM_COPYDATA, 0, (LPARAM)&data );
        return 0;
    }
    SetProcessDpiAwarenessContext( DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2 );
    CoInitializeEx( nullptr, COINIT_APARTMENTTHREADED );
    scale = GetDpiForSystem() / 96.0f;
    page = page_of( command );
    cls.hInstance = instance;
    cls.hCursor = LoadCursorW( nullptr, IDC_ARROW );
    cls.hIcon = LoadIconW( instance, MAKEINTRESOURCEW( 1 ) );
    cls.lpfnWndProc = list_proc;
    cls.lpszClassName = L"ArcticSettingsList";
    RegisterClassW( &cls );
    cls.lpfnWndProc = window_proc;
    cls.lpszClassName = L"ArcticSettings";
    RegisterClassW( &cls );

    GetMonitorInfoW( MonitorFromPoint( zero, MONITOR_DEFAULTTOPRIMARY ), &monitor );
    width = min( px( 1120 ), (int)(monitor.rcWork.right - monitor.rcWork.left) - px( 24 ) );
    height = min( px( 760 ), (int)(monitor.rcWork.bottom - monitor.rcWork.top) - px( 24 ) );
    set_scale( GetDpiForSystem() );
    window = CreateWindowExW( WS_EX_APPWINDOW, cls.lpszClassName, T( "Параметри", "Settings" ), WS_OVERLAPPEDWINDOW,
                              (monitor.rcWork.left + monitor.rcWork.right - width) / 2, (monitor.rcWork.top + monitor.rcWork.bottom - height) / 2,
                              width, height, nullptr, nullptr, instance, nullptr );
    SetWindowPos( window, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED );
    ShowWindow( window, show == SW_HIDE ? SW_SHOWNORMAL : show );
    while (GetMessageW( &msg, nullptr, 0, 0 ) > 0)
    {
        TranslateMessage( &msg );
        DispatchMessageW( &msg );
    }
    return 0;
}
