package com.arctic.windows;

import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.app.Service;
import android.content.Context;
import android.content.Intent;
import android.os.Handler;
import android.os.IBinder;
import android.os.Looper;
import android.os.PowerManager;
import android.os.Process;
import android.system.ErrnoException;
import android.system.Os;
import android.system.OsConstants;
import android.util.Log;
import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.nio.file.Files;
import java.nio.file.Paths;
import java.util.ArrayList;
import java.util.List;

/** Runs the Windows session in the background; it sleeps while no display shows it. */
public class SessionService extends Service {
    private static final String TAG = "ArcticSession";
    private static final long SLEEP_DELAY_MS = 3000;
    private static final int EXIT_LOGOFF = 0, EXIT_RESTART = 3;  // wininit.exe
    private static final Handler handler = new Handler(Looper.getMainLooper());
    private static SessionService running;
    private static boolean awake = true, asleep;
    private static int commands;  // run from the laptop: the session stays awake for them
    private static final Runnable sleep = () -> { if (!awake && commands == 0) signal(OsConstants.SIGSTOP); };

    private java.lang.Process session;
    private PowerManager.WakeLock wakeLock;
    private Phone phone;

    static void setAwake(boolean now) {
        awake = now;
        handler.removeCallbacks(sleep);
        watch(now);
        if (now) signal(OsConstants.SIGCONT);
        else handler.postDelayed(sleep, SLEEP_DELAY_MS);  // a display that only changes size comes back at once
    }

    /** What Windows shows of the phone and the cores it runs on: followed only while it is awake. */
    private static void watch(boolean now) {
        if (running == null) return;
        if (now && running.phone == null) (running.phone = new Phone(running)).start();
        else if (!now && running.phone != null) { running.phone.stop(); running.phone = null; }
        Host.keepFast(now && Options.fastCores(running));
    }

    /** Every process of the session: ours, but not the application itself, nor its other process (the Android desktop, the settings). */
    private static void signal(int signal) {
        boolean stop = signal == OsConstants.SIGSTOP;
        if (asleep == stop || running == null || running.session == null) return;
        int count = 0;
        for (int pid : processes()) {
            try { Os.kill(pid, signal); count++; } catch (ErrnoException e) { /* it ended */ }
        }
        asleep = stop;
        if (running.wakeLock != null) {
            if (stop && running.wakeLock.isHeld()) running.wakeLock.release();
            else if (!stop && !running.wakeLock.isHeld()) running.wakeLock.acquire();
        }
        Log.i(TAG, (stop ? "asleep: " : "awake: ") + count + " processes");
    }

    private static List<Integer> processes() {
        List<Integer> list = new ArrayList<>();
        String[] names = new File("/proc").list();
        if (names == null) return list;
        for (String name : names) {
            if (!Character.isDigit(name.charAt(0))) continue;
            int pid = Integer.parseInt(name);
            try {
                if (pid != Process.myPid() && Os.stat("/proc/" + name).st_uid == Process.myUid() && !isApplication(name)) list.add(pid);
            } catch (ErrnoException e) { /* it ended */ }
        }
        return list;
    }

    private static boolean isApplication(String pid) {
        try { return new String(Files.readAllBytes(Paths.get("/proc/" + pid + "/cmdline"))).startsWith(running.getPackageName() + ":"); }
        catch (IOException e) { return false; }
    }

    @Override public IBinder onBind(Intent intent) { return null; }

    @Override public int onStartCommand(Intent intent, int flags, int id) {
        NotificationChannel channel = new NotificationChannel("session", "Arctic", NotificationManager.IMPORTANCE_LOW);
        getSystemService(NotificationManager.class).createNotificationChannel(channel);
        startForeground(1, new Notification.Builder(this, "session").setSmallIcon(R.drawable.ic_stat).setContentTitle("Arctic")
            .setContentIntent(PendingIntent.getActivity(this, 0, new Intent(this, WindowsActivity.class), PendingIntent.FLAG_IMMUTABLE))
            .setOngoing(true).build());
        running = this;
        if (awake) watch(true);
        if (session == null) start();
        return START_NOT_STICKY;
    }

    private void start() {
        wakeLock = getSystemService(PowerManager.class).newWakeLock(PowerManager.PARTIAL_WAKE_LOCK, "arctic:session");
        wakeLock.setReferenceCounted(false);
        wakeLock.acquire();
        try {
            File script = new File(getFilesDir(), "session.sh");
            try (InputStream in = getAssets().open("session.sh"); FileOutputStream out = new FileOutputStream(script)) {
                byte[] buffer = new byte[65536];
                for (int n; (n = in.read(buffer)) > 0; ) out.write(buffer, 0, n);
            }
            session = new ProcessBuilder("/system/bin/sh", script.getPath(), getFilesDir().getPath()).directory(getFilesDir())
                .redirectErrorStream(true).redirectOutput(new File(getFilesDir(), "session.log")).start();
        } catch (Exception e) {
            Log.e(TAG, "the session cannot start", e);
            stopSelf();
            return;
        }
        new Thread(() -> {
            int code = -1;
            try { code = session.waitFor(); } catch (InterruptedException e) { /* as ended */ }
            Log.i(TAG, "the session ended: " + code);
            final int how = code;
            handler.post(() -> {
                session = null;
                if (how == EXIT_RESTART || how == EXIT_LOGOFF) { start(); return; }
                // shut down in Start: nothing is left behind, and scrcpy closes as the process goes (OutputProvider)
                WindowsActivity.close();
                stopSelf();
                handler.postDelayed(() -> Process.killProcess(Process.myPid()), 200);
            });
        }, "session").start();
    }

    /** A command line of cmd.exe in the running session, from adb: its output goes to the file, the exit code comes back. */
    static int command(Context context, String line, File output) throws IOException, InterruptedException {
        if (running == null || running.session == null) throw new IOException("no session: open the desktop first");
        File files = context.getFilesDir(), batch = File.createTempFile("run", ".bat", new File("/sdcard/windows/windows/temp"));
        handler.post(() -> { commands++; signal(OsConstants.SIGCONT); });
        try {
            try (FileOutputStream out = new FileOutputStream(batch)) {
                out.write(("@echo off\r\nchcp 65001 >nul\r\ncd /d %USERPROFILE%\r\n" + line.replace("\n", "\r\n") + "\r\n").getBytes("UTF-8"));
            }
            return new ProcessBuilder("/system/bin/sh", files + "/session.sh", files.getPath(), "cmd.exe", "/d", "/c",
                "C:\\windows\\temp\\" + batch.getName()).directory(files).redirectErrorStream(true).redirectOutput(output).start().waitFor();
        } finally {
            batch.delete();
            handler.post(() -> { if (--commands == 0 && !awake) handler.postDelayed(sleep, SLEEP_DELAY_MS); });
        }
    }

    @Override public void onDestroy() {
        watch(false);
        running = null;
        if (wakeLock != null && wakeLock.isHeld()) wakeLock.release();
        super.onDestroy();
    }
}
