package com.arctic.desktop;

import android.accessibilityservice.AccessibilityService;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.hardware.display.DisplayManager;
import android.os.Handler;
import android.os.Looper;
import android.util.Log;
import android.util.SparseArray;
import android.view.Display;
import android.view.KeyEvent;
import android.view.accessibility.AccessibilityEvent;
import android.view.accessibility.AccessibilityWindowInfo;

import java.lang.reflect.Method;
import java.util.Collections;
import java.util.List;
import java.util.Locale;

/**
 * Always-on part of Arctic Desktop. It does nothing until a display named "scrcpy"
 * appears (scrcpy --new-display); then it opens a desktop session on it, and closes
 * the session when scrcpy disconnects and the display goes away.
 */
public class DesktopService extends AccessibilityService implements DisplayManager.DisplayListener {
    private static DesktopService instance;

    static DesktopService get() {
        return instance;
    }

    private final Handler h = new Handler(Looper.getMainLooper());
    private final SparseArray<DesktopSession> sessions = new SparseArray<>();
    private final Runnable refresh = this::refreshWindows;
    private DisplayManager dm;
    private BroadcastReceiver pkgReceiver;
    private DesktopSession last;
    private boolean metaDown, metaUsed;
    private static Method getDisplayId;

    @Override
    protected void onServiceConnected() {
        instance = this;
        dm = getSystemService(DisplayManager.class);
        dm.registerDisplayListener(this, h);
        AppRepo.get(this).reload();
        pkgReceiver = new BroadcastReceiver() {
            @Override
            public void onReceive(Context c, Intent i) {
                AppRepo.get(c).reload();
            }
        };
        IntentFilter f = new IntentFilter();
        f.addAction(Intent.ACTION_PACKAGE_ADDED);
        f.addAction(Intent.ACTION_PACKAGE_REMOVED);
        f.addAction(Intent.ACTION_PACKAGE_CHANGED);
        f.addDataScheme("package");
        Ui.register(this, pkgReceiver, f, true);
        for (Display d : dm.getDisplays()) consider(d);
    }

    static boolean isTarget(Display d) {
        if (d == null || d.getDisplayId() == Display.DEFAULT_DISPLAY) return false;
        String n = d.getName();
        return n != null && n.toLowerCase(Locale.ROOT).contains("scrcpy");
    }

    private void consider(Display d) {
        if (!isTarget(d) || sessions.get(d.getDisplayId()) != null) return;
        Log.i(App.TAG, "session on display " + d.getDisplayId() + " " + d.getName());
        DesktopSession s = new DesktopSession(this, d);
        sessions.put(d.getDisplayId(), s);
        last = s;
        try {
            s.start();
        } catch (Exception e) {
            Log.e(App.TAG, "session start", e);
            sessions.remove(d.getDisplayId());
            s.destroy();
        }
    }

    DesktopSession session(int displayId) {
        return sessions.get(displayId);
    }

    void touched(DesktopSession s) {
        last = s;
    }

    @Override
    public void onDisplayAdded(int displayId) {
        consider(dm.getDisplay(displayId));
    }

    @Override
    public void onDisplayRemoved(int displayId) {
        DesktopSession s = sessions.get(displayId);
        if (s == null) return;
        Log.i(App.TAG, "display " + displayId + " removed");
        sessions.remove(displayId);
        if (last == s) last = sessions.size() > 0 ? sessions.valueAt(0) : null;
        s.destroy();
    }

    @Override
    public void onDisplayChanged(int displayId) {
        DesktopSession s = sessions.get(displayId);
        if (s != null) s.onDisplayChanged();
        else consider(dm.getDisplay(displayId));
    }

    @Override
    public void onAccessibilityEvent(AccessibilityEvent e) {
        if (sessions.size() == 0) return;
        h.removeCallbacks(refresh);
        h.postDelayed(refresh, 120);
    }

    private void refreshWindows() {
        if (sessions.size() == 0) return;
        SparseArray<List<AccessibilityWindowInfo>> all = getWindowsOnAllDisplays();
        for (int i = 0; i < sessions.size(); i++) {
            List<AccessibilityWindowInfo> l = all.get(sessions.keyAt(i));
            sessions.valueAt(i).onWindows(l == null ? Collections.emptyList() : l);
        }
    }

    private static int displayOf(KeyEvent e) {
        try {
            if (getDisplayId == null) getDisplayId = KeyEvent.class.getMethod("getDisplayId");
            return (int) getDisplayId.invoke(e);
        } catch (Throwable t) {
            return -1;
        }
    }

    /**
     * A lone tap of Super (or the Search key) toggles the launcher. Alt+Shift, released
     * with no other key in between, switches the keyboard language as on Windows.
     */
    @Override
    protected boolean onKeyEvent(KeyEvent e) {
        if (sessions.size() == 0) return false;
        int did = displayOf(e);
        DesktopSession target = did > 0 && sessions.get(did) != null ? sessions.get(did) : last;
        if (target == null) return false;
        int k = e.getKeyCode();
        boolean meta = k == KeyEvent.KEYCODE_META_LEFT || k == KeyEvent.KEYCODE_META_RIGHT;
        boolean alt = k == KeyEvent.KEYCODE_ALT_LEFT || k == KeyEvent.KEYCODE_ALT_RIGHT;
        boolean shift = k == KeyEvent.KEYCODE_SHIFT_LEFT || k == KeyEvent.KEYCODE_SHIFT_RIGHT;
        if (e.getAction() == KeyEvent.ACTION_DOWN) {
            if (alt) altDown = true;
            else if (shift) shiftDown = true;
            else chordDirty = true;
            if ((alt || shift) && altDown && shiftDown && !chordArmed) {
                chordArmed = true;
                chordDirty = false;
            }
            if (meta) {
                if (e.getRepeatCount() == 0) {
                    metaDown = true;
                    metaUsed = false;
                }
                return false;
            }
            if (metaDown) metaUsed = true;
            if (k == KeyEvent.KEYCODE_SEARCH) {
                h.post(target::toggleLauncher);
                return true;
            }
        } else if (e.getAction() == KeyEvent.ACTION_UP) {
            if (alt || shift) {
                if (alt) altDown = false;
                else shiftDown = false;
                // Only once both are up: with Alt still held, Ctrl+Space would arrive as
                // Ctrl+Alt+Space and the system would not switch.
                if (!altDown && !shiftDown) {
                    if (chordArmed && !chordDirty) nextLanguage(e.getDeviceId());
                    chordArmed = false;
                    chordDirty = false;
                }
            }
            if (meta) {
                boolean tap = metaDown && !metaUsed;
                metaDown = false;
                if (tap) h.post(target::toggleLauncher);
            }
        }
        return false;
    }

    private boolean altDown, shiftDown, chordArmed, chordDirty;

    /** Asks the shell helper (started by the launcher script) to press Ctrl+Space. */
    private void nextLanguage(int deviceId) {
        new Thread(() -> {
            if (Helper.call("lang " + deviceId) == null) Log.w(App.TAG, "language switch: helper not running");
        }).start();
    }
    @Override
    public void onInterrupt() {
    }

    private void shutdown() {
        for (int i = 0; i < sessions.size(); i++) sessions.valueAt(i).destroy();
        sessions.clear();
        last = null;
        if (dm != null) dm.unregisterDisplayListener(this);
        if (pkgReceiver != null) {
            try {
                unregisterReceiver(pkgReceiver);
            } catch (Exception ignored) {
            }
            pkgReceiver = null;
        }
        if (instance == this) instance = null;
    }

    @Override
    public boolean onUnbind(Intent intent) {
        shutdown();
        return super.onUnbind(intent);
    }

    @Override
    public void onDestroy() {
        shutdown();
        super.onDestroy();
    }
}
