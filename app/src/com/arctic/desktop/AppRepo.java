package com.arctic.desktop;

import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.content.pm.ResolveInfo;
import android.content.res.Resources;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.drawable.BitmapDrawable;
import android.graphics.drawable.Drawable;
import android.os.Handler;
import android.os.Looper;
import android.util.Log;

import java.text.Collator;
import java.util.ArrayList;
import java.util.Collections;
import java.util.List;
import java.util.Locale;
import java.util.concurrent.CopyOnWriteArrayList;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

/** Launchable apps with pre-rendered icons. */
final class AppRepo {
    interface Listener {
        void onAppsChanged();
    }

    static final class AppEntry {
        final ComponentName cn;
        final String label;
        final String lower;
        final Bitmap icon;

        AppEntry(ComponentName cn, String label, Bitmap icon) {
            this.cn = cn;
            this.label = label;
            this.lower = label.toLowerCase(Locale.ROOT);
            this.icon = icon;
        }

        Drawable icon(Resources r) {
            return new BitmapDrawable(r, icon);
        }

        String flat() {
            return cn.flattenToShortString();
        }

        String pkg() {
            return cn.getPackageName();
        }
    }

    private static final int ICON_PX = 144;
    private static AppRepo inst;

    static synchronized AppRepo get(Context c) {
        if (inst == null) inst = new AppRepo(c.getApplicationContext());
        return inst;
    }

    private final Context app;
    private final Handler main = new Handler(Looper.getMainLooper());
    private final ExecutorService ex = Executors.newSingleThreadExecutor();
    private final List<Listener> listeners = new CopyOnWriteArrayList<>();
    private volatile List<AppEntry> apps = Collections.emptyList();

    private AppRepo(Context app) {
        this.app = app;
    }

    void addListener(Listener l) {
        listeners.add(l);
    }

    void removeListener(Listener l) {
        listeners.remove(l);
    }

    List<AppEntry> apps() {
        return apps;
    }

    AppEntry byPackage(String pkg) {
        for (AppEntry e : apps) if (e.pkg().equals(pkg)) return e;
        return null;
    }

    AppEntry byFlat(String flat) {
        for (AppEntry e : apps) if (e.flat().equals(flat)) return e;
        return null;
    }

    AppEntry byLabel(String label) {
        for (AppEntry e : apps) if (e.label.equalsIgnoreCase(label)) return e;
        return null;
    }

    void reload() {
        ex.execute(() -> {
            List<AppEntry> l;
            try {
                l = load();
            } catch (Exception e) {
                Log.w(App.TAG, "app list", e);
                return;
            }
            main.post(() -> {
                apps = l;
                for (Listener x : listeners) x.onAppsChanged();
            });
        });
    }

    private List<AppEntry> load() {
        PackageManager pm = app.getPackageManager();
        Intent i = new Intent(Intent.ACTION_MAIN).addCategory(Intent.CATEGORY_LAUNCHER);
        @SuppressWarnings("deprecation")
        List<ResolveInfo> ris = pm.queryIntentActivities(i, 0);
        List<AppEntry> out = new ArrayList<>(ris.size());
        for (ResolveInfo ri : ris) {
            ComponentName cn = new ComponentName(ri.activityInfo.packageName, ri.activityInfo.name);
            String label = String.valueOf(ri.loadLabel(pm));
            out.add(new AppEntry(cn, label, render(ri.loadIcon(pm))));
        }
        Collator col = Collator.getInstance();
        out.sort((a, b) -> col.compare(a.label, b.label));
        return out;
    }

    private static Bitmap render(Drawable d) {
        Bitmap b = Bitmap.createBitmap(ICON_PX, ICON_PX, Bitmap.Config.ARGB_8888);
        Canvas c = new Canvas(b);
        d.setBounds(0, 0, ICON_PX, ICON_PX);
        d.draw(c);
        return b;
    }
}
