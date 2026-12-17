package com.arctic.desktop;

import android.app.ActivityManager;
import android.content.Context;
import android.content.Intent;
import android.graphics.PixelFormat;
import android.graphics.Rect;
import android.net.Uri;
import android.os.Handler;
import android.os.Looper;
import android.os.SystemClock;
import android.provider.Settings;
import android.util.Log;
import android.view.ContextThemeWrapper;
import android.view.Display;
import android.view.Gravity;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewGroup;
import android.view.WindowManager;
import android.view.accessibility.AccessibilityNodeInfo;
import android.view.accessibility.AccessibilityWindowInfo;
import android.widget.LinearLayout;
import android.widget.TextView;

import java.util.ArrayList;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.Set;

/** Everything Arctic Desktop shows on one scrcpy display. */
final class DesktopSession implements AppRepo.Listener {
    static final class MenuItem {
        final String label;
        final Runnable run;

        MenuItem(String label, Runnable run) {
            this.label = label;
            this.run = run;
        }
    }

    final DesktopService svc;
    final int displayId;
    final Context ctx;
    final WindowManager wm;
    private final Handler h = new Handler(Looper.getMainLooper());

    private Shelf shelf;
    private LauncherPanel launcher;
    private QuickSettings quick;
    private View menu;
    private Set<String> homePkgs;
    private boolean alive = true;
    private int cascade;
    private long desktopLaunchedAt;
    private long desktopRaisedAt;

    /** Package -> focused, in the order the apps were first seen. */
    private final LinkedHashMap<String, Boolean> running = new LinkedHashMap<>();
    /** Visible app windows from accessibility: package -> focused. */
    private LinkedHashMap<String, Boolean> visibleApps = new LinkedHashMap<>();
    /** All app tasks on the display from the shell helper, null without it: package -> task id. */
    private LinkedHashMap<String, Integer> helperTasks;
    private final java.util.concurrent.ExecutorService io = java.util.concurrent.Executors.newSingleThreadExecutor();
    private final Runnable pollTasks = new Runnable() {
        @Override
        public void run() {
            requestTasks();
            h.postDelayed(this, 1500);
        }
    };

    DesktopSession(DesktopService svc, Display d) {
        this.svc = svc;
        this.displayId = d.getDisplayId();
        Context wc = svc.createDisplayContext(d)
                .createWindowContext(WindowManager.LayoutParams.TYPE_ACCESSIBILITY_OVERLAY, null);
        ctx = new ContextThemeWrapper(wc, R.style.Arctic);
        wm = wc.getSystemService(WindowManager.class);
    }

    void start() {
        homePkgs = Launch.homePackages(svc);
        shelf = new Shelf(this);
        shelf.attach();
        launcher = new LauncherPanel(this);
        quick = new QuickSettings(this);
        AppRepo.get(svc).addListener(this);
        // Let the system put its own secondary home on the display first, then cover it.
        // The launcher script switches the display to free-form right after it appears.
        h.postDelayed(this::launchDesktop, 1500);
        h.postDelayed(pollTasks, 2000);
    }

    void destroy() {
        alive = false;
        h.removeCallbacksAndMessages(null);
        AppRepo.get(svc).removeListener(this);
        hideMenu();
        if (launcher != null) launcher.hide();
        if (quick != null) quick.hide();
        if (shelf != null) shelf.detach();
        io.shutdownNow();
        DesktopActivity a = DesktopActivity.forDisplay(displayId);
        if (a != null) a.finish();
    }

    int dp(float v) {
        return Ui.dp(ctx, v);
    }

    Rect bounds() {
        return wm.getMaximumWindowMetrics().getBounds();
    }

    Shelf shelf() {
        return shelf;
    }

    int shelfHeight() {
        return dp(Shelf.HEIGHT_DP);
    }

    Map<String, Boolean> running() {
        return running;
    }

    void onDisplayChanged() {
        if (launcher != null && launcher.isShown()) launcher.hide();
        hideMenu();
    }

    @Override
    public void onAppsChanged() {
        if (!alive) return;
        shelf.refresh();
        launcher.onAppsChanged();
    }

    // ---- desktop activity ----

    private void launchDesktop() {
        if (!alive) return;
        if (DesktopActivity.forDisplay(displayId) != null) {
            raiseDesktop();
            return;
        }
        long now = SystemClock.uptimeMillis();
        if (now - desktopLaunchedAt < 2000) return;
        desktopLaunchedAt = now;
        Launch.desktop(svc, displayId);
    }

    private int relaunches;

    /**
     * The display was switched to free-form after the desktop started, and the desktop
     * inherited that and became a window. Started again now, its full-screen request
     * differs from the display mode and is kept.
     */
    void desktopInWindow(DesktopActivity a) {
        if (!alive || relaunches >= 3) return;
        relaunches++;
        h.postDelayed(() -> {
            if (!alive) return;
            desktopLaunchedAt = SystemClock.uptimeMillis();
            Launch.desktop(svc, displayId);
            a.finish();
        }, 300);
    }

    /** Puts the desktop above the system launcher; that also hides the open windows. */
    void raiseDesktop() {
        DesktopActivity a = DesktopActivity.forDisplay(displayId);
        if (a == null) {
            launchDesktop();
            return;
        }
        try {
            svc.getSystemService(ActivityManager.class).moveTaskToFront(a.getTaskId(), 0);
        } catch (Exception e) {
            Log.w(App.TAG, "moveTaskToFront", e);
        }
    }

    // ---- windows on the display ----

    void onWindows(List<AccessibilityWindowInfo> ws) {
        if (!alive) return;
        LinkedHashMap<String, Boolean> now = new LinkedHashMap<>();
        boolean homeVisible = false, desktopVisible = false, topSeen = false, fullscreenApp = false, maximized = false;
        AppRepo repo = AppRepo.get(svc);
        Rect display = bounds();
        Rect r = new Rect();
        for (AccessibilityWindowInfo w : ws) {
            if (w.getType() != AccessibilityWindowInfo.TYPE_APPLICATION) continue;
            String pkg = null;
            AccessibilityNodeInfo root = w.getRoot();
            if (root != null && root.getPackageName() != null) pkg = root.getPackageName().toString();
            if (pkg == null && w.getTitle() != null) {
                AppRepo.AppEntry e = repo.byLabel(w.getTitle().toString());
                if (e != null) pkg = e.pkg();
            }
            if (pkg == null) continue;
            // SystemUI puts short-lived windows (task snapshots during transitions) here.
            if (pkg.equals("com.android.systemui")) continue;
            if (!topSeen) {
                // Windows come top first. An app over the whole display is full screen:
                // the shelf steps aside, as on ChromeOS.
                topSeen = true;
                w.getBoundsInScreen(r);
                fullscreenApp = !pkg.equals(svc.getPackageName()) && r.equals(display);
            }
            if (pkg.equals(svc.getPackageName())) {
                desktopVisible = true;
                continue;
            }
            if (homePkgs.contains(pkg)) {
                homeVisible = true;
                continue;
            }
            w.getBoundsInScreen(r);
            if (r.left == display.left && r.top == display.top && r.right == display.right
                    && r.bottom == display.bottom - shelfHeight()) maximized = true;
            boolean focused = w.isFocused() || w.isActive();
            Boolean prev = now.get(pkg);
            now.put(pkg, (prev != null && prev) || focused);
        }

        shelf.setHidden(fullscreenApp);
        shelf.setSquare(maximized);

        visibleApps = now;
        applyRunning();
        requestTasks();

        // The system secondary launcher covers the desktop (Home pressed): put the desktop back,
        // but only if that is still so a moment later, not in the middle of a transition.
        boolean covered = homeVisible && !desktopVisible;
        if (!covered) {
            h.removeCallbacks(coverCheck);
            coverPending = false;
        } else if (!coverPending) {
            coverPending = true;
            h.postDelayed(coverCheck, 700);
        }
        lastCovered = covered;
    }

    private boolean coverPending, lastCovered;
    private final Runnable coverCheck = () -> {
        coverPending = false;
        if (!alive || !lastCovered) return;
        long t = SystemClock.uptimeMillis();
        if (t - desktopRaisedAt < 1500) return;
        desktopRaisedAt = t;
        raiseDesktop();
    };

    /**
     * Shelf apps: every task on the display when the shell helper runs (minimized windows
     * included, as on ChromeOS), else the visible windows. Focus comes from accessibility.
     */
    private void applyRunning() {
        LinkedHashMap<String, Boolean> now = new LinkedHashMap<>();
        if (helperTasks != null) {
            for (String p : helperTasks.keySet()) now.put(p, Boolean.TRUE.equals(visibleApps.get(p)));
            for (Map.Entry<String, Boolean> e : visibleApps.entrySet()) now.putIfAbsent(e.getKey(), e.getValue());
        } else {
            now.putAll(visibleApps);
        }
        // Keep first-seen order so shelf icons do not jump around.
        LinkedHashMap<String, Boolean> merged = new LinkedHashMap<>();
        for (String p : running.keySet()) if (now.containsKey(p)) merged.put(p, now.get(p));
        for (Map.Entry<String, Boolean> e : now.entrySet()) merged.putIfAbsent(e.getKey(), e.getValue());
        if (!merged.equals(running)) {
            running.clear();
            running.putAll(merged);
            shelf.refresh();
        }
    }

    private void requestTasks() {
        if (!alive) return;
        int display = displayId;
        try {
            io.execute(() -> {
                String reply = Helper.call("list " + display);
                LinkedHashMap<String, Integer> tasks = null;
                if (reply != null) {
                    tasks = new LinkedHashMap<>();
                    for (String line : reply.split("\n")) {
                        String[] p = line.trim().split(" ");
                        if (p.length < 2) continue;
                        try {
                            tasks.putIfAbsent(p[1], Integer.parseInt(p[0]));
                        } catch (NumberFormatException ignored) {
                        }
                    }
                }
                LinkedHashMap<String, Integer> result = tasks;
                h.post(() -> {
                    if (!alive) return;
                    helperTasks = result;
                    applyRunning();
                });
            });
        } catch (java.util.concurrent.RejectedExecutionException ignored) {
        }
    }

    /** Shelf icon click, as on ChromeOS: the focused window minimizes, any other comes up. */
    void shelfClick(AppRepo.AppEntry e) {
        Integer task = helperTasks == null ? null : helperTasks.get(e.pkg());
        if (Boolean.TRUE.equals(running.get(e.pkg())) && task != null) {
            hideTransient();
            io.execute(() -> {
                Helper.call("minimize " + task);
                h.postDelayed(this::requestTasks, 300);
            });
            return;
        }
        launch(e);
    }

    // ---- launching ----

    private Rect nextBounds() {
        Rect d = bounds();
        int usableH = d.height() - shelfHeight();
        int w = Math.min((int) (d.width() * 0.62f), dp(1100));
        int h = Math.min((int) (usableH * 0.78f), dp(820));
        int step = dp(32);
        int off = step * (cascade++ % 6) - step * 2;
        int l = Math.max(dp(8), (d.width() - w) / 2 + off);
        int t = Math.max(dp(8), (usableH - h) / 2 + off);
        l = Math.min(l, d.width() - w - dp(8));
        t = Math.min(t, usableH - h - dp(8));
        return new Rect(l, t, l + w, t + h);
    }

    void launch(AppRepo.AppEntry e) {
        hideTransient();
        Prefs.addRecent(svc, e.flat());
        // Already open: bring that window back as it was, not a new one at a new size.
        Integer task = helperTasks == null ? null : helperTasks.get(e.pkg());
        if (task != null) {
            io.execute(() -> {
                if (Helper.call("front " + task) == null) h.post(() -> startApp(e));
                else h.postDelayed(this::requestTasks, 300);
            });
            return;
        }
        startApp(e);
    }

    private void startApp(AppRepo.AppEntry e) {
        Intent i = new Intent(Intent.ACTION_MAIN)
                .addCategory(Intent.CATEGORY_LAUNCHER)
                .setComponent(e.cn)
                .addFlags(Intent.FLAG_ACTIVITY_RESET_TASK_IF_NEEDED);
        Launch.start(svc, i, displayId, nextBounds(), Launch.WM_FREEFORM);
    }

    void launchIntent(Intent i) {
        hideTransient();
        Launch.start(svc, i, displayId, nextBounds(), Launch.WM_FREEFORM);
    }

    // ---- transient overlays ----

    void toggleLauncher() {
        if (!alive) return;
        svc.touched(this);
        hideMenu();
        quick.hide();
        launcher.toggle();
    }

    void toggleQuick() {
        if (!alive) return;
        svc.touched(this);
        hideMenu();
        launcher.hide();
        quick.toggle();
    }

    void hideTransient() {
        hideMenu();
        if (launcher != null) launcher.hide();
        if (quick != null) quick.hide();
    }

    void hideMenu() {
        if (menu == null) return;
        try {
            wm.removeViewImmediate(menu);
        } catch (Exception ignored) {
        }
        menu = null;
    }

    /** Pop-up menu at (x, y) in display coordinates; above = grow upwards from y. */
    void showMenu(int x, int y, boolean above, List<MenuItem> items) {
        hideMenu();
        LinearLayout box = new LinearLayout(ctx);
        box.setOrientation(LinearLayout.VERTICAL);
        Ui.frosted(box, Ui.MENU_GLASS, Ui.MENU, dp(12), dp(32));
        box.setPadding(dp(6), dp(6), dp(6), dp(6));
        for (MenuItem it : items) {
            TextView tv = Ui.text(ctx, it.label, 14, Ui.TEXT);
            tv.setMinWidth(dp(200));
            tv.setPadding(dp(14), dp(10), dp(14), dp(10));
            tv.setBackground(Ui.pressable(0, dp(8)));
            tv.setOnClickListener(v -> {
                hideMenu();
                it.run.run();
            });
            box.addView(tv, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT,
                    ViewGroup.LayoutParams.WRAP_CONTENT));
        }
        box.setOnTouchListener((v, e) -> {
            if (e.getActionMasked() == MotionEvent.ACTION_OUTSIDE) {
                hideMenu();
                return true;
            }
            return false;
        });
        box.measure(View.MeasureSpec.UNSPECIFIED, View.MeasureSpec.UNSPECIFIED);
        int mw = box.getMeasuredWidth(), mh = box.getMeasuredHeight();
        Rect b = bounds();
        int px = Math.max(dp(8), Math.min(x, b.width() - mw - dp(8)));
        int py = above ? y - mh : y;
        py = Math.max(dp(8), Math.min(py, b.height() - mh - dp(8)));

        WindowManager.LayoutParams lp = new WindowManager.LayoutParams(
                ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT,
                WindowManager.LayoutParams.TYPE_ACCESSIBILITY_OVERLAY,
                WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE
                        | WindowManager.LayoutParams.FLAG_NOT_TOUCH_MODAL
                        | WindowManager.LayoutParams.FLAG_WATCH_OUTSIDE_TOUCH
                        | WindowManager.LayoutParams.FLAG_LAYOUT_IN_SCREEN
                        | WindowManager.LayoutParams.FLAG_LAYOUT_NO_LIMITS,
                PixelFormat.TRANSLUCENT);
        lp.gravity = Gravity.TOP | Gravity.START;
        lp.x = px;
        lp.y = py;
        lp.setFitInsetsTypes(0);
        lp.setTitle("ArcticMenu");
        try {
            wm.addView(box, lp);
            menu = box;
        } catch (Exception e) {
            Log.w(App.TAG, "menu", e);
        }
    }

    void showAppMenu(View anchor, AppRepo.AppEntry e, boolean fromShelf) {
        svc.touched(this);
        boolean isRunning = running.containsKey(e.pkg());
        boolean pinned = Prefs.isPinned(svc, e.flat());
        List<MenuItem> l = new ArrayList<>();
        l.add(new MenuItem(isRunning ? "Перейти" : "Відкрити", () -> launch(e)));
        l.add(new MenuItem(pinned ? "Відкріпити від панелі" : "Закріпити на панелі", () -> {
            Prefs.togglePin(svc, e.flat());
            shelf.refresh();
        }));
        l.add(new MenuItem("Про застосунок", () -> launchIntent(new Intent(
                Settings.ACTION_APPLICATION_DETAILS_SETTINGS, Uri.fromParts("package", e.pkg(), null)))));
        int[] loc = new int[2];
        anchor.getLocationOnScreen(loc);
        if (fromShelf) showMenu(loc[0], loc[1] - dp(6), true, l);
        else showMenu(loc[0] + anchor.getWidth() / 2, loc[1] + anchor.getHeight() - dp(8), false, l);
    }

    void showDesktopMenu(int x, int y) {
        svc.touched(this);
        List<MenuItem> l = new ArrayList<>();
        l.add(new MenuItem("Змінити шпалери", () ->
                launchIntent(new Intent(svc, WallpaperActivity.class))));
        if (Wallpaper.isCustom(svc)) {
            l.add(new MenuItem("Стандартні шпалери", () -> {
                Wallpaper.reset(svc);
                svc.sendBroadcast(new Intent(Wallpaper.ACTION_CHANGED).setPackage(svc.getPackageName()));
            }));
        }
        l.add(new MenuItem("Налаштування Arctic", () ->
                launchIntent(new Intent(svc, MainActivity.class))));
        showMenu(x, y, false, l);
    }
}
