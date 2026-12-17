package com.arctic.desktop;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.ImageDecoder;
import android.graphics.drawable.Drawable;
import android.graphics.drawable.GradientDrawable;
import android.net.Uri;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;

final class Wallpaper {
    static final String ACTION_CHANGED = "com.arctic.desktop.WALLPAPER_CHANGED";
    private static final int MAX_SIDE = 3840;

    private Wallpaper() {}

    static File file(Context c) {
        return new File(c.getFilesDir(), "wallpaper.jpg");
    }

    static boolean isCustom(Context c) {
        return file(c).exists();
    }

    static Drawable fallback() {
        GradientDrawable g = new GradientDrawable(GradientDrawable.Orientation.TL_BR,
                new int[]{0xFF0F2027, 0xFF203A43, 0xFF2C5364});
        return g;
    }

    /** Decodes the saved wallpaper scaled down to about the target size. */
    static Bitmap load(Context c, int w, int h) {
        File f = file(c);
        if (!f.exists()) return null;
        BitmapFactory.Options o = new BitmapFactory.Options();
        o.inJustDecodeBounds = true;
        BitmapFactory.decodeFile(f.getPath(), o);
        int sample = 1;
        while (o.outWidth / (sample * 2) >= w && o.outHeight / (sample * 2) >= h) sample *= 2;
        o = new BitmapFactory.Options();
        o.inSampleSize = sample;
        return BitmapFactory.decodeFile(f.getPath(), o);
    }

    static void save(Context c, Uri uri) throws IOException {
        Bitmap b = ImageDecoder.decodeBitmap(ImageDecoder.createSource(c.getContentResolver(), uri),
                (decoder, info, src) -> {
                    int w = info.getSize().getWidth(), h = info.getSize().getHeight();
                    int max = Math.max(w, h);
                    if (max > MAX_SIDE) decoder.setTargetSize(w * MAX_SIDE / max, h * MAX_SIDE / max);
                    decoder.setAllocator(ImageDecoder.ALLOCATOR_SOFTWARE);
                });
        File tmp = new File(c.getFilesDir(), "wallpaper.tmp");
        try (FileOutputStream out = new FileOutputStream(tmp)) {
            b.compress(Bitmap.CompressFormat.JPEG, 92, out);
        }
        if (!tmp.renameTo(file(c))) throw new IOException("rename");
    }

    static void reset(Context c) {
        //noinspection ResultOfMethodCallIgnored
        file(c).delete();
    }
}
