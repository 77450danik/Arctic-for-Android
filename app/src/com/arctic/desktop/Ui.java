package com.arctic.desktop;

import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.IntentFilter;
import android.content.res.ColorStateList;
import android.graphics.drawable.ColorDrawable;
import android.graphics.drawable.Drawable;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.RippleDrawable;
import android.os.Build;
import android.text.TextUtils;
import android.util.TypedValue;
import android.view.View;
import android.view.WindowManager;
import android.widget.ImageView;
import android.widget.TextView;

final class Ui {
    static final int TEXT = 0xFFE8EAED;
    static final int SUB = 0xFF9AA0A6;
    static final int PANEL = 0xF2202124;
    static final int SHELF = 0xEB1B1C1F;
    static final int MENU = 0xF7292A2D;
    static final int SEL = 0x26FFFFFF;
    static final int RUNNING = 0x1AFFFFFF;
    static final int ACTIVE = 0x38FFFFFF;
    static final int GREEN = 0xFF81C995;
    static final int RED = 0xFFF28B82;
    static final int ACCENT = 0xFF8AB4F8;
    // Tints over the blur.
    static final int SHELF_GLASS = 0x99181A1D;
    static final int PANEL_GLASS = 0xB31E2023;
    static final int MENU_GLASS = 0xCC26282B;

    private Ui() {}

    static int dp(Context c, float v) {
        return Math.round(v * c.getResources().getDisplayMetrics().density);
    }

    static GradientDrawable round(int color, float radius) {
        GradientDrawable g = new GradientDrawable();
        g.setColor(color);
        g.setCornerRadius(radius);
        return g;
    }

    /** Background with a hover/press ripple, clipped to a rounded rect. */
    static Drawable pressable(int color, float radius) {
        Drawable content = color == 0 ? new ColorDrawable(0) : round(color, radius);
        return new RippleDrawable(ColorStateList.valueOf(0x24FFFFFF), content, round(0xFFFFFFFF, radius));
    }

    static TextView text(Context c, CharSequence s, float sp, int color) {
        TextView t = new TextView(c);
        t.setText(s);
        t.setTextSize(TypedValue.COMPLEX_UNIT_SP, sp);
        t.setTextColor(color);
        t.setSingleLine(true);
        t.setEllipsize(TextUtils.TruncateAt.END);
        t.setIncludeFontPadding(false);
        return t;
    }

    static ImageView icon(Context c, int res, int tint) {
        ImageView v = new ImageView(c);
        v.setImageResource(res);
        v.setImageTintList(ColorStateList.valueOf(tint));
        return v;
    }

    /**
     * Frosted background: the windows behind are blurred through it. Overlay windows have
     * no public API for this, so it uses the drawable that Window.setBackgroundBlurRadius
     * uses (ViewRootImpl.createBackgroundBlurDrawable). Without cross-window blur (Android
     * 11, battery saver, some GPUs) the view keeps the solid fallback colour.
     */
    static void frosted(View v, int tint, int fallback, float corner, int blurRadius) {
        frosted(v, tint, fallback, new float[]{corner, corner, corner, corner}, blurRadius, false);
    }

    /** Corners: top-left, top-right, bottom-right, bottom-left. attached: apply now, not on attach. */
    static void frosted(View v, int tint, int fallback, float[] corners, int blurRadius, boolean attached) {
        v.setBackground(rounded(fallback, corners));
        if (Build.VERSION.SDK_INT < 31) return;
        if (attached) {
            applyBlur(v, tint, fallback, corners, blurRadius);
            return;
        }
        v.addOnAttachStateChangeListener(new View.OnAttachStateChangeListener() {
            @Override
            public void onViewAttachedToWindow(View x) {
                applyBlur(x, tint, fallback, corners, blurRadius);
            }

            @Override
            public void onViewDetachedFromWindow(View x) {
            }
        });
    }

    static GradientDrawable rounded(int color, float[] c) {
        GradientDrawable g = new GradientDrawable();
        g.setColor(color);
        g.setCornerRadii(new float[]{c[0], c[0], c[1], c[1], c[2], c[2], c[3], c[3]});
        return g;
    }

    private static void applyBlur(View v, int tint, int fallback, float[] c, int blurRadius) {
        WindowManager wm = v.getContext().getSystemService(WindowManager.class);
        if (wm == null || !wm.isCrossWindowBlurEnabled() || !v.isAttachedToWindow()) {
            v.setBackground(rounded(fallback, c));
            return;
        }
        try {
            Object vri = View.class.getMethod("getViewRootImpl").invoke(v);
            if (vri == null) return;
            Drawable d = (Drawable) vri.getClass().getMethod("createBackgroundBlurDrawable").invoke(vri);
            Class<?> k = d.getClass();
            k.getMethod("setBlurRadius", int.class).invoke(d, blurRadius);
            try {
                // BackgroundBlurDrawable: top-left, top-right, bottom-left, bottom-right.
                k.getMethod("setCornerRadius", float.class, float.class, float.class, float.class)
                        .invoke(d, c[0], c[1], c[3], c[2]);
            } catch (NoSuchMethodException e) {
                k.getMethod("setCornerRadius", float.class).invoke(d, Math.max(c[0], c[1]));
            }
            k.getMethod("setColor", int.class).invoke(d, tint);
            v.setBackground(d);
        } catch (Throwable t) {
            android.util.Log.w(App.TAG, "blur", t);
        }
    }

    /** System broadcasts (battery, packages) are protected, so exported is harmless. */
    static void register(Context c, BroadcastReceiver r, IntentFilter f, boolean exported) {
        if (Build.VERSION.SDK_INT >= 33) {
            c.registerReceiver(r, f, exported ? Context.RECEIVER_EXPORTED : Context.RECEIVER_NOT_EXPORTED);
        } else {
            c.registerReceiver(r, f);
        }
    }
}
