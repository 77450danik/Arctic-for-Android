package com.arctic.desktop;

import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.graphics.PixelFormat;
import android.net.ConnectivityManager;
import android.net.Network;
import android.net.NetworkCapabilities;
import android.net.wifi.WifiManager;
import android.os.BatteryManager;
import android.os.Handler;
import android.os.Looper;
import android.text.format.DateFormat;
import android.util.Log;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.view.WindowManager;
import android.widget.FrameLayout;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.TextView;

import java.util.ArrayList;
import java.util.Date;
import java.util.List;
import java.util.Map;

/** Bottom panel: launcher button, pinned and running apps, and the status tray. */
final class Shelf {
    // Sizes from ChromeOS (ash/shelf/shelf_config.cc, clamshell): shelf 48 dp, full width at
    // the bottom edge; app buttons 48 dp with 36 dp icons, 8 dp apart; controls 36 dp.
    static final int HEIGHT_DP = 48;
    private static final int BUTTON_DP = 48, ICON_DP = 36, SPACING_DP = 8, CONTROL_DP = 36;
    private static final int BLUR_DP = 30;
    private static final int SIDE_BG = 0x1FFFFFFF;

    private final DesktopSession s;
    private final Context c;
    private final Handler h = new Handler(Looper.getMainLooper());
    private FrameLayout root;
    private LinearLayout apps;
    private View tray;
    private ImageView wifiIcon;
    private BatteryIcon batteryIcon;
    private TextView clock;
    private BroadcastReceiver batteryReceiver;
    private ConnectivityManager.NetworkCallback netCallback;
    private WindowManager.LayoutParams lp;
    private boolean hidden;

    // Shared with the quick settings panel.
    int batteryPct = -1;
    boolean charging;
    boolean wifiConnected;

    private final Runnable tick = new Runnable() {
        @Override
        public void run() {
            clock.setText(DateFormat.getTimeFormat(c).format(new Date()));
            long now = System.currentTimeMillis();
            h.postDelayed(this, 60_000 - now % 60_000 + 50);
        }
    };

    Shelf(DesktopSession s) {
        this.s = s;
        this.c = s.ctx;
    }

    View tray() {
        return tray;
    }

    boolean wifiEnabled() {
        try {
            return c.getSystemService(WifiManager.class).isWifiEnabled();
        } catch (Exception e) {
            return wifiConnected;
        }
    }

    void attach() {
        // As ChromeOS (shelf_widget.cc): the two top corners are rounded with half the
        // shelf height, the bottom ones square; square at the top too while a window is
        // maximized (setSquare).
        root = new FrameLayout(c);
        FrameLayout bar = root;
        frost(false);

        ImageView btn = Ui.icon(c, R.drawable.ic_ring, Ui.TEXT);
        int pad = s.dp(8);
        btn.setPadding(pad, pad, pad, pad);
        btn.setBackground(Ui.pressable(SIDE_BG, s.dp(CONTROL_DP / 2f)));
        btn.setTooltipText("Пошук і застосунки");
        btn.setOnClickListener(v -> s.toggleLauncher());
        FrameLayout.LayoutParams blp = new FrameLayout.LayoutParams(s.dp(CONTROL_DP), s.dp(CONTROL_DP),
                Gravity.START | Gravity.CENTER_VERTICAL);
        blp.leftMargin = s.dp(SPACING_DP);
        bar.addView(btn, blp);

        apps = new LinearLayout(c);
        apps.setOrientation(LinearLayout.HORIZONTAL);
        apps.setGravity(Gravity.CENTER);
        bar.addView(apps, new FrameLayout.LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT,
                ViewGroup.LayoutParams.MATCH_PARENT, Gravity.CENTER));

        bar.addView(buildTray(), new FrameLayout.LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT,
                s.dp(CONTROL_DP), Gravity.END | Gravity.CENTER_VERTICAL) {{
            rightMargin = s.dp(SPACING_DP);
        }});

        lp = new WindowManager.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, s.shelfHeight(),
                WindowManager.LayoutParams.TYPE_ACCESSIBILITY_OVERLAY,
                WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE
                        | WindowManager.LayoutParams.FLAG_LAYOUT_IN_SCREEN
                        // The scrcpy display has its own power group, which would sleep
                        // on the screen timeout while the PC is still showing it.
                        | WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON,
                PixelFormat.TRANSLUCENT);
        lp.gravity = Gravity.BOTTOM;
        lp.setTitle("ArcticShelf");
        s.wm.addView(root, lp);

        batteryReceiver = new BroadcastReceiver() {
            @Override
            public void onReceive(Context ctx, Intent i) {
                int level = i.getIntExtra(BatteryManager.EXTRA_LEVEL, -1);
                int scale = i.getIntExtra(BatteryManager.EXTRA_SCALE, 100);
                int status = i.getIntExtra(BatteryManager.EXTRA_STATUS, 0);
                if (level < 0) return;
                batteryPct = Math.round(level * 100f / scale);
                charging = status == BatteryManager.BATTERY_STATUS_CHARGING
                        || status == BatteryManager.BATTERY_STATUS_FULL;
                updateTray();
            }
        };
        Ui.register(s.svc, batteryReceiver, new IntentFilter(Intent.ACTION_BATTERY_CHANGED), true);

        netCallback = new ConnectivityManager.NetworkCallback() {
            @Override
            public void onCapabilitiesChanged(Network n, NetworkCapabilities caps) {
                boolean w = caps.hasTransport(NetworkCapabilities.TRANSPORT_WIFI);
                h.post(() -> {
                    wifiConnected = w;
                    updateTray();
                });
            }

            @Override
            public void onLost(Network n) {
                h.post(() -> {
                    wifiConnected = false;
                    updateTray();
                });
            }
        };
        try {
            s.svc.getSystemService(ConnectivityManager.class).registerDefaultNetworkCallback(netCallback);
        } catch (Exception e) {
            Log.w(App.TAG, "network callback", e);
            netCallback = null;
        }
        tick.run();
        updateTray();
        refresh();
    }

    private View buildTray() {
        LinearLayout t = new LinearLayout(c);
        t.setOrientation(LinearLayout.HORIZONTAL);
        t.setGravity(Gravity.CENTER_VERTICAL);
        t.setPadding(s.dp(12), 0, s.dp(14), 0);
        t.setBackground(Ui.pressable(SIDE_BG, s.dp(CONTROL_DP / 2f)));
        t.setOnClickListener(v -> s.toggleQuick());

        wifiIcon = Ui.icon(c, R.drawable.ic_wifi, Ui.TEXT);
        t.addView(wifiIcon, new LinearLayout.LayoutParams(s.dp(17), s.dp(17)));
        batteryIcon = new BatteryIcon(s.dp(20));
        ImageView bi = new ImageView(c);
        bi.setImageDrawable(batteryIcon);
        LinearLayout.LayoutParams blp = new LinearLayout.LayoutParams(s.dp(20), s.dp(20));
        blp.leftMargin = s.dp(8);
        t.addView(bi, blp);
        clock = Ui.text(c, "", 14, Ui.TEXT);
        LinearLayout.LayoutParams clp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        clp.leftMargin = s.dp(10);
        t.addView(clock, clp);
        tray = t;
        return t;
    }

    int batteryColor() {
        return charging ? Ui.GREEN : batteryPct >= 0 && batteryPct <= 15 ? Ui.RED : Ui.TEXT;
    }

    private void updateTray() {
        if (root == null) return;
        boolean enabled = wifiEnabled();
        wifiIcon.setVisibility(enabled || wifiConnected ? View.VISIBLE : View.GONE);
        wifiIcon.setImageTintList(android.content.res.ColorStateList.valueOf(wifiConnected ? Ui.TEXT : Ui.SUB));
        batteryIcon.set(batteryPct < 0 ? 100 : batteryPct, batteryColor());
        tray.setTooltipText(batteryPct < 0 ? null : batteryPct + "%");
    }

    private boolean square;

    /** Square top corners while a window is maximized, as ChromeOS does. */
    void setSquare(boolean sq) {
        if (root == null || sq == square) return;
        square = sq;
        frost(true);
    }

    private void frost(boolean attached) {
        float r = square ? 0 : s.dp(HEIGHT_DP / 2f);
        Ui.frosted(root, Ui.SHELF_GLASS, Ui.SHELF, new float[]{r, r, 0, 0}, s.dp(BLUR_DP), attached);
    }

    /** Out of the way of a full-screen app: invisible and not touchable. */
    void setHidden(boolean hide) {
        if (root == null || hide == hidden) return;
        hidden = hide;
        root.setVisibility(hide ? View.INVISIBLE : View.VISIBLE);
        if (hide) lp.flags |= WindowManager.LayoutParams.FLAG_NOT_TOUCHABLE;
        else lp.flags &= ~WindowManager.LayoutParams.FLAG_NOT_TOUCHABLE;
        try {
            s.wm.updateViewLayout(root, lp);
        } catch (Exception e) {
            Log.w(App.TAG, "shelf hide", e);
        }
    }

    void detach() {
        h.removeCallbacksAndMessages(null);
        if (batteryReceiver != null) {
            try {
                s.svc.unregisterReceiver(batteryReceiver);
            } catch (Exception ignored) {
            }
            batteryReceiver = null;
        }
        if (netCallback != null) {
            try {
                s.svc.getSystemService(ConnectivityManager.class).unregisterNetworkCallback(netCallback);
            } catch (Exception ignored) {
            }
            netCallback = null;
        }
        if (root != null) {
            try {
                s.wm.removeViewImmediate(root);
            } catch (Exception e) {
                Log.w(App.TAG, "shelf remove", e);
            }
            root = null;
        }
    }

    void refresh() {
        if (root == null) return;
        AppRepo repo = AppRepo.get(c);
        Map<String, Boolean> running = s.running();
        List<AppRepo.AppEntry> items = new ArrayList<>();
        List<String> seenPkgs = new ArrayList<>();
        for (String flat : Prefs.pinned(c)) {
            AppRepo.AppEntry e = repo.byFlat(flat);
            if (e == null) continue;
            items.add(e);
            seenPkgs.add(e.pkg());
        }
        for (String pkg : running.keySet()) {
            if (seenPkgs.contains(pkg)) continue;
            AppRepo.AppEntry e = repo.byPackage(pkg);
            if (e == null) continue;
            items.add(e);
            seenPkgs.add(pkg);
        }

        apps.removeAllViews();
        int cell = s.dp(BUTTON_DP);
        for (AppRepo.AppEntry e : items) {
            Boolean focused = running.get(e.pkg());
            FrameLayout f = new FrameLayout(c);
            int bg = focused == null ? 0 : focused ? Ui.ACTIVE : Ui.RUNNING;
            f.setBackground(Ui.pressable(bg, s.dp(14)));
            ImageView iv = new ImageView(c);
            iv.setImageDrawable(e.icon(c.getResources()));
            f.addView(iv, new FrameLayout.LayoutParams(s.dp(ICON_DP), s.dp(ICON_DP), Gravity.CENTER));
            f.setTooltipText(e.label);
            f.setOnClickListener(v -> s.shelfClick(e));
            f.setOnLongClickListener(v -> {
                s.showAppMenu(v, e, true);
                return true;
            });
            f.setOnContextClickListener(v -> {
                s.showAppMenu(v, e, true);
                return true;
            });
            LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(cell, cell);
            lp.leftMargin = lp.rightMargin = s.dp(SPACING_DP / 2f);
            apps.addView(f, lp);
        }
    }
}
