package com.arctic.desktop;

import android.graphics.Canvas;
import android.graphics.ColorFilter;
import android.graphics.Paint;
import android.graphics.PixelFormat;
import android.graphics.Rect;
import android.graphics.RectF;
import android.graphics.drawable.Drawable;

/** Upright battery outline filled to the charge level. */
final class BatteryIcon extends Drawable {
    private final Paint stroke = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint fill = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final int size;
    private int level = 100;

    BatteryIcon(int sizePx) {
        size = sizePx;
        stroke.setStyle(Paint.Style.STROKE);
        fill.setStyle(Paint.Style.FILL);
        setColor(Ui.TEXT);
    }

    void set(int level, int color) {
        this.level = Math.max(0, Math.min(100, level));
        setColor(color);
        invalidateSelf();
    }

    private void setColor(int color) {
        stroke.setColor(color);
        fill.setColor(color);
    }

    @Override
    public void draw(Canvas c) {
        Rect b = getBounds();
        float h = b.height() * 0.84f;
        float w = h * 0.5f;
        float sw = Math.max(1f, h * 0.085f);
        float cx = b.exactCenterX();
        float capH = h * 0.08f, capW = w * 0.44f;
        float top = b.top + (b.height() - h) / 2f + capH;
        float bottom = b.top + (b.height() + h) / 2f;
        stroke.setStrokeWidth(sw);
        RectF body = new RectF(cx - w / 2f + sw / 2f, top + sw / 2f, cx + w / 2f - sw / 2f, bottom - sw / 2f);
        c.drawRoundRect(body, sw * 1.2f, sw * 1.2f, stroke);
        c.drawRect(cx - capW / 2f, top - capH, cx + capW / 2f, top, fill);
        float inset = sw * 1.6f;
        float innerTop = top + inset, innerBottom = bottom - inset;
        float lvlTop = innerBottom - (innerBottom - innerTop) * level / 100f;
        c.drawRect(cx - w / 2f + inset, lvlTop, cx + w / 2f - inset, innerBottom, fill);
    }

    @Override
    public int getIntrinsicWidth() {
        return size;
    }

    @Override
    public int getIntrinsicHeight() {
        return size;
    }

    @Override
    public void setAlpha(int alpha) {
        stroke.setAlpha(alpha);
        fill.setAlpha(alpha);
    }

    @Override
    public void setColorFilter(ColorFilter cf) {
        stroke.setColorFilter(cf);
        fill.setColorFilter(cf);
    }

    @Override
    public int getOpacity() {
        return PixelFormat.TRANSLUCENT;
    }
}
