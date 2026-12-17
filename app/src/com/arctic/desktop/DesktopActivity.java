package com.arctic.desktop;

import android.app.Activity;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.graphics.Bitmap;
import android.graphics.Rect;
import android.os.Bundle;
import android.util.SparseArray;
import android.view.MotionEvent;
import android.view.Window;
import android.view.WindowInsets;
import android.view.WindowInsetsController;
import android.view.WindowManager;
import android.widget.FrameLayout;
import android.widget.ImageView;

/**
 * The wallpaper under the windows. Its window is not focusable, so clicking the
 * wallpaper does not raise it above the open apps.
 */
public class DesktopActivity extends Activity {
    private static final SparseArray<DesktopActivity> live = new SparseArray<>();

    static DesktopActivity forDisplay(int displayId) {
        return live.get(displayId);
    }

    private ImageView wall;
    private int displayId;
    private float lastX, lastY;
    private boolean replacing;
    private BroadcastReceiver wallpaperReceiver;

    @Override
    protected void onCreate(Bundle b) {
        super.onCreate(b);
        Window w = getWindow();
        w.addFlags(WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE | WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        w.setDecorFitsSystemWindows(false);

        displayId = getDisplay().getDisplayId();
        if (!DesktopService.isTarget(getDisplay())) {
            finish();
            return;
        }
        DesktopActivity old = live.get(displayId);
        if (old != null && old != this) old.finish();
        live.put(displayId, this);

        FrameLayout root = new FrameLayout(this);
        wall = new ImageView(this);
        wall.setScaleType(ImageView.ScaleType.CENTER_CROP);
        root.addView(wall, new FrameLayout.LayoutParams(-1, -1));
        setContentView(root);

        root.setOnTouchListener((v, e) -> {
            lastX = e.getRawX();
            lastY = e.getRawY();
            if (e.getActionMasked() == MotionEvent.ACTION_DOWN) {
                DesktopSession s = session();
                if (s != null) s.hideTransient();
            }
            return false;
        });
        root.setOnLongClickListener(v -> {
            menu();
            return true;
        });
        root.setOnContextClickListener(v -> {
            menu();
            return true;
        });

        WindowInsetsController ic = w.getInsetsController();
        if (ic != null) {
            ic.hide(WindowInsets.Type.systemBars());
            ic.setSystemBarsBehavior(WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE);
        }

        wallpaperReceiver = new BroadcastReceiver() {
            @Override
            public void onReceive(Context c, Intent i) {
                loadWallpaper();
            }
        };
        Ui.register(this, wallpaperReceiver, new IntentFilter(Wallpaper.ACTION_CHANGED), false);
        loadWallpaper();
    }

    private DesktopSession session() {
        DesktopService svc = DesktopService.get();
        return svc == null ? null : svc.session(displayId);
    }

    private void menu() {
        DesktopSession s = session();
        if (s != null) s.showDesktopMenu((int) lastX, (int) lastY);
    }

    private void loadWallpaper() {
        Rect r = getWindowManager().getMaximumWindowMetrics().getBounds();
        Bitmap bmp = Wallpaper.load(this, r.width(), r.height());
        if (bmp != null) wall.setImageBitmap(bmp);
        else wall.setImageDrawable(Wallpaper.fallback());
    }

    @Override
    protected void onResume() {
        super.onResume();
        checkWindowed();
    }

    /**
     * The scrcpy display has its own focus. When the desktop is the top activity, keys go
     * to it and it must take focus, or input waits on it and the system reports an ANR.
     * Below an app it must not: a click on the wallpaper would raise it over the windows.
     */
    @Override
    public void onTopResumedActivityChanged(boolean top) {
        super.onTopResumedActivityChanged(top);
        if (top) getWindow().clearFlags(WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE);
        else getWindow().addFlags(WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE);
    }

    @Override
    public void onMultiWindowModeChanged(boolean inMultiWindow, android.content.res.Configuration c) {
        super.onMultiWindowModeChanged(inMultiWindow, c);
        checkWindowed();
    }

    private void checkWindowed() {
        if (!isInMultiWindowMode() || isFinishing() || replacing) return;
        DesktopSession s = session();
        if (s == null) return;
        replacing = true;
        s.desktopInWindow(this);
    }

    @SuppressWarnings("deprecation")
    @Override
    public void onBackPressed() {
        // The desktop stays.
    }

    @Override
    protected void onDestroy() {
        if (live.get(displayId) == this) live.remove(displayId);
        if (wallpaperReceiver != null) {
            try {
                unregisterReceiver(wallpaperReceiver);
            } catch (Exception ignored) {
            }
        }
        super.onDestroy();
    }
}
