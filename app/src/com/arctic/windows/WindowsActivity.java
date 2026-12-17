package com.arctic.windows;

import android.app.Activity;
import android.content.Intent;
import android.content.pm.ActivityInfo;
import android.os.Bundle;
import android.util.DisplayMetrics;
import android.view.Display;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.PointerIcon;
import android.view.SurfaceHolder;
import android.view.SurfaceView;
import android.view.View;
import android.view.Window;
import android.view.WindowManager;

/** The window the Windows desktop is shown in; the session itself lives in SessionService. */
public class WindowsActivity extends Activity implements SurfaceHolder.Callback {
    private static final int KEY = 0, BUTTON = 1, MOTION_ABSOLUTE = 3, WHEEL = 4, HWHEEL = 5;  // enum rit_event_type
    private static final int BTN_LEFT = 0x110, BTN_RIGHT = 0x111, BTN_MIDDLE = 0x112, BTN_SIDE = 0x113, BTN_EXTRA = 0x114;
    private static final int[][] BUTTONS = {
        {MotionEvent.BUTTON_PRIMARY, BTN_LEFT}, {MotionEvent.BUTTON_SECONDARY, BTN_RIGHT}, {MotionEvent.BUTTON_TERTIARY, BTN_MIDDLE},
        {MotionEvent.BUTTON_BACK, BTN_SIDE}, {MotionEvent.BUTTON_FORWARD, BTN_EXTRA}};

    private static WindowsActivity shown;

    private SurfaceView view;
    private int buttons;

    @Override protected void onCreate(Bundle state) {
        super.onCreate(state);
        shown = this;
        requestWindowFeature(Window.FEATURE_NO_TITLE);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_FULLSCREEN | WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        getWindow().getAttributes().layoutInDisplayCutoutMode = WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES;
        view = new SurfaceView(this) {
            @Override public PointerIcon onResolvePointerIcon(MotionEvent event, int index) {
                return PointerIcon.getSystemIcon(getContext(), PointerIcon.TYPE_ARROW);
            }
        };
        view.setFocusable(true);
        view.setFocusableInTouchMode(true);
        view.getHolder().addCallback(this);
        setContentView(view);
        view.requestFocus();
        // the pointer as it moves, not gathered for the phone's next frame: Windows has a beat of its own
        view.requestUnbufferedDispatch(InputDevice.SOURCE_CLASS_POINTER);
        Host.listen(getFilesDir() + "/host.sock");
        startForegroundService(new Intent(this, SessionService.class));
    }

    /** The session ended: no window that Android would open again. */
    static void close() { if (shown != null) shown.finishAndRemoveTask(); }

    @Override protected void onDestroy() {
        if (shown == this) shown = null;
        super.onDestroy();
    }

    private boolean onPhone() { return getWindowManager().getDefaultDisplay().getDisplayId() == Display.DEFAULT_DISPLAY; }

    @Override protected void onResume() {
        super.onResume();
        setRequestedOrientation(onPhone() && Options.landscape(this) ? ActivityInfo.SCREEN_ORIENTATION_SENSOR_LANDSCAPE
            : ActivityInfo.SCREEN_ORIENTATION_UNSPECIFIED);
    }

    @Override public void onWindowFocusChanged(boolean focus) {
        super.onWindowFocusChanged(focus);
        if (focus) view.setSystemUiVisibility(View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY | View.SYSTEM_UI_FLAG_FULLSCREEN
            | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION | View.SYSTEM_UI_FLAG_LAYOUT_STABLE
            | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION);
    }

    @Override public void surfaceCreated(SurfaceHolder holder) {}

    @Override public void surfaceChanged(SurfaceHolder holder, int format, int width, int height) {
        Display display = getWindowManager().getDefaultDisplay();
        DisplayMetrics metrics = new DisplayMetrics();
        display.getRealMetrics(metrics);
        // 160 dpi of Android are 96 of Windows: 100 %
        int scale = onPhone() ? Options.scale(this) : 0;
        Host.setSurface(holder.getSurface(), width, height, Math.round(display.getRefreshRate() * 1000),
            Math.round(scale != 0 ? scale * 96f / 100 : metrics.densityDpi * 96f / 160));
        SessionService.setAwake(true);
    }

    @Override public void surfaceDestroyed(SurfaceHolder holder) {
        Host.setSurface(null, 0, 0, 0, 0);
        SessionService.setAwake(false);
    }

    private void move(MotionEvent event) {
        int width = Math.max(view.getWidth() - 1, 1), height = Math.max(view.getHeight() - 1, 1);
        int x = Math.round(Math.max(0, Math.min(width, event.getX())) * 65535f / width);
        int y = Math.round(Math.max(0, Math.min(height, event.getY())) * 65535f / height);
        Host.send(MOTION_ABSOLUTE, 0, x, y, 0);
    }

    private void setButtons(int now) {
        for (int[] b : BUTTONS)
            if (((now ^ buttons) & b[0]) != 0) Host.send(BUTTON, b[1], 0, 0, (now & b[0]) != 0 ? 1 : 0);
        buttons = now;
    }

    private boolean pointer(MotionEvent event) {
        if (event.getActionMasked() == MotionEvent.ACTION_DOWN) view.requestUnbufferedDispatch(event);
        move(event);
        if (event.getActionMasked() == MotionEvent.ACTION_SCROLL) {
            int v = Math.round(event.getAxisValue(MotionEvent.AXIS_VSCROLL) * 120), h = Math.round(event.getAxisValue(MotionEvent.AXIS_HSCROLL) * 120);
            if (v != 0) Host.send(WHEEL, 0, 0, 0, v);
            if (h != 0) Host.send(HWHEEL, 0, 0, 0, h);
            return true;
        }
        if (event.isFromSource(InputDevice.SOURCE_MOUSE)) setButtons(event.getButtonState());
        else switch (event.getActionMasked()) {  // a finger is the left button
            case MotionEvent.ACTION_DOWN: setButtons(MotionEvent.BUTTON_PRIMARY); break;
            case MotionEvent.ACTION_UP: case MotionEvent.ACTION_CANCEL: setButtons(0); break;
        }
        return true;
    }

    @Override public boolean dispatchTouchEvent(MotionEvent event) { return pointer(event); }
    @Override public boolean dispatchGenericMotionEvent(MotionEvent event) {
        return event.isFromSource(InputDevice.SOURCE_CLASS_POINTER) ? pointer(event) : super.dispatchGenericMotionEvent(event);
    }

    @Override public boolean dispatchKeyEvent(KeyEvent event) {
        int code = event.getScanCode() != 0 ? event.getScanCode() : Keys.evdev(event.getKeyCode());
        switch (event.getKeyCode()) {  // the phone's own
            case KeyEvent.KEYCODE_VOLUME_UP: case KeyEvent.KEYCODE_VOLUME_DOWN: case KeyEvent.KEYCODE_POWER: return super.dispatchKeyEvent(event);
            case KeyEvent.KEYCODE_BACK:  // the right button of a mouse may come as Back
                if (event.isFromSource(InputDevice.SOURCE_MOUSE)) return true;
        }
        if (code == 0) return super.dispatchKeyEvent(event);
        if (event.getRepeatCount() == 0 && event.getAction() != KeyEvent.ACTION_MULTIPLE)
            Host.send(KEY, code, 0, 0, event.getAction() == KeyEvent.ACTION_DOWN ? 1 : 0);
        return true;
    }
}
