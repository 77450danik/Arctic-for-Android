package com.arctic.desktop;

import android.content.Context;
import android.content.SharedPreferences;
import android.text.TextUtils;

import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;

final class Prefs {
    private static final String[] DEFAULT_PINNED = {
            "com.android.chrome",
            "com.google.android.apps.nbu.files",
            "com.google.android.documentsui",
            "com.google.android.youtube",
            "com.android.vending",
            "com.android.settings",
    };

    private Prefs() {}

    private static SharedPreferences sp(Context c) {
        return c.getApplicationContext().getSharedPreferences("arctic", Context.MODE_PRIVATE);
    }

    /** Flattened component names, in shelf order. */
    static List<String> pinned(Context c) {
        String s = sp(c).getString("pinned", null);
        if (s != null) {
            List<String> l = new ArrayList<>();
            for (String x : s.split(",")) if (!x.isEmpty()) l.add(x);
            return l;
        }
        // Not saved until the user changes it: the app list may not be loaded yet.
        List<String> l = new ArrayList<>();
        AppRepo repo = AppRepo.get(c);
        for (String pkg : DEFAULT_PINNED) {
            AppRepo.AppEntry e = repo.byPackage(pkg);
            if (e != null) l.add(e.flat());
        }
        return l;
    }

    static boolean isPinned(Context c, String flat) {
        return pinned(c).contains(flat);
    }

    static void togglePin(Context c, String flat) {
        List<String> l = pinned(c);
        if (!l.remove(flat)) l.add(flat);
        sp(c).edit().putString("pinned", TextUtils.join(",", l)).apply();
    }

    static List<String> defaults() {
        return Arrays.asList(DEFAULT_PINNED);
    }

    /** Last launched apps, newest first. */
    static List<String> recent(Context c) {
        List<String> l = new ArrayList<>();
        for (String x : sp(c).getString("recent", "").split(",")) if (!x.isEmpty()) l.add(x);
        return l;
    }

    static void addRecent(Context c, String flat) {
        List<String> l = recent(c);
        l.remove(flat);
        l.add(0, flat);
        while (l.size() > 10) l.remove(l.size() - 1);
        sp(c).edit().putString("recent", TextUtils.join(",", l)).apply();
    }
}
