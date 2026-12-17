package com.arctic.windows;

import android.content.Context;
import android.util.Log;
import java.io.File;
import java.io.IOException;
import java.nio.file.Files;

/** What the main screen sets for Windows, as files: that screen runs in another process. */
public final class Options {
    /** The scale of Windows on the phone's own screen in percent; 0: the phone's. A computer's window has the computer's. */
    public static int scale(Context c) {
        try { return Integer.parseInt(new String(Files.readAllBytes(file(c, "phone.scale").toPath())).trim()); }
        catch (IOException | NumberFormatException e) { return 0; }
    }

    public static void setScale(Context c, int percent) {
        try { Files.write(file(c, "phone.scale").toPath(), Integer.toString(percent).getBytes()); }
        catch (IOException e) { Log.w("ArcticOptions", "phone.scale", e); }
    }

    /** On the phone's own screen Windows lies on its side, however the phone is held. */
    public static boolean landscape(Context c) { return file(c, "phone.landscape").exists(); }
    public static void setLandscape(Context c, boolean on) { mark(file(c, "phone.landscape"), on); }

    /** The session keeps off the slowest cores (phone.c, wine/boost.c). */
    public static boolean fastCores(Context c) { return !file(c, "noboost").exists(); }
    public static void setFastCores(Context c, boolean on) { mark(file(c, "noboost"), !on); }

    /** ARCTIC WINDOWS.bat has put the Windows files here. */
    public static boolean installed(Context c) { return file(c, "nt/usr/bin/ntexec").exists(); }

    private static File file(Context c, String name) { return new File(c.getFilesDir(), name); }

    private static void mark(File file, boolean there) {
        try { if (there) file.createNewFile(); else file.delete(); }
        catch (IOException e) { Log.w("ArcticOptions", file.getName(), e); }
    }

    private Options() {}
}
