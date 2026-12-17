package com.arctic.windows;

import android.content.ContentProvider;
import android.content.ContentValues;
import android.database.Cursor;
import android.net.Uri;
import android.os.Binder;
import android.os.Bundle;
import android.os.Process;
import android.view.Surface;

/** What adb asks for: the scrcpy server of ARCTIC WINDOWS.bat hands over its encoder here (frames go there at the laptop's
 *  refresh rate), takes the sound of Windows, and sees by this provider whether the session still runs; tools/win.sh runs commands in it. */
public class OutputProvider extends ContentProvider {
    @Override public boolean onCreate() { return true; }

    @Override public Bundle call(String method, String arg, Bundle extras) {
        int uid = Binder.getCallingUid();
        if (uid != Process.SHELL_UID && uid != 0) throw new SecurityException("adb only");
        Bundle result = new Bundle();
        if (method.equals("give") && extras != null) {
            extras.setClassLoader(Surface.class.getClassLoader());
            Surface surface = extras.getParcelable("surface");
            if (surface != null && surface.isValid()) {
                Host.setEncoder(surface, extras.getInt("refresh"));
                surface.release();  // the native side has its own hold of it
                result.putBoolean("taken", true);
            }
        } else if (method.equals("take")) Host.setEncoder(null, 0);
        else if (method.equals("sound")) {
            int fd = Host.openSound();
            if (fd != -1) result.putParcelable("pipe", android.os.ParcelFileDescriptor.adoptFd(fd));
        } else if (method.equals("phone")) {
            int[] ends = Host.openPhone();
            if (ends != null) {
                result.putParcelable("questions", android.os.ParcelFileDescriptor.adoptFd(ends[0]));
                result.putParcelable("answers", android.os.ParcelFileDescriptor.adoptFd(ends[1]));
            }
        } else if (method.equals("run")) {  // tools/win.sh
            java.io.File output = new java.io.File(getContext().getFilesDir(), "command.log");
            try { result.putInt("code", SessionService.command(getContext(), arg, output)); }
            catch (Exception e) { result.putString("error", e.getMessage()); }
        }
        return result;
    }

    @Override public Cursor query(Uri uri, String[] columns, String where, String[] args, String order) { return null; }
    @Override public String getType(Uri uri) { return null; }
    @Override public Uri insert(Uri uri, ContentValues values) { return null; }
    @Override public int delete(Uri uri, String where, String[] args) { return 0; }
    @Override public int update(Uri uri, ContentValues values, String where, String[] args) { return 0; }
}
