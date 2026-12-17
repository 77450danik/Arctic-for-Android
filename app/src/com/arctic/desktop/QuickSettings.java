package com.arctic.desktop;

import android.accessibilityservice.AccessibilityService;
import android.app.NotificationManager;
import android.bluetooth.BluetoothAdapter;
import android.bluetooth.BluetoothManager;
import android.content.Context;
import android.content.Intent;
import android.content.res.ColorStateList;
import android.graphics.PixelFormat;
import android.graphics.Typeface;
import android.hardware.camera2.CameraCharacteristics;
import android.hardware.camera2.CameraManager;
import android.media.AudioManager;
import android.net.Uri;
import android.os.Handler;
import android.os.Looper;
import android.os.SystemClock;
import android.provider.Settings;
import android.text.format.DateFormat;
import android.util.Log;
import android.view.Gravity;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewGroup;
import android.view.WindowManager;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.SeekBar;
import android.widget.TextView;

import java.util.Date;
import java.util.Locale;

/** Tray bubble: toggles, volume and brightness, date and battery, lock and settings. */
final class QuickSettings {
    private static final int TILE_ON = 0xFFA8C7FA;
    private static final int TILE_ON_FG = 0xFF062E6F;
    private static final int TILE_OFF = 0x26FFFFFF;

    private final DesktopSession s;
    private final Context c;
    private final Handler h = new Handler(Looper.getMainLooper());
    private LinearLayout root;
    private boolean shown;
    private long hiddenAt;

    private Tile torchTile;
    private String torchId;
    private boolean torchOn;
    private CameraManager.TorchCallback torchCallback;

    private static final class Tile {
        LinearLayout v;
        ImageView icon;
        TextView title, sub;
    }

    QuickSettings(DesktopSession s) {
        this.s = s;
        this.c = s.ctx;
    }

    boolean isShown() {
        return shown;
    }

    void toggle() {
        if (shown) hide();
        // A click on the tray first arrives as an outside touch that closes the panel.
        else if (SystemClock.uptimeMillis() - hiddenAt > 300) show();
    }

    void hide() {
        if (!shown) return;
        shown = false;
        hiddenAt = SystemClock.uptimeMillis();
        if (torchCallback != null) {
            try {
                c.getSystemService(CameraManager.class).unregisterTorchCallback(torchCallback);
            } catch (Exception ignored) {
            }
            torchCallback = null;
        }
        try {
            s.wm.removeViewImmediate(root);
        } catch (Exception ignored) {
        }
    }

    void show() {
        if (shown) return;
        root = new LinearLayout(c);
        root.setOrientation(LinearLayout.VERTICAL);
        Ui.frosted(root, Ui.PANEL_GLASS, Ui.PANEL, s.dp(24), s.dp(48));
        int p = s.dp(14);
        root.setPadding(p, p, p, s.dp(10));
        root.setOnTouchListener((v, e) -> {
            if (e.getActionMasked() == MotionEvent.ACTION_OUTSIDE) {
                hide();
                return true;
            }
            return false;
        });
        build();

        WindowManager.LayoutParams lp = new WindowManager.LayoutParams(
                s.dp(380), ViewGroup.LayoutParams.WRAP_CONTENT,
                WindowManager.LayoutParams.TYPE_ACCESSIBILITY_OVERLAY,
                WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE
                        | WindowManager.LayoutParams.FLAG_NOT_TOUCH_MODAL
                        | WindowManager.LayoutParams.FLAG_WATCH_OUTSIDE_TOUCH
                        | WindowManager.LayoutParams.FLAG_LAYOUT_IN_SCREEN,
                PixelFormat.TRANSLUCENT);
        lp.gravity = Gravity.BOTTOM | Gravity.END;
        lp.x = s.dp(8);
        lp.y = s.shelfHeight() + s.dp(8);
        lp.setTitle("ArcticQuickSettings");
        try {
            s.wm.addView(root, lp);
            shown = true;
        } catch (Exception e) {
            Log.w(App.TAG, "quick settings", e);
        }
    }

    // ---- content ----

    private void build() {
        Shelf shelf = s.shelf();

        // Toggles
        boolean wifiOn = shelf.wifiEnabled();
        String wifiSub = shelf.wifiConnected ? "Підключено" : wifiOn ? "Не підключено" : "Вимкнено";
        Tile wifi = tile(R.drawable.ic_wifi, "Wi-Fi", wifiSub, wifiOn || shelf.wifiConnected,
                v -> openSettings(new Intent(Settings.ACTION_WIFI_SETTINGS)));

        boolean btOn = bluetoothOn();
        Tile bt = tile(R.drawable.ic_bluetooth, "Bluetooth", btOn ? "Увімкнено" : "Вимкнено", btOn,
                v -> openSettings(new Intent(Settings.ACTION_BLUETOOTH_SETTINGS)));

        NotificationManager nm = c.getSystemService(NotificationManager.class);
        boolean dndOn = nm.getCurrentInterruptionFilter() > NotificationManager.INTERRUPTION_FILTER_ALL;
        Tile[] dnd = new Tile[1];
        dnd[0] = tile(R.drawable.ic_dnd, "Не турбувати", dndOn ? "Увімкнено" : "Вимкнено", dndOn, v -> {
            if (!nm.isNotificationPolicyAccessGranted()) {
                openSettings(new Intent(Settings.ACTION_NOTIFICATION_POLICY_ACCESS_SETTINGS));
                return;
            }
            boolean on = nm.getCurrentInterruptionFilter() > NotificationManager.INTERRUPTION_FILTER_ALL;
            nm.setInterruptionFilter(on ? NotificationManager.INTERRUPTION_FILTER_ALL
                    : NotificationManager.INTERRUPTION_FILTER_PRIORITY);
            setTile(dnd[0], !on, !on ? "Увімкнено" : "Вимкнено");
        });

        torchId = findTorch();
        torchTile = tile(R.drawable.ic_flashlight, "Ліхтарик", "Вимкнено", false, v -> {
            if (torchId == null) return;
            try {
                c.getSystemService(CameraManager.class).setTorchMode(torchId, !torchOn);
            } catch (Exception e) {
                Log.w(App.TAG, "torch", e);
            }
        });
        if (torchId == null) torchTile.v.setAlpha(0.4f);
        else watchTorch();

        root.addView(row(wifi.v, bt.v));
        root.addView(row(dnd[0].v, torchTile.v));

        // Sliders
        AudioManager am = c.getSystemService(AudioManager.class);
        root.addView(slider(R.drawable.ic_volume, am.getStreamMaxVolume(AudioManager.STREAM_MUSIC),
                am.getStreamVolume(AudioManager.STREAM_MUSIC), true,
                value -> am.setStreamVolume(AudioManager.STREAM_MUSIC, value, 0), null));

        boolean canWrite = Settings.System.canWrite(c);
        int bright = Settings.System.getInt(c.getContentResolver(), Settings.System.SCREEN_BRIGHTNESS, 128);
        root.addView(slider(R.drawable.ic_brightness, 255, bright, canWrite, value -> {
            Settings.System.putInt(c.getContentResolver(), Settings.System.SCREEN_BRIGHTNESS_MODE,
                    Settings.System.SCREEN_BRIGHTNESS_MODE_MANUAL);
            Settings.System.putInt(c.getContentResolver(), Settings.System.SCREEN_BRIGHTNESS, Math.max(1, value));
        }, canWrite ? null : v -> openSettings(new Intent(Settings.ACTION_MANAGE_WRITE_SETTINGS,
                Uri.parse("package:" + c.getPackageName())))));

        // Date, battery, actions
        LinearLayout bottom = new LinearLayout(c);
        bottom.setGravity(Gravity.CENTER_VERTICAL);
        bottom.setPadding(s.dp(6), s.dp(8), 0, 0);
        LinearLayout info = new LinearLayout(c);
        info.setOrientation(LinearLayout.VERTICAL);
        String pattern = DateFormat.getBestDateTimePattern(Locale.getDefault(), "EEEEdMMMM");
        TextView date = Ui.text(c, DateFormat.format(pattern, new Date()), 13, Ui.TEXT);
        info.addView(date);
        if (shelf.batteryPct >= 0) {
            String bat = shelf.batteryPct + "%" + (shelf.charging ? " · заряджається" : "");
            TextView bt2 = Ui.text(c, bat, 12, shelf.charging ? Ui.GREEN : shelf.batteryPct <= 15 ? Ui.RED : Ui.SUB);
            bt2.setPadding(0, s.dp(4), 0, 0);
            info.addView(bt2);
        }
        bottom.addView(info, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f));
        bottom.addView(action(R.drawable.ic_lock, "Заблокувати телефон", v -> {
            hide();
            s.svc.performGlobalAction(AccessibilityService.GLOBAL_ACTION_LOCK_SCREEN);
        }));
        bottom.addView(action(R.drawable.ic_settings, "Налаштування",
                v -> openSettings(new Intent(Settings.ACTION_SETTINGS))));
        root.addView(bottom);
    }

    private void openSettings(Intent i) {
        hide();
        s.launchIntent(i);
    }

    private boolean bluetoothOn() {
        try {
            BluetoothAdapter a = c.getSystemService(BluetoothManager.class).getAdapter();
            return a != null && a.isEnabled();
        } catch (Exception e) {
            return false;
        }
    }

    private String findTorch() {
        try {
            CameraManager cm = c.getSystemService(CameraManager.class);
            for (String id : cm.getCameraIdList()) {
                CameraCharacteristics ch = cm.getCameraCharacteristics(id);
                Boolean flash = ch.get(CameraCharacteristics.FLASH_INFO_AVAILABLE);
                Integer facing = ch.get(CameraCharacteristics.LENS_FACING);
                if (Boolean.TRUE.equals(flash) && facing != null && facing == CameraCharacteristics.LENS_FACING_BACK) {
                    return id;
                }
            }
        } catch (Exception e) {
            Log.w(App.TAG, "camera list", e);
        }
        return null;
    }

    private void watchTorch() {
        torchCallback = new CameraManager.TorchCallback() {
            @Override
            public void onTorchModeChanged(String id, boolean enabled) {
                if (!id.equals(torchId)) return;
                torchOn = enabled;
                if (torchTile != null) setTile(torchTile, enabled, enabled ? "Увімкнено" : "Вимкнено");
            }
        };
        try {
            c.getSystemService(CameraManager.class).registerTorchCallback(torchCallback, h);
        } catch (Exception e) {
            torchCallback = null;
        }
    }

    // ---- views ----

    private LinearLayout row(View a, View b) {
        LinearLayout r = new LinearLayout(c);
        r.setOrientation(LinearLayout.HORIZONTAL);
        LinearLayout.LayoutParams la = new LinearLayout.LayoutParams(0, s.dp(60), 1f);
        LinearLayout.LayoutParams lb = new LinearLayout.LayoutParams(0, s.dp(60), 1f);
        la.rightMargin = s.dp(4);
        lb.leftMargin = s.dp(4);
        r.addView(a, la);
        r.addView(b, lb);
        LinearLayout.LayoutParams rl = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT);
        rl.bottomMargin = s.dp(8);
        r.setLayoutParams(rl);
        return r;
    }

    private Tile tile(int icon, String title, String sub, boolean on, View.OnClickListener click) {
        Tile t = new Tile();
        t.v = new LinearLayout(c);
        t.v.setOrientation(LinearLayout.HORIZONTAL);
        t.v.setGravity(Gravity.CENTER_VERTICAL);
        t.v.setPadding(s.dp(16), 0, s.dp(12), 0);
        t.v.setOnClickListener(click);
        t.icon = new ImageView(c);
        t.icon.setImageResource(icon);
        t.v.addView(t.icon, new LinearLayout.LayoutParams(s.dp(20), s.dp(20)));
        LinearLayout texts = new LinearLayout(c);
        texts.setOrientation(LinearLayout.VERTICAL);
        texts.setPadding(s.dp(12), 0, 0, 0);
        t.title = Ui.text(c, title, 13, Ui.TEXT);
        t.title.setTypeface(Typeface.create("sans-serif-medium", Typeface.NORMAL));
        t.sub = Ui.text(c, sub, 12, Ui.SUB);
        t.sub.setPadding(0, s.dp(3), 0, 0);
        texts.addView(t.title);
        texts.addView(t.sub);
        t.v.addView(texts, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f));
        setTile(t, on, sub);
        return t;
    }

    private void setTile(Tile t, boolean on, String sub) {
        t.v.setBackground(Ui.pressable(on ? TILE_ON : TILE_OFF, s.dp(30)));
        int fg = on ? TILE_ON_FG : Ui.TEXT;
        t.icon.setImageTintList(ColorStateList.valueOf(fg));
        t.title.setTextColor(fg);
        t.sub.setTextColor(on ? 0xCC062E6F : Ui.SUB);
        t.sub.setText(sub);
    }

    private interface IntSink {
        void accept(int v);
    }

    private View slider(int icon, int max, int value, boolean enabled, IntSink onChange, View.OnClickListener disabledClick) {
        LinearLayout r = new LinearLayout(c);
        r.setGravity(Gravity.CENTER_VERTICAL);
        r.setPadding(s.dp(10), 0, 0, 0);
        r.setMinimumHeight(s.dp(44));
        ImageView iv = Ui.icon(c, icon, Ui.TEXT);
        r.addView(iv, new LinearLayout.LayoutParams(s.dp(20), s.dp(20)));
        SeekBar sb = new SeekBar(c);
        sb.setMax(max);
        sb.setProgress(value);
        sb.setEnabled(enabled);
        sb.setProgressTintList(ColorStateList.valueOf(Ui.ACCENT));
        sb.setThumbTintList(ColorStateList.valueOf(Ui.ACCENT));
        sb.setProgressBackgroundTintList(ColorStateList.valueOf(0x55FFFFFF));
        sb.setOnSeekBarChangeListener(new SeekBar.OnSeekBarChangeListener() {
            @Override
            public void onProgressChanged(SeekBar seekBar, int progress, boolean fromUser) {
                if (!fromUser) return;
                try {
                    onChange.accept(progress);
                } catch (Exception e) {
                    Log.w(App.TAG, "slider", e);
                }
            }

            @Override
            public void onStartTrackingTouch(SeekBar seekBar) {
            }

            @Override
            public void onStopTrackingTouch(SeekBar seekBar) {
            }
        });
        r.addView(sb, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f));
        if (!enabled && disabledClick != null) {
            r.setAlpha(0.5f);
            r.setOnClickListener(disabledClick);
        }
        return r;
    }

    private View action(int icon, String tip, View.OnClickListener click) {
        ImageView v = Ui.icon(c, icon, Ui.TEXT);
        int p = s.dp(10);
        v.setPadding(p, p, p, p);
        v.setBackground(Ui.pressable(TILE_OFF, s.dp(20)));
        v.setTooltipText(tip);
        v.setOnClickListener(click);
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(s.dp(40), s.dp(40));
        lp.leftMargin = s.dp(8);
        v.setLayoutParams(lp);
        return v;
    }
}
