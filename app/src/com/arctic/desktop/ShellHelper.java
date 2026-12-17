package com.arctic.desktop;

import android.content.ComponentName;
import android.content.res.Configuration;
import android.graphics.Rect;
import android.os.SystemClock;
import android.view.InputDevice;
import android.view.InputEvent;
import android.view.KeyCharacterMap;
import android.view.KeyEvent;

import java.io.BufferedReader;
import java.io.File;
import java.io.FileInputStream;
import java.io.InputStreamReader;
import java.io.OutputStream;
import java.lang.reflect.Field;
import java.lang.reflect.Method;
import java.net.InetAddress;
import java.net.ServerSocket;
import java.net.Socket;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.HashMap;
import java.util.HashSet;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.Set;

/**
 * Runs as the adb shell user, started by the launcher script:
 *   CLASSPATH=<apk> app_process / com.arctic.desktop.ShellHelper
 * Shell may do what an app may not:
 *  - "lang <deviceId>" (Alt+Shift from the desktop service): injects Ctrl+Space, Android's
 *    own shortcut for the next keyboard language.
 *  - Window management on scrcpy displays, as on ChromeOS: the maximize button gives a
 *    window above the shelf that keeps its title bar (Android would make it a full-screen
 *    task without one), and an app that hides the system bars (video, games) gets the
 *    whole display until it shows them again.
 * It exits when the scrcpy server is gone.
 */
public final class ShellHelper {
    static final int PORT = 47391;

    private static final int STATUS_BARS = 1; // WindowInsets.Type.statusBars()
    private static final int WM_FULLSCREEN = 1;
    private static final int WM_FREEFORM = 5;
    private static final int ACTIVITY_TYPE_STANDARD = 1;

    private static Object inputManager;
    private static Method inject;

    public static void main(String[] args) throws Exception {
        ServerSocket server;
        try {
            server = new ServerSocket(PORT, 4, InetAddress.getByName("127.0.0.1"));
        } catch (Exception e) {
            return; // already running
        }
        Thread watchdog = new Thread(() -> {
            SystemClock.sleep(30_000);
            while (scrcpyRunning()) SystemClock.sleep(5_000);
            System.exit(0);
        });
        watchdog.setDaemon(true);
        watchdog.start();

        Thread windows = new Thread(ShellHelper::manageWindows);
        windows.setDaemon(true);
        windows.start();

        while (true) {
            try (Socket s = server.accept()) {
                s.setSoTimeout(2000);
                BufferedReader r = new BufferedReader(new InputStreamReader(s.getInputStream(), StandardCharsets.UTF_8));
                String line = r.readLine();
                if (line == null) continue;
                if (line.startsWith("lang")) {
                    int dev = KeyCharacterMap.VIRTUAL_KEYBOARD;
                    String[] p = line.trim().split(" ");
                    if (p.length > 1) {
                        try {
                            dev = Integer.parseInt(p[1]);
                        } catch (NumberFormatException ignored) {
                        }
                    }
                    nextLanguage(dev);
                } else if (line.startsWith("list ")) {
                    OutputStream out = s.getOutputStream();
                    out.write(listTasks(Integer.parseInt(line.substring(5).trim())).getBytes(StandardCharsets.UTF_8));
                    out.flush();
                } else if (line.startsWith("minimize ")) {
                    reorder(Integer.parseInt(line.substring(9).trim()), false);
                } else if (line.startsWith("front ")) {
                    reorder(Integer.parseInt(line.substring(6).trim()), true);
                } else if (line.startsWith("tasks")) {
                    OutputStream out = s.getOutputStream();
                    out.write(dumpTasks().getBytes(StandardCharsets.UTF_8));
                    out.flush();
                }
            } catch (Exception e) {
                System.err.println("arctic helper: " + e);
            }
        }
    }

    private static boolean scrcpyRunning() {
        File[] procs = new File("/proc").listFiles();
        if (procs == null) return false;
        byte[] buf = new byte[512];
        for (File p : procs) {
            String n = p.getName();
            if (n.isEmpty() || !Character.isDigit(n.charAt(0))) continue;
            try (FileInputStream in = new FileInputStream(new File(p, "cmdline"))) {
                int len = in.read(buf);
                if (len > 0 && new String(buf, 0, len, StandardCharsets.ISO_8859_1).contains("com.genymobile.scrcpy.Server")) {
                    return true;
                }
            } catch (Exception ignored) {
            }
        }
        return false;
    }

    // ---- keyboard language ----

    private static void injectEvent(InputEvent e) throws Exception {
        if (inject == null) {
            Class<?> cls;
            try {
                cls = Class.forName("android.hardware.input.InputManagerGlobal"); // Android 14+
            } catch (ClassNotFoundException ex) {
                cls = Class.forName("android.hardware.input.InputManager");
            }
            inputManager = cls.getMethod("getInstance").invoke(null);
            inject = cls.getMethod("injectInputEvent", InputEvent.class, int.class);
        }
        inject.invoke(inputManager, e, 0 /* async */);
    }

    private static void key(long down, int action, int code, int meta, int dev) throws Exception {
        long now = SystemClock.uptimeMillis();
        injectEvent(new KeyEvent(down, now, action, code, 0, meta, dev, 0, 0, InputDevice.SOURCE_KEYBOARD));
    }

    private static void nextLanguage(int dev) throws Exception {
        SystemClock.sleep(50); // let the Alt/Shift releases go through first
        long t = SystemClock.uptimeMillis();
        int ctrl = KeyEvent.META_CTRL_ON | KeyEvent.META_CTRL_LEFT_ON;
        key(t, KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_CTRL_LEFT, ctrl, dev);
        key(t, KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_SPACE, ctrl, dev);
        key(t, KeyEvent.ACTION_UP, KeyEvent.KEYCODE_SPACE, ctrl, dev);
        key(t, KeyEvent.ACTION_UP, KeyEvent.KEYCODE_CTRL_LEFT, 0, dev);
    }

    // ---- windows ----

    private static final class TaskState {
        Rect normal;            // last size the user gave the window
        boolean maximized;      // freeform at the area above the shelf
        boolean appFull;        // full display because the app hid the system bars
        boolean wasMaximized;   // state to return to when the app leaves full screen
        long busyUntil;         // our own change still in flight
    }

    private static final Map<Integer, TaskState> states = new HashMap<>();
    private static Object atm;
    private static Method getTasks;
    private static int getTasksArgs;
    private static boolean loggedError;

    private static void manageWindows() {
        while (true) {
            try {
                step();
            } catch (Throwable t) {
                if (!loggedError) {
                    loggedError = true;
                    System.err.println("arctic helper windows: " + t);
                }
            }
            SystemClock.sleep(200);
        }
    }

    private static Object atm() throws Exception {
        if (atm == null) atm = Class.forName("android.app.ActivityTaskManager").getMethod("getService").invoke(null);
        return atm;
    }

    private static List<?> tasks() throws Exception {
        if (getTasks == null) {
            for (Method m : atm().getClass().getMethods()) {
                if (!m.getName().equals("getTasks")) continue;
                Class<?>[] p = m.getParameterTypes();
                if (p.length >= 1 && p[0] == int.class && (getTasks == null || p.length > getTasksArgs)) {
                    getTasks = m;
                    getTasksArgs = p.length;
                }
            }
        }
        Object r;
        switch (getTasksArgs) {
            case 1: r = getTasks.invoke(atm(), 100); break;
            case 3: r = getTasks.invoke(atm(), 100, false, false); break;
            default: r = getTasks.invoke(atm(), 100, false, false, -1); break; // -1: all displays
        }
        return (List<?>) r;
    }

    /** scrcpy displays and the area above the shelf on each. */
    private static Map<Integer, Rect> scrcpyDisplays() throws Exception {
        Map<Integer, Rect> out = new HashMap<>();
        Class<?> c = Class.forName("android.hardware.display.DisplayManagerGlobal");
        Object dmg = c.getMethod("getInstance").invoke(null);
        int[] ids;
        try {
            ids = (int[]) c.getMethod("getDisplayIds").invoke(dmg);
        } catch (NoSuchMethodException e) {
            ids = (int[]) c.getMethod("getDisplayIds", boolean.class).invoke(dmg, false);
        }
        Method info = c.getMethod("getDisplayInfo", int.class);
        for (int id : ids) {
            Object di = info.invoke(dmg, id);
            if (di == null) continue;
            String name = (String) di.getClass().getField("name").get(di);
            if (name == null || !name.toLowerCase(Locale.ROOT).contains("scrcpy")) continue;
            int w = di.getClass().getField("logicalWidth").getInt(di);
            int h = di.getClass().getField("logicalHeight").getInt(di);
            int dpi = di.getClass().getField("logicalDensityDpi").getInt(di);
            int shelf = Math.round(Shelf.HEIGHT_DP * dpi / 160f);
            out.put(id, new Rect(0, 0, w, h - shelf));
        }
        return out;
    }

    private static Object field(Object o, String name) {
        try {
            Field f = findField(o.getClass(), name);
            return f == null ? null : f.get(o);
        } catch (Exception e) {
            return null;
        }
    }

    private static Field findField(Class<?> c, String name) {
        for (; c != null; c = c.getSuperclass()) {
            try {
                Field f = c.getDeclaredField(name);
                f.setAccessible(true);
                return f;
            } catch (NoSuchFieldException ignored) {
            }
        }
        return null;
    }

    private static final class Info {
        int id, display, mode, type, visibleTypes = -1;
        Rect bounds;
        String pkg;
        Object token;
    }

    private static Info info(Object t) throws Exception {
        Info i = new Info();
        i.id = (int) field(t, "taskId");
        Object d = field(t, "displayId");
        i.display = d == null ? -1 : (int) d;
        Configuration cfg = (Configuration) field(t, "configuration");
        Object wc = Configuration.class.getField("windowConfiguration").get(cfg);
        i.mode = (int) wc.getClass().getMethod("getWindowingMode").invoke(wc);
        i.type = (int) wc.getClass().getMethod("getActivityType").invoke(wc);
        i.bounds = (Rect) wc.getClass().getMethod("getBounds").invoke(wc);
        Object v = field(t, "requestedVisibleTypes"); // Android 14+
        if (v instanceof Integer) i.visibleTypes = (Integer) v;
        ComponentName top = (ComponentName) field(t, "topActivity");
        if (top == null) top = (ComponentName) field(t, "baseActivity");
        i.pkg = top == null ? "" : top.getPackageName();
        i.token = field(t, "token");
        return i;
    }

    private static void step() throws Exception {
        Map<Integer, Rect> displays = scrcpyDisplays();
        if (displays.isEmpty()) {
            states.clear();
            return;
        }
        long now = SystemClock.uptimeMillis();
        Set<Integer> seen = new HashSet<>();
        for (Object t : tasks()) {
            Info i = info(t);
            Rect max = displays.get(i.display);
            if (max == null || i.type != ACTIVITY_TYPE_STANDARD || i.token == null) continue;
            if (i.pkg.equals("com.arctic.windows")) continue;
            seen.add(i.id);
            TaskState st = states.get(i.id);
            if (st == null) {
                st = new TaskState();
                states.put(i.id, st);
            }
            if (now < st.busyUntil) continue;
            boolean wantsFull = i.visibleTypes >= 0 && (i.visibleTypes & STATUS_BARS) == 0;

            if (i.mode == WM_FREEFORM) {
                if (wantsFull) {
                    st.wasMaximized = st.maximized;
                    st.appFull = true;
                    apply(i.token, WM_FULLSCREEN, null);
                    st.busyUntil = now + 700;
                } else {
                    st.appFull = false;
                    st.maximized = i.bounds.equals(max);
                    if (!st.maximized) st.normal = new Rect(i.bounds);
                }
            } else if (i.mode == WM_FULLSCREEN) {
                boolean maximize;
                if (wantsFull) {
                    if (!st.appFull) {
                        st.wasMaximized = st.maximized;
                        st.appFull = true;
                    }
                    continue;
                } else if (st.appFull) {
                    maximize = st.wasMaximized;       // the app left full screen
                } else {
                    maximize = !st.maximized;         // the maximize button
                }
                st.appFull = false;
                Rect b = maximize || st.normal == null ? max : st.normal;
                st.maximized = b == max;
                apply(i.token, WM_FREEFORM, b);
                st.busyUntil = now + 700;
            }
        }
        states.keySet().retainAll(seen);
    }

    private static void apply(Object token, int mode, Rect bounds) throws Exception {
        Class<?> wctClass = Class.forName("android.window.WindowContainerTransaction");
        Class<?> tokenClass = Class.forName("android.window.WindowContainerToken");
        Object wct = wctClass.getConstructor().newInstance();
        wctClass.getMethod("setWindowingMode", tokenClass, int.class).invoke(wct, token, mode);
        if (bounds != null) wctClass.getMethod("setBounds", tokenClass, Rect.class).invoke(wct, token, bounds);
        applyTransaction(wct);
    }

    /** "taskId package visible" per app task on the display, most recent first. */
    private static String listTasks(int display) throws Exception {
        StringBuilder sb = new StringBuilder();
        for (Object t : tasks()) {
            Info i = info(t);
            if (i.display != display || i.type != ACTIVITY_TYPE_STANDARD || i.pkg.isEmpty()) continue;
            if (i.pkg.equals("com.arctic.windows")) continue;
            Object v = field(t, "isVisible");
            sb.append(i.id).append(' ').append(i.pkg).append(' ').append(Boolean.TRUE.equals(v) ? 1 : 0).append('\n');
        }
        return sb.toString();
    }

    /**
     * Minimize as on ChromeOS (the window goes under the desktop until it is picked again),
     * or bring a window back to the top with the size and place it had.
     */
    private static void reorder(int taskId, boolean toTop) throws Exception {
        for (Object t : tasks()) {
            Info i = info(t);
            if (i.id != taskId || i.token == null) continue;
            Class<?> wctClass = Class.forName("android.window.WindowContainerTransaction");
            Class<?> tokenClass = Class.forName("android.window.WindowContainerToken");
            Object wct = wctClass.getConstructor().newInstance();
            wctClass.getMethod("reorder", tokenClass, boolean.class).invoke(wct, i.token, toTop);
            applyTransaction(wct, toTop ? TRANSIT_TO_FRONT : TRANSIT_TO_BACK);
            return;
        }
    }

    private static final int TRANSIT_TO_FRONT = 3;
    private static final int TRANSIT_TO_BACK = 4;
    private static final int TRANSIT_CHANGE = 6;

    private static void applyTransaction(Object wct) throws Exception {
        applyTransaction(wct, TRANSIT_CHANGE);
    }

    /**
     * Through a shell transition where there is one (Android 14+): then SystemUI updates the
     * window surface and its title bar. A bare applyTransaction leaves them as they were.
     */
    private static void applyTransaction(Object wct, int transit) throws Exception {
        Object woc = atm().getClass().getMethod("getWindowOrganizerController").invoke(atm());
        Method apply = null;
        for (Method m : woc.getClass().getMethods()) {
            Class<?>[] p = m.getParameterTypes();
            if (m.getName().equals("startNewTransition") && p.length == 2 && p[0] == int.class) {
                m.invoke(woc, transit, wct);
                return;
            }
            if (m.getName().equals("applyTransaction") && p.length == 1) apply = m;
        }
        if (apply == null) throw new NoSuchMethodException("applyTransaction");
        apply.invoke(woc, wct);
    }

    private static String dumpTasks() {
        StringBuilder sb = new StringBuilder();
        try {
            sb.append("displays ").append(scrcpyDisplays()).append('\n');
            List<Info> list = new ArrayList<>();
            for (Object t : tasks()) list.add(info(t));
            for (Info i : list) {
                sb.append(i.id).append(" d=").append(i.display).append(" mode=").append(i.mode)
                        .append(" type=").append(i.type).append(" vis=").append(i.visibleTypes)
                        .append(' ').append(i.bounds).append(' ').append(i.pkg).append('\n');
            }
        } catch (Throwable t) {
            sb.append("error ").append(t).append('\n');
        }
        return sb.toString();
    }
}
