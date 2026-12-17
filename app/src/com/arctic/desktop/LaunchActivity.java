package com.arctic.desktop;

import android.app.Activity;
import android.content.Intent;
import android.os.Bundle;
import android.view.Display;

/**
 * The icon. On the phone it opens the main screen. On a display of scrcpy that has no Android desktop it is
 * ARCTIC WINDOWS.bat (scrcpy --start-app): Windows opens there.
 */
public class LaunchActivity extends Activity {
    @Override
    protected void onCreate(Bundle b) {
        super.onCreate(b);
        Display d = getDisplay();
        DesktopService desktop = DesktopService.get();
        if (DesktopService.isTarget(d) && (desktop == null || desktop.session(d.getDisplayId()) == null)) {
            Launch.start(this, MainActivity.windows(this), d.getDisplayId(), null, 0);
        } else {
            startActivity(new Intent(this, MainActivity.class));
        }
        finish();
    }
}
