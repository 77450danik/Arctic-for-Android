package com.arctic.desktop;

import android.app.ActivityOptions;
import android.content.Context;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.content.pm.ResolveInfo;
import android.graphics.Rect;
import android.util.Log;

import java.lang.reflect.Method;
import java.util.HashSet;
import java.util.List;
import java.util.Set;

final class Launch {
    static final int WM_FULLSCREEN = 1;
    static final int WM_FREEFORM = 5;

    private static Method setWindowingMode;

    private Launch() {}

    private static void windowingMode(ActivityOptions o, int mode) {
        try {
            if (setWindowingMode == null) {
                setWindowingMode = ActivityOptions.class.getMethod("setLaunchWindowingMode", int.class);
            }
            setWindowingMode.invoke(o, mode);
        } catch (Throwable t) {
            Log.w(App.TAG, "setLaunchWindowingMode", t);
        }
    }

    static boolean start(Context c, Intent i, int displayId, Rect bounds, int mode) {
        i.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        ActivityOptions o = ActivityOptions.makeBasic();
        o.setLaunchDisplayId(displayId);
        if (bounds != null) o.setLaunchBounds(bounds);
        if (mode != 0) windowingMode(o, mode);
        try {
            c.startActivity(i, o.toBundle());
            return true;
        } catch (Exception e) {
            Log.w(App.TAG, "start " + i, e);
            return false;
        }
    }

    static void desktop(Context c, int displayId) {
        Intent i = new Intent(c, DesktopActivity.class)
                .addFlags(Intent.FLAG_ACTIVITY_MULTIPLE_TASK | Intent.FLAG_ACTIVITY_NO_ANIMATION);
        start(c, i, displayId, null, WM_FULLSCREEN);
    }

    /** Launchers: their windows on the display are not "apps", and they must not cover the desktop. */
    static Set<String> homePackages(Context c) {
        Set<String> s = new HashSet<>();
        PackageManager pm = c.getPackageManager();
        for (String cat : new String[]{Intent.CATEGORY_HOME, Intent.CATEGORY_SECONDARY_HOME}) {
            Intent i = new Intent(Intent.ACTION_MAIN).addCategory(cat);
            @SuppressWarnings("deprecation")
            List<ResolveInfo> ris = pm.queryIntentActivities(i, 0);
            for (ResolveInfo ri : ris) {
                s.add(ri.activityInfo.packageName);
            }
        }
        s.remove(c.getPackageName());
        // Settings declares a fallback HOME activity, but it is a normal app here.
        s.remove("com.android.settings");
        return s;
    }
}
