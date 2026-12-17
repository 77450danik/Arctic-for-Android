package com.arctic.desktop;

import android.app.Application;
import android.util.Log;

import org.lsposed.hiddenapibypass.HiddenApiBypass;

public class App extends Application {
    static final String TAG = "ArcticDesktop";

    @Override
    public void onCreate() {
        super.onCreate();
        if (!getProcessName().endsWith(":ui")) return;  // the process of the Windows session needs none of it
        try {
            // ActivityOptions.setLaunchWindowingMode and InputEvent.getDisplayId are hidden.
            HiddenApiBypass.addHiddenApiExemptions("L");
        } catch (Throwable t) {
            Log.w(TAG, "hidden api bypass failed", t);
        }
    }
}
