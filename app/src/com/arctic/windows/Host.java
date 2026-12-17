package com.arctic.windows;

import android.view.Surface;

/** host.c: the sockets of dwm.exe and csrss.exe. */
final class Host {
    static { System.loadLibrary("arctic_host"); }

    static native boolean listen(String path);
    static native void setSurface(Surface surface, int width, int height, int refresh, int dpi);
    static native void setEncoder(Surface surface, int refresh);
    static native void send(int type, int code, int x, int y, int value);

    static native int openSound();  // sound.c: the read end of a pipe, 48 kHz stereo of 16 bits

    // phone.c
    static native int[] openPhone();  // the ends of the scrcpy server: questions about the phone, its answers
    static native void setNetwork(String text);
    static native void setStorage(String text);
    static native void keepFast(boolean awake);  // the session stays on the faster cores

    private Host() {}
}
