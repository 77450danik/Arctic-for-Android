/*
 * Arctic desktop composition engine for Android: the windows' effects
 *
 * Rounded corners, backdrops, live thumbnails and the animations of Windows
 * 11, as compositor.c of the PC has them: what each window looks like in the
 * frame being drawn. vk.c draws it.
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

#include <math.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

#include "ntstatus.h"
#define WIN32_NO_STATUS
#include "windef.h"
#include "winbase.h"
#include "winternl.h"
#include "winuser.h"
#include "wine/debug.h"

#include "compositor.h"

WINE_DEFAULT_DEBUG_CHANNEL(dwm);

bool            animating;
uint64_t        frame_clock;
static struct list window_states = LIST_INIT( window_states );
static bool     windows_known;               /* the first list came: windows that show later animate */

/* Aero Snap: where a window dragged to a screen edge would go */
#define SNAP_GROW_MS 200
#define SNAP_FADE_MS 150
static uint32_t     snap_hwnd;               /* the window it is shown for, 0 once it goes */
static struct frect snap_from, snap_to;      /* it grows from the pointer to where the window would go */
static uint64_t     snap_start;              /* µs, 0: not shown */
static bool         snap_leaving;            /* it fades away */

#define CORNER_RADIUS 4
#define CORNER_RADIUS_11 8   /* with the visual style of Windows 11 */

/* the unix side has no user32 */
static void set_rect( RECT *rect, int left, int top, int right, int bottom )
{
    rect->left = left;
    rect->top = top;
    rect->right = right;
    rect->bottom = bottom;
}

static bool rect_equal( const RECT *a, const RECT *b )
{
    return a->left == b->left && a->top == b->top && a->right == b->right && a->bottom == b->bottom;
}

/* y of the cubic Bezier through (0,0), (x1,y1), (x2,y2), (1,1) at x */
static float bezier( float x1, float y1, float x2, float y2, float x )
{
    float lo = 0, hi = 1, t = x, u;

    for (int i = 0; i < 24; i++)
    {
        float bx;

        u = 1 - t;
        bx = 3 * u * u * t * x1 + 3 * u * t * t * x2 + t * t * t;
        if (bx < x) lo = t;
        else hi = t;
        t = (lo + hi) / 2;
    }
    u = 1 - t;
    return 3 * u * u * t * y1 + 3 * u * t * t * y2 + t * t * t;
}

/* things coming in slow down, things going out speed up */
static float decelerate( float x ) { return bezier( 0.1f, 0.9f, 0.2f, 1.0f, x ); }
static float accelerate( float x ) { return bezier( 0.7f, 0.0f, 1.0f, 0.5f, x ); }

static struct window_state *window_state( uint32_t hwnd )
{
    struct window_state *ws;

    LIST_FOR_EACH_ENTRY( ws, &window_states, struct window_state, link ) if (ws->hwnd == hwnd) return ws;
    return NULL;
}

/* what dwmapi was told about the window */
static void apply_attributes( struct window_state *ws )
{
    ws->has_attr = false;
    for (uint32_t i = 0; i < attribute_count; i++)
    {
        if (attributes[i].type != ARCTIC_DWM_WINDOW || attributes[i].hwnd != ws->hwnd) continue;
        ws->attr = attributes[i].u.window;
        ws->has_attr = true;
        return;
    }
}

static struct window_state *get_window_state( uint32_t hwnd )
{
    struct window_state *ws = window_state( hwnd );

    if (ws || !(ws = calloc( 1, sizeof(*ws) ))) return ws;
    ws->hwnd = hwnd;
    list_add_head( &window_states, &ws->link );
    apply_attributes( ws );
    return ws;
}

static void free_window_state( struct window_state *ws )
{
    gpu_image_free( &ws->snapshot );
    gpu_image_free( &ws->scratch );
    list_remove( &ws->link );
    free( ws );
}

static bool has_caption( const struct dwm_window *w )
{
    return (w->style & WS_CAPTION) == WS_CAPTION;
}

static bool monitor_rect( int x, int y, RECT *rect )
{
    if (x < 0 || y < 0 || x >= screen_width || y >= screen_height) return false;
    set_rect( rect, 0, 0, screen_width, screen_height );
    return true;
}

/* a game or a video full screen, or the desktop itself */
static bool covers_monitor( const struct dwm_window *w )
{
    RECT rect;

    return monitor_rect( w->left, w->top, &rect ) && w->left <= rect.left && w->top <= rect.top &&
           w->right >= rect.right && w->bottom >= rect.bottom;
}

/* nine tenths of the monitor or more, both ways */
static bool nearly_covers_monitor( const struct dwm_window *w )
{
    RECT rect;

    if (!monitor_rect( (w->left + w->right) / 2, (w->top + w->bottom) / 2, &rect )) return false;
    return (w->right - w->left) * 10 >= (rect.right - rect.left) * 9 &&
           (w->bottom - w->top) * 10 >= (rect.bottom - rect.top) * 9;
}

static bool is_cloaked( const struct window_state *ws )
{
    return ws && ws->has_attr && ws->attr.cloaked;
}

static bool is_wallpaper_window( const struct window_state *ws )
{
    return ws && ws->has_attr && ws->attr.wallpaper == 1;
}

static bool live_wallpaper_present(void)
{
    for (uint32_t i = 0; i < window_count; i++)
    {
        const struct dwm_window *w = &windows[i];
        struct window_state *ws = window_state( w->hwnd );
        struct surface *s;

        if (!(w->style & WS_VISIBLE) || (w->style & WS_MINIMIZE) || is_cloaked( ws )) continue;
        if (!is_wallpaper_window( ws )) continue;
        if ((s = find_surface( w->hwnd )) && s->pixels) return true;
    }
    return false;
}

static bool window_shown( const struct dwm_window *w, const struct window_state *ws )
{
    return (w->style & WS_VISIBLE) && !(w->style & WS_MINIMIZE) && !(w->style & WS_CHILD) && !is_cloaked( ws );
}

/* the rectangles of the window list are in the pixels of the monitor; what
 * a program gives in its own coordinates (thumbnails, its taskbar button)
 * grows by its scale, and what DWM draws of its own by the monitor's */
static float window_scale( const struct dwm_window *w )
{
    return w && w->dpi && w->raw_dpi ? (float)w->raw_dpi / w->dpi : 1.0f;
}

static float monitor_scale( const struct dwm_window *w )
{
    return w && w->raw_dpi ? w->raw_dpi / 96.0f : 1.0f;
}

/* Windows 11 rounds a window with a frame unless it is maximized or full
 * screen, or the program said not to (DWMWA_WINDOW_CORNER_PREFERENCE) */
static float corner_radius( const struct dwm_window *w, const struct window_state *ws )
{
    UINT32 corner = ws && ws->has_attr ? ws->attr.corner : 0;
    float radius = (shadow_style ? CORNER_RADIUS_11 : CORNER_RADIUS) * monitor_scale( w );

    if (w->style & (WS_CHILD | WS_MAXIMIZE | WS_MINIMIZE)) return 0;
    if (is_wallpaper_window( ws )) return 0;
    if (corner == 1 /* DWMWCP_DONOTROUND */ || covers_monitor( w )) return 0;
    if (corner & 0x100) return (corner & 0xff) * monitor_scale( w );  /* ARCTIC_CORNER_RADIUS */
    if (corner == 3 /* DWMWCP_ROUNDSMALL */) return radius / 2;
    if (corner == 2 /* DWMWCP_ROUND */) return radius;
    if (shadow_style && w->class_atom == 0x8000) return radius;   /* the menus of programs */
    return has_caption( w ) || (w->style & WS_THICKFRAME) ? radius : 0;
}

/* Windows 11 puts a soft shadow under windows with a frame and under menus,
 * and outlines them with a thin line */
static bool window_decorated( const struct dwm_window *w, float radius )
{
    if (w->style & (WS_CHILD | WS_MAXIMIZE | WS_MINIMIZE)) return false;
    return radius > 0 || w->class_atom == 0x8000;
}

/* what an accent (ARCTIC_ACCENT_*) of a colour 0xAABBGGRR puts behind: tint is ARGB */
static bool accent_backdrop( uint32_t accent, uint32_t c, bool *blur, uint32_t *tint )
{
    c = (c & 0xff00ff00) | ((c >> 16) & 0xff) | ((c & 0xff) << 16);
    switch (accent)
    {
    case ARCTIC_ACCENT_WIN11_ACRYLIC_BASE:
    case ARCTIC_ACCENT_WIN11_ACRYLIC_DEFAULT:
    case ARCTIC_ACCENT_ENABLE_ACRYLICBLURBEHIND:
    case ARCTIC_ACCENT_ENABLE_BLURBEHIND:
        *blur = true;
        *tint = c;
        return true;
    case ARCTIC_ACCENT_ENABLE_TRANSPARENTGRADIENT:
        *blur = false;
        *tint = c;
        return true;
    case ARCTIC_ACCENT_ENABLE_GRADIENT:
        *blur = false;
        *tint = c | 0xff000000;
        return true;
    }
    return false;
}

/* an accent that is acrylic, and its luminosity opacity: Windows 11's
 * materials have theirs (WinUI: AcrylicInAppFillColorBase 0.96 dark, 0.9
 * light; ...Default 0.96, 0.85), the acrylic of SetWindowCompositionAttribute
 * none, so the tint gives it (0) */
static bool accent_acrylic( uint32_t accent, uint32_t c, float *luminosity )
{
    bool light = (c & 0xff) * 299 + ((c >> 8) & 0xff) * 587 + ((c >> 16) & 0xff) * 114 >= 128000;  /* 0xAABBGGRR */

    *luminosity = 0;
    switch (accent)
    {
    case ARCTIC_ACCENT_WIN11_ACRYLIC_BASE:    *luminosity = light ? 0.90f : 0.96f; return true;
    case ARCTIC_ACCENT_WIN11_ACRYLIC_DEFAULT: *luminosity = light ? 0.85f : 0.96f; return true;
    case ARCTIC_ACCENT_ENABLE_ACRYLICBLURBEHIND: return true;
    }
    return false;
}

/* The backdrop a window asked for: SetWindowCompositionAttribute's accent
 * (the taskbar's acrylic) or DwmEnableBlurBehindWindow; or, with none, the
 * one of its title bar alone (DWMWA_ARCTIC_CAPTION, from uxtheme) */
static void window_effects( struct window_draw *draw, const struct window_state *ws )
{
    draw->backdrop = draw->blur = draw->grain = false;
    draw->luminosity = 0;
    draw->caption = 0;
    draw->strength = 0;
    draw->content_alpha = 1.0f;
    draw->backdrop_fade = ws && ws->has_attr ? ws->attr.backdrop_fade / 255.0f : 0.0f;
    draw->edge = ws && ws->has_attr ? ws->attr.edge : 0;
    draw->wallpaper = ws && ws->has_attr ? ws->attr.wallpaper : 0;
    if (draw->wallpaper == 1) return;
    if (shadow_style && draw->w && draw->w->class_atom == 0x8000)
    {
        /* the menus of programs with Windows 11's style: their colour is the
         * key, and a near black (or near white) blur shows through it */
        draw->backdrop = draw->blur = true;
        draw->tint = menu_light ? 0xb8f2f2f2 : 0xb8121212;
        draw->strength = 85;
        return;
    }
    if (!ws || !ws->has_attr) return;
    draw->strength = ws->attr.blur;
    draw->grain = accent_acrylic( ws->attr.accent, ws->attr.accent_color, &draw->luminosity );
    if ((draw->backdrop = accent_backdrop( ws->attr.accent, ws->attr.accent_color, &draw->blur, &draw->tint ))) return;
    if (ws->attr.blur_behind)
    {
        draw->backdrop = draw->blur = true;
        draw->tint = 0;
        return;
    }
    if (!ws->attr.caption.height ||
        !accent_backdrop( ws->attr.caption.accent, ws->attr.caption.color, &draw->blur, &draw->tint ))
        return;
    draw->backdrop = true;
    draw->caption = ws->attr.caption.height;
    draw->strength = ws->attr.caption.blur;
    draw->grain = accent_acrylic( ws->attr.caption.accent, ws->attr.caption.color, &draw->luminosity );
}

static enum layer_mode layer_mode( const struct surface *s, const struct window_draw *draw )
{
    if (draw && draw->wallpaper == 2 && live_wallpaper_present()) return LAYER_WALLPAPER_KEY;
    if (s->alpha) return LAYER_PREMULTIPLIED;
    if (!draw || !draw->backdrop) return LAYER_OPAQUE;
    if (draw->caption) return draw->ws->attr.caption.light ? LAYER_KEYED_LIGHT : LAYER_KEYED;
    if (draw->w && draw->w->class_atom == 0x8000) return menu_light ? LAYER_KEYED_LIGHT : LAYER_KEYED;
    return draw->ws && draw->ws->has_attr && draw->ws->attr.light ? LAYER_KEYED_LIGHT : LAYER_KEYED;
}

enum transition
{
    TRANSITION_NONE,
    TRANSITION_WINDOW,                       /* zoom and fade */
    TRANSITION_POPUP,                        /* fade, a little slide down */
    TRANSITION_SLIDE,                        /* up from below */
    TRANSITION_FADE,
    TRANSITION_START10,                      /* far up from below, quick to slow */
    TRANSITION_START11,                      /* up from below, slowing into place */
    TRANSITION_FROM_LEFT,                    /* in from the left, slowing into place */
    TRANSITION_FROM_RIGHT,                   /* in from the right, slowing into place */
};

static enum transition window_transition( const struct dwm_window *w, const struct window_state *ws )
{
    if ((w->style & WS_CHILD) || w->band) return TRANSITION_NONE;
    if (is_wallpaper_window( ws )) return TRANSITION_NONE;
    if (ws->has_attr)
    {
        if (ws->attr.transitions_off) return TRANSITION_NONE;
        switch (ws->attr.transition)
        {
        case ARCTIC_TRANSITION_NONE: return TRANSITION_NONE;
        case ARCTIC_TRANSITION_FADE: return TRANSITION_FADE;
        case ARCTIC_TRANSITION_SLIDE_UP: return TRANSITION_SLIDE;
        case ARCTIC_TRANSITION_START10: return TRANSITION_START10;
        case ARCTIC_TRANSITION_START11: return TRANSITION_START11;
        case ARCTIC_TRANSITION_FROM_LEFT: return TRANSITION_FROM_LEFT;
        case ARCTIC_TRANSITION_FROM_RIGHT: return TRANSITION_FROM_RIGHT;
        }
    }
    /* layered windows (the toasts) animate themselves */
    if ((w->ex_style & WS_EX_LAYERED) || covers_monitor( w )) return TRANSITION_NONE;
    /* also one that draws its own caption (File Explorer's tabs): a frame to size it and a maximize box */
    if (has_caption( w ) || (w->style & (WS_THICKFRAME | WS_MAXIMIZEBOX)) == (WS_THICKFRAME | WS_MAXIMIZEBOX) ||
        (ws->has_attr && ws->attr.caption.height))
        return TRANSITION_WINDOW;
    /* menus and flyouts, not the desktop in the work area */
    if ((w->style & WS_POPUP) && !nearly_covers_monitor( w )) return TRANSITION_POPUP;
    return TRANSITION_NONE;
}

static struct frect frect_from( int left, int top, int right, int bottom )
{
    struct frect r = { left, top, right, bottom };
    return r;
}

static struct frect window_frect( const struct dwm_window *w )
{
    return frect_from( w->left, w->top, w->right, w->bottom );
}

static struct frect zoomed( struct frect r, float scale )
{
    float cx = (r.left + r.right) / 2, cy = (r.top + r.bottom) / 2;
    struct frect z = { cx + (r.left - cx) * scale, cy + (r.top - cy) * scale,
                       cx + (r.right - cx) * scale, cy + (r.bottom - cy) * scale };
    return z;
}

static struct frect moved( struct frect r, float dx, float dy )
{
    struct frect m = { r.left + dx, r.top + dy, r.right + dx, r.bottom + dy };
    return m;
}

/* where a minimized window goes: its taskbar button, which the taskbar
 * names (DWMWA_ARCTIC_MINIMIZE_RECT), else the middle of the bottom edge */
/* the taskbar: the window in the band over program windows */
static const struct dwm_window *taskbar_window(void)
{
    for (uint32_t i = 0; i < window_count; i++) if (windows[i].band) return &windows[i];
    return NULL;
}

static struct frect minimize_target( const struct window_state *ws, const struct dwm_window *w )
{
    float s = monitor_scale( w );
    RECT rect;

    if (ws->has_attr && ws->attr.minimize_right > ws->attr.minimize_left &&
        ws->attr.minimize_bottom > ws->attr.minimize_top)
    {
        /* the button's rectangle is in the taskbar's coordinates */
        float ts = window_scale( taskbar_window() );
        return frect_from( ws->attr.minimize_left * ts, ws->attr.minimize_top * ts, ws->attr.minimize_right * ts,
                           ws->attr.minimize_bottom * ts );
    }
    if (!monitor_rect( (w->left + w->right) / 2, (w->top + w->bottom) / 2, &rect ) &&
        !monitor_rect( 0, 0, &rect ))
        set_rect(&rect, 0, 0, 1024, 768 );
    return frect_from( (rect.left + rect.right) / 2 - 24 * s, rect.bottom - 40 * s,
                       (rect.left + rect.right) / 2 + 24 * s, rect.bottom );
}

static void animate( struct window_state *ws, enum animation anim, struct frect from, struct frect to,
                     float alpha_from, float alpha_to, uint32_t ms, bool ghost )
{
    if (!gpu_active()) return;  /* the CPU would not keep up */
    TRACE( "%08x: animation %d for %u ms%s\n", ws->hwnd, anim, ms, ghost ? ", from its last frame" : "" );
    ws->anim = anim;
    ws->anim_from = from;
    ws->anim_to = to;
    ws->alpha_from = alpha_from;
    ws->alpha_to = alpha_to;
    ws->anim_duration = ms * 1000;
    ws->ghost = ghost;
    ws->anim_created = now_us();
    /* a window coming in waits for its first frame; one going out starts now */
    ws->anim_start = ghost ? ws->anim_created : 0;
    animating = true;
}

static void animate_in( struct window_state *ws, const struct dwm_window *w )
{
    struct frect r = window_frect( w );

    switch (window_transition( w, ws ))
    {
    case TRANSITION_NONE: break;
    case TRANSITION_WINDOW: animate( ws, ANIM_OPEN, zoomed( r, 0.94f ), r, 0, 1, 250, false ); break;
    case TRANSITION_POPUP: animate( ws, ANIM_POPUP_IN, moved( r, 0, -8 * monitor_scale( w ) ), r, 0, 1, 167, false ); break;
    case TRANSITION_SLIDE: animate( ws, ANIM_SLIDE_IN, moved( r, 0, 48 * monitor_scale( w ) ), r, 0, 1, 250, false ); break;
    case TRANSITION_FADE: animate( ws, ANIM_FADE_IN, r, r, 0, 1, 150, false ); break;
    case TRANSITION_START11:
        animate( ws, ANIM_START11_IN, moved( r, 0, 100 * monitor_scale( w ) ), r, 0, 1, 300, false );
        break;
    case TRANSITION_FROM_LEFT:
        animate( ws, ANIM_START11_IN, moved( r, -120 * monitor_scale( w ), 0 ), r, 0, 1, 300, false );
        break;
    case TRANSITION_FROM_RIGHT:
        animate( ws, ANIM_START11_IN, moved( r, 120 * monitor_scale( w ), 0 ), r, 0, 1, 300, false );
        break;
    case TRANSITION_START10:
        animate( ws, ANIM_START10_IN, moved( r, 0, 120 * monitor_scale( w ) ), r, 0, 1, 360, false );
        break;
    }
}

static void snapshot_last( struct window_state *ws, const struct dwm_window *w );

/* a window that went is drawn from what it showed last, if that was kept */
static void animate_out( struct window_state *ws, const struct dwm_window *w )
{
    struct frect r = window_frect( w );
    enum transition transition = window_transition( w, ws );

    if (transition == TRANSITION_NONE) return;
    if (!ws->snapshot_valid || !rect_equal(&ws->snapshot_rect, &(RECT){ w->left, w->top, w->right, w->bottom } ))
        snapshot_last( ws, w );
    if (!ws->snapshot_valid)
    {
        TRACE( "%08x went without a last frame\n", ws->hwnd );
        return;
    }
    r = frect_from( ws->snapshot_rect.left, ws->snapshot_rect.top, ws->snapshot_rect.right, ws->snapshot_rect.bottom );
    switch (transition)
    {
    case TRANSITION_NONE: break;
    case TRANSITION_WINDOW: animate( ws, ANIM_CLOSE, r, zoomed( r, 0.94f ), 1, 0, 167, true ); break;
    case TRANSITION_POPUP: animate( ws, ANIM_POPUP_OUT, r, r, 1, 0, 100, true ); break;
    case TRANSITION_SLIDE: animate( ws, ANIM_SLIDE_OUT, r, moved( r, 0, 48 ), 1, 0, 167, true ); break;
    case TRANSITION_FADE: animate( ws, ANIM_FADE_OUT, r, r, 1, 0, 100, true ); break;
    case TRANSITION_START10: animate( ws, ANIM_START10_OUT, r, moved( r, 0, 40 ), 1, 0, 120, true ); break;
    case TRANSITION_START11: animate( ws, ANIM_START11_OUT, r, moved( r, 0, 60 ), 1, 0, 150, true ); break;
    case TRANSITION_FROM_LEFT: animate( ws, ANIM_START11_OUT, r, moved( r, -80, 0 ), 1, 0, 150, true ); break;
    case TRANSITION_FROM_RIGHT: animate( ws, ANIM_START11_OUT, r, moved( r, 80, 0 ), 1, 0, 150, true ); break;
    }
}

/* What changed between two lists of windows: a window that shows, hides,
 * is minimized, restored, maximized or goes away starts its animation. */
static void update_window_states(void)
{
    static uint32_t serial;
    struct window_state *ws, *next;

    serial++;
    for (uint32_t i = 0; i < window_count; i++)
    {
        const struct dwm_window *w = &windows[i];
        bool shown;

        if (w->style & WS_CHILD) continue;
        if (!(ws = get_window_state( w->hwnd ))) continue;
        ws->list_serial = serial;
        shown = window_shown( w, ws );

        if (!ws->listed)
        {
            if (windows_known && shown) animate_in( ws, w );
        }
        else if (!ws->shown && shown)
        {
            if ((ws->last.style & (WS_MINIMIZE | WS_VISIBLE)) == (WS_MINIMIZE | WS_VISIBLE) &&
                window_transition( w, ws ) == TRANSITION_WINDOW)
            {
                struct frect r = window_frect( w );
                animate( ws, ANIM_RESTORE, minimize_target( ws, w ), r, 0, 1, 250, false );
            }
            else animate_in( ws, w );
        }
        else if (ws->shown && !shown)
        {
            if ((w->style & (WS_MINIMIZE | WS_VISIBLE)) == (WS_MINIMIZE | WS_VISIBLE) &&
                window_transition( &ws->last, ws ) == TRANSITION_WINDOW)
            {
                if (!ws->snapshot_valid || !rect_equal(&ws->snapshot_rect, &(RECT){ ws->last.left, ws->last.top,
                                                                                  ws->last.right, ws->last.bottom } ))
                    snapshot_last( ws, &ws->last );
                if (ws->snapshot_valid)
                {
                    struct frect r = frect_from( ws->snapshot_rect.left, ws->snapshot_rect.top,
                                                 ws->snapshot_rect.right, ws->snapshot_rect.bottom );
                    animate( ws, ANIM_MINIMIZE, r, minimize_target( ws, &ws->last ), 1, 0, 250, true );
                }
            }
            else animate_out( ws, &ws->last );
        }
        else if (ws->shown && shown && window_transition( w, ws ) == TRANSITION_WINDOW)
        {
            /* Maximized or restored: WS_MAXIMIZE and the new rectangle may
             * come in two lists, the style first */
            bool moved = ws->last.left != w->left || ws->last.top != w->top ||
                         ws->last.right != w->right || ws->last.bottom != w->bottom;
            uint64_t now = now_us();

            /* A maximized window restored from its button: Wine clears
             * WS_MINIMIZE and sets WS_MAXIMIZE in two steps, and the morph
             * that followed cut its restore short - it grew from the button
             * like no other window (2026-11-18). The restore follows the
             * window to its rectangle by itself, from the frame kept. */
            if (ws->anim == ANIM_RESTORE) ws->maximize_time = 0;
            else if ((ws->last.style ^ w->style) & WS_MAXIMIZE)
            {
                ws->maximize_time = now;
                ws->maximize_from = window_frect( &ws->last );
                /* what it shows before it redraws at the new size is stretched meanwhile */
                if (!ws->snapshot_valid || !rect_equal( &ws->snapshot_rect, &(RECT){ ws->last.left, ws->last.top,
                                                                                   ws->last.right, ws->last.bottom } ))
                    snapshot_last( ws, &ws->last );
            }
            if (moved && ws->maximize_time && now - ws->maximize_time < 300000)
            {
                animate( ws, ANIM_MORPH, ws->maximize_from, window_frect( w ), 1, 1, 200, false );
                ws->anim_start = now;
                ws->maximize_time = 0;
            }
        }
        ws->last = *w;
        ws->shown = shown;
        ws->listed = true;
    }

    /* windows that are gone */
    LIST_FOR_EACH_ENTRY_SAFE( ws, next, &window_states, struct window_state, link )
    {
        if (ws->list_serial == serial || !ws->listed) continue;
        if (ws->shown) animate_out( ws, &ws->last );
        ws->listed = ws->shown = false;
        if (!ws->anim) free_window_state( ws );
    }
    windows_known = true;
}

/* animations that ended; true while some still run */
bool scene_animate( uint64_t now )
{
    struct window_state *ws, *next;
    bool running = false;

    LIST_FOR_EACH_ENTRY_SAFE( ws, next, &window_states, struct window_state, link )
    {
        if (!ws->anim) continue;
        if (!ws->anim_start)
        {
            /* a window that never drew its first frame is not waited for */
            if (now - ws->anim_created < 400000)
            {
                running = true;
                continue;
            }
            TRACE( "%08x never drew a frame to animate\n", ws->hwnd );
            ws->anim = ANIM_NONE;
        }
        else if (now - ws->anim_start >= ws->anim_duration) ws->anim = ANIM_NONE;
        else running = true;

        if (ws->anim) continue;
        ws->ghost = false;
        if (!ws->listed) free_window_state( ws );
    }

    if (snap_start)
    {
        uint64_t length = (snap_leaving ? SNAP_FADE_MS : SNAP_GROW_MS) * 1000;

        if (now - snap_start < length) running = true;
        else if (snap_leaving) snap_start = snap_hwnd = 0;
    }
    return running;
}

/* the window's surface with something on it */
static struct surface *window_content( uint32_t hwnd )
{
    struct surface *s = find_surface( hwnd );
    return s && s->pixels ? s : NULL;
}

/* ... made for the window's current size (see struct surface) */
static bool fits( int surface, int window )
{
    return surface >= window && surface - 128 < window;
}

static bool window_has_content( const struct dwm_window *w, bool full_size )
{
    struct surface *s = window_content( w->hwnd );

    if (!s) return false;
    return !full_size || (fits( s->width, w->right - w->left ) && fits( s->height, w->bottom - w->top ));
}

/* What the window shows, kept for its animations and the thumbnails of it
 * minimized, at the size its frame has if that is smaller: the window server's
 * rectangle changes before the program draws at the new size. */
static bool take_snapshot( struct window_state *ws, const struct dwm_window *w )
{
    struct surface *s = window_content( w->hwnd );
    struct dwm_window at = *w;

    if (!s) return false;
    at.right = min( at.right, at.left + s->width );
    at.bottom = min( at.bottom, at.top + s->height );
    if (at.right <= at.left || at.bottom <= at.top) return false;
    return gpu_snapshot( ws, &at );
}

/* the window went away or was minimized: its frame now is what it showed,
 * if that frame is of the size it had; else the last one kept stays */
static void snapshot_last( struct window_state *ws, const struct dwm_window *w )
{
    if (window_has_content( w, true ) || !ws->snapshot_valid) take_snapshot( ws, w );
}

static float lerp( float a, float b, float t )
{
    return a + (b - a) * t;
}

/* what maps one rectangle onto another */
static struct xform xform_between( struct frect base, struct frect shown )
{
    float bw = max( base.right - base.left, 1.0f ), bh = max( base.bottom - base.top, 1.0f );
    struct xform x;

    x.sx = (shown.right - shown.left) / bw;
    x.sy = (shown.bottom - shown.top) / bh;
    x.tx = shown.left - base.left * x.sx;
    x.ty = shown.top - base.top * x.sy;
    return x;
}

static void set_draw_geometry( struct window_draw *draw, struct frect base, struct frect shown )
{
    draw->shown = shown;
    draw->xform = xform_between( base, shown );
    draw->clip.rect = shown;
}

/* the window stands on a monitor, not where Wine parks minimized ones */
static bool on_screen( const struct dwm_window *w )
{
    RECT rect;
    return monitor_rect( (w->left + w->right) / 2, (w->top + w->bottom) / 2, &rect );
}

/* the snap preview now: it grows from the pointer, and fades once the drag
 * leaves the edge or ends */
static bool snap_frame( uint64_t now, struct frect *rect, float *alpha )
{
    float t, e;

    if (!snap_start) return false;
    t = min( 1.0f, (float)(now - snap_start) / ((snap_leaving ? SNAP_FADE_MS : SNAP_GROW_MS) * 1000) );
    if (snap_leaving)
    {
        *rect = snap_to;
        *alpha = 1 - accelerate( t );
        return t < 1;
    }
    e = decelerate( t );
    rect->left = lerp( snap_from.left, snap_to.left, e );
    rect->top = lerp( snap_from.top, snap_to.top, e );
    rect->right = lerp( snap_from.right, snap_to.right, e );
    rect->bottom = lerp( snap_from.bottom, snap_to.bottom, e );
    *alpha = min( 1.0f, t * 3 );
    return true;
}

static void update_snap( const struct dwm_set_windows_params *params )
{
    uint64_t now = now_us();
    struct frect current;
    float alpha;

    if (!gpu_active()) return;
    if (params->snap_window)
    {
        struct frect to = frect_from( params->snap_left, params->snap_top, params->snap_right, params->snap_bottom );

        if (snap_start && !snap_leaving && snap_hwnd == params->snap_window && !memcmp( &to, &snap_to, sizeof(to) ))
            return;
        /* from where it stands, or from the pointer */
        if (snap_start && !snap_leaving && snap_frame( now, &current, &alpha )) snap_from = current;
        else snap_from = frect_from( cursor_x - 8, cursor_y - 8, cursor_x + 8, cursor_y + 8 );
        snap_to = to;
        snap_hwnd = params->snap_window;
        snap_leaving = false;
        snap_start = now;
        animating = true;
    }
    else if (snap_start && !snap_leaving)
    {
        snap_leaving = true;
        snap_start = now;
        animating = true;
    }
}

/* the snap preview, drawn just under the window being dragged */
static bool preview_draw( struct window_draw *draw, uint64_t now )
{
    struct frect rect;
    float alpha;

    if (!snap_frame( now, &rect, &alpha )) return false;
    memset( draw, 0, sizeof(*draw) );
    draw->preview = true;
    draw->opacity = alpha;
    draw->backdrop = draw->blur = true;
    draw->tint = 0x40ffffff;  /* the light acrylic of Windows */
    draw->clip.radius = CORNER_RADIUS;
    set_draw_geometry( draw, rect, rect );
    return true;
}

/* how far an animation got: the window rectangle and opacity it has now */
static bool animation_frame( struct window_state *ws, uint64_t now, struct frect *rect, float *alpha )
{
    float t, e;

    if (!ws->anim || !ws->anim_start) return false;
    t = min( 1.0f, (float)(now - ws->anim_start) / ws->anim_duration );
    switch (ws->anim)
    {
    case ANIM_CLOSE:
    case ANIM_POPUP_OUT:
    case ANIM_SLIDE_OUT:
    case ANIM_FADE_OUT:
        e = accelerate( t );
        break;
    case ANIM_START10_IN:
        /* Windows 10's Start menu: most of the way at once, then a long settle */
        e = 1 - (1 - t) * (1 - t) * (1 - t) * (1 - t) * (1 - t);
        break;
    case ANIM_START10_OUT:
    case ANIM_START11_OUT:
        e = t * t;
        break;
    case ANIM_START11_IN:
        e = 1 - (1 - t) * (1 - t) * (1 - t) * (1 - t);
        break;
    default:
        e = decelerate( t );
        break;
    }
    rect->left = lerp( ws->anim_from.left, ws->anim_to.left, e );
    rect->top = lerp( ws->anim_from.top, ws->anim_to.top, e );
    rect->right = lerp( ws->anim_from.right, ws->anim_to.right, e );
    rect->bottom = lerp( ws->anim_from.bottom, ws->anim_to.bottom, e );
    /* a minimized window fades out as it reaches its button */
    if (ws->anim == ANIM_MINIMIZE) *alpha = 1 - t * t;
    else if (ws->anim == ANIM_RESTORE) *alpha = min( 1.0f, t * 3 );
    else if (ws->anim == ANIM_START10_IN) *alpha = min( 1.0f, t * 2.5f );
    else if (ws->anim == ANIM_START11_IN) *alpha = min( 1.0f, t * 4 );
    else *alpha = lerp( ws->alpha_from, ws->alpha_to, e );
    TRACE( "%08x at %.2f: %.0f,%.0f-%.0f,%.0f opacity %.2f\n", ws->hwnd, t, rect->left, rect->top, rect->right,
           rect->bottom, *alpha );
    return true;
}

static bool fill_draw( struct window_draw *draw, const struct dwm_window *w, struct window_state *ws, uint64_t now )
{
    struct frect base = window_frect( w ), shown = base;
    float alpha = 1;

    memset( draw, 0, sizeof(*draw) );
    draw->w = w;
    draw->ws = ws;
    draw->opacity = 1;
    draw->mode = layer_mode;
    draw->clip.radius = corner_radius( w, ws );
    draw->decorated = window_decorated( w, draw->clip.radius );
    window_effects( draw, ws );

    if (ws && ws->anim && !ws->ghost)
    {
        bool resized = ws->anim == ANIM_RESTORE || ws->anim == ANIM_MORPH;

        /* it grows into the window's rectangle as the window has it now */
        if (resized) ws->anim_to = base;
        if (!ws->anim_start)
        {
            /* it shows once it has drawn itself, where it stands */
            if (!window_has_content( w, false ) || !on_screen( w )) return false;
            ws->anim_start = now;
            /* A window that moved since it was shown (the Start menu is shown
             * off the screen to draw itself first) comes in to where it is
             * now, along the same way */
            if (!resized && (ws->anim_to.left != base.left || ws->anim_to.top != base.top))
            {
                float dx = base.left - ws->anim_to.left, dy = base.top - ws->anim_to.top;

                ws->anim_from = moved( ws->anim_from, dx, dy );
                ws->anim_to = moved( ws->anim_to, dx, dy );
            }
        }
        if (animation_frame( ws, now, &shown, &alpha ))
        {
            draw->opacity = alpha;
            /* As Windows does: what the window showed before is stretched from
             * one rectangle to the other, and the window as it is now fades
             * in over it at the end, once it has drawn itself at its size.
             * A window that redraws slowly (Explorer) does not stutter. */
            if (resized && ws->snapshot_valid)
            {
                float t = min( 1.0f, (float)(now - ws->anim_start) / ws->anim_duration );
                struct frect live = base;

                draw->from_snapshot = true;
                base = frect_from( ws->snapshot_rect.left, ws->snapshot_rect.top, ws->snapshot_rect.right,
                                   ws->snapshot_rect.bottom );
                if (window_has_content( w, true ))
                {
                    draw->live_opacity = t > 0.5f ? (t - 0.5f) * 2 : 0;
                    draw->live_xform = xform_between( live, shown );
                }
            }
        }
    }
    set_draw_geometry( draw, base, shown );
    return true;
}

uint32_t scene_windows( struct window_draw *draws, uint32_t max )
{
    uint64_t now = frame_clock ? frame_clock : now_us();
    struct window_state *ws;
    uint32_t count = 0;
    bool previewed = false;

    /* Win32 windows, bottom to top, where wineserver has them; live wallpaper
     * windows always go first underneath the desktop shell */
    for (int pass = 0; pass < 2; pass++)
    {
        for (uint32_t i = window_count; i-- && count < max;)
        {
            const struct dwm_window *w = &windows[i];

            if (!previewed && pass == 1 && snap_start && w->hwnd == snap_hwnd && count < max - 1)
            {
                previewed = true;
                if (preview_draw( &draws[count], now )) count++;
            }
            ws = window_state( w->hwnd );
            if (is_wallpaper_window( ws ) != (pass == 0)) continue;
            if (!(w->style & WS_VISIBLE) || (w->style & WS_MINIMIZE) || is_cloaked( ws )) continue;
            if (ws && ws->ghost) continue;
            if (fill_draw( &draws[count], w, ws, now )) count++;
        }
    }

    if (!previewed && snap_start && count < max && preview_draw( &draws[count], now )) count++;

    /* windows that went, over the rest while they go */
    LIST_FOR_EACH_ENTRY( ws, &window_states, struct window_state, link )
    {
        struct window_draw *draw;
        struct frect shown;
        float alpha;

        if (count >= max) break;
        if (!ws->ghost || !ws->snapshot_valid || !animation_frame( ws, now, &shown, &alpha )) continue;
        draw = &draws[count++];
        memset( draw, 0, sizeof(*draw) );
        draw->w = &ws->last;
        draw->ws = ws;
        draw->mode = layer_mode;
        draw->opacity = alpha;
        draw->from_snapshot = true;
        draw->clip.radius = corner_radius( &ws->last, ws );
        draw->decorated = window_decorated( &ws->last, draw->clip.radius );
        window_effects( draw, ws );
        set_draw_geometry( draw, frect_from( ws->snapshot_rect.left, ws->snapshot_rect.top,
                                             ws->snapshot_rect.right, ws->snapshot_rect.bottom ), shown );
    }
    return count;
}

/* a window as it is, still: for its snapshot */
void scene_static_draw( struct window_draw *draw, const struct dwm_window *w, struct window_state *ws )
{
    struct frect r = window_frect( w );

    memset( draw, 0, sizeof(*draw) );
    draw->w = w;
    draw->ws = ws;
    draw->opacity = 1;
    draw->mode = layer_mode;
    draw->clip.radius = corner_radius( w, ws );
    draw->decorated = window_decorated( w, draw->clip.radius );
    window_effects( draw, ws );
    set_draw_geometry( draw, r, r );
}

static const struct dwm_window *listed_window( uint32_t hwnd )
{
    for (uint32_t i = 0; i < window_count; i++) if (windows[i].hwnd == hwnd) return &windows[i];
    return NULL;
}

/* DwmRegisterThumbnail: live pictures of other windows drawn in this one */
uint32_t scene_thumbnails( const struct window_draw *draw, struct thumbnail_draw *thumbs, uint32_t max )
{
    uint32_t count = 0;

    if (draw->from_snapshot) return 0;
    for (uint32_t i = 0; i < attribute_count && count < max; i++)
    {
        const struct arctic_dwm_entry *entry = &attributes[i];
        const struct arctic_dwm_thumbnail *thumb = &entry->u.thumbnail;
        const struct dwm_window *source;
        struct thumbnail_draw *t = &thumbs[count];
        struct frect dest;
        int width, height;

        if (entry->type != ARCTIC_DWM_THUMBNAIL || entry->hwnd != draw->w->hwnd) continue;
        if (!thumb->visible || !thumb->opacity) continue;
        if (thumb->dest_right <= thumb->dest_left || thumb->dest_bottom <= thumb->dest_top) continue;
        if (!(source = listed_window( thumb->source ))) continue;

        memset( t, 0, sizeof(*t) );
        t->source = source;
        t->source_state = window_state( source->hwnd );
        width = source->right - source->left;
        height = source->bottom - source->top;
        if (!window_shown( source, t->source_state ))
        {
            /* minimized or hidden: what it showed last */
            if (!t->source_state || !t->source_state->snapshot_valid) continue;
            t->from_snapshot = true;
            width = t->source_state->snapshot_rect.right - t->source_state->snapshot_rect.left;
            height = t->source_state->snapshot_rect.bottom - t->source_state->snapshot_rect.top;
        }
        if (thumb->source_right > thumb->source_left && thumb->source_bottom > thumb->source_top)
        {
            float ss = window_scale( source );
            set_rect(&t->source_rect, thumb->source_left * ss, thumb->source_top * ss, thumb->source_right * ss,
                     thumb->source_bottom * ss );
        }
        else if (thumb->client_only && !t->from_snapshot)
            set_rect(&t->source_rect, source->client_left - source->left, source->client_top - source->top,
                     source->client_right - source->left, source->client_bottom - source->top );
        else
            set_rect(&t->source_rect, 0, 0, width, height );

        /* the destination is in the client coordinates of the window it is drawn in */
        dest.left = draw->w->client_left + thumb->dest_left * window_scale( draw->w );
        dest.top = draw->w->client_top + thumb->dest_top * window_scale( draw->w );
        dest.right = draw->w->client_left + thumb->dest_right * window_scale( draw->w );
        dest.bottom = draw->w->client_top + thumb->dest_bottom * window_scale( draw->w );
        t->dest.left = dest.left * draw->xform.sx + draw->xform.tx;
        t->dest.top = dest.top * draw->xform.sy + draw->xform.ty;
        t->dest.right = dest.right * draw->xform.sx + draw->xform.tx;
        t->dest.bottom = dest.bottom * draw->xform.sy + draw->xform.ty;
        t->opacity = thumb->opacity / 255.0f * draw->opacity;
        {
            struct window_state *host = window_state( draw->w->hwnd );

            t->radius = host && host->has_attr && (host->attr.corner & 0x100) ? 4 * window_scale( draw->w ) : 0;
        }
        count++;
    }
    return count;
}

/**********************************************************************
 *          What changed
 */

void scene_set_windows( const struct dwm_set_windows_params *params )
{
    update_window_states();
    update_snap( params );
}

void scene_set_attributes(void)
{
    struct window_state *ws;

    LIST_FOR_EACH_ENTRY( ws, &window_states, struct window_state, link ) apply_attributes( ws );
    /* a window cloaked or uncloaked comes or goes as if hidden or shown */
    if (windows_known) update_window_states();
}

/* Before a window takes a frame of another size, or none: what it showed is
 * kept, for when it turns out that it was closed or minimized (the window
 * server's list may say so only a moment later). */
void scene_keep_last_frame( const struct surface *s, int width, int height )
{
    struct window_state *ws;

    if (!s->pixels || !gpu_active()) return;
    if (!(ws = window_state( s->hwnd )) || !ws->shown) return;
    /* a restore or a maximize draws from the snapshot it started with */
    if (ws->anim == ANIM_RESTORE || ws->anim == ANIM_MORPH) return;
    if (width == s->width && height == s->height) return;
    /* resized by its edge it sends a new size every refresh: not a snapshot of each */
    if (width && height && ws->snapshot_valid && now_us() - ws->snapshot_time < 100000) return;
    take_snapshot( ws, &ws->last );
    ws->snapshot_time = now_us();
}
