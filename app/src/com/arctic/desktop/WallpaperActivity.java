package com.arctic.desktop;

import android.app.Activity;
import android.content.Intent;
import android.net.Uri;
import android.os.Bundle;
import android.util.Log;
import android.widget.Toast;

/** Invisible: opens the image picker and saves the result as the desktop wallpaper. */
public class WallpaperActivity extends Activity {
    private static final int PICK = 1;

    @Override
    protected void onCreate(Bundle b) {
        super.onCreate(b);
        if (b != null) return;
        Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT)
                .addCategory(Intent.CATEGORY_OPENABLE)
                .setType("image/*");
        try {
            startActivityForResult(i, PICK);
        } catch (Exception e) {
            Toast.makeText(this, "Немає вибору файлів", Toast.LENGTH_SHORT).show();
            finish();
        }
    }

    @Override
    protected void onActivityResult(int req, int res, Intent data) {
        super.onActivityResult(req, res, data);
        Uri uri = data == null ? null : data.getData();
        if (req != PICK || res != RESULT_OK || uri == null) {
            finish();
            return;
        }
        new Thread(() -> {
            boolean ok;
            try {
                Wallpaper.save(this, uri);
                ok = true;
            } catch (Exception e) {
                Log.w(App.TAG, "wallpaper", e);
                ok = false;
            }
            boolean done = ok;
            runOnUiThread(() -> {
                if (done) sendBroadcast(new Intent(Wallpaper.ACTION_CHANGED).setPackage(getPackageName()));
                else Toast.makeText(this, "Не вдалося відкрити зображення", Toast.LENGTH_SHORT).show();
                finish();
            });
        }).start();
    }
}
