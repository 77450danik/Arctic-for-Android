package com.arctic.desktop;

import android.Manifest;
import android.app.Activity;
import android.app.ActivityOptions;
import android.app.AlertDialog;
import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.content.res.ColorStateList;
import android.graphics.Typeface;
import android.net.Uri;
import android.os.Bundle;
import android.os.Environment;
import android.os.Handler;
import android.os.Looper;
import android.os.Process;
import android.provider.Settings;
import android.system.Os;
import android.view.Display;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.Switch;
import android.widget.TextView;

import com.arctic.windows.Options;

import java.io.File;
import java.nio.file.Files;
import java.util.ArrayList;
import java.util.List;
import java.util.function.Consumer;

/** The main screen: Windows on the phone itself, and the settings of both desktops. */
public class MainActivity extends Activity {
    private static final int GROUP = 0xFF1C1E22, LINE = 0x1FFFFFFF, ON_ACCENT = 0xFF062E6F;
    private static final int[] SCALES = {0, 100, 125, 150, 175, 200, 225, 250, 300};
    private static final String PHANTOM = "settings_enable_monitor_phantom_procs";

    private final Handler h = new Handler(Looper.getMainLooper());
    private LinearLayout list, group;
    private TextView state;
    private boolean installed;
    private final Runnable follow = new Runnable() {
        @Override
        public void run() {
            if (installed) state.setText(session());
            h.postDelayed(this, 2000);
        }
    };

    static Intent windows(Context c) {
        return new Intent().setComponent(new ComponentName(c, "com.arctic.windows.WindowsActivity"));
    }

    @Override
    protected void onCreate(Bundle b) {
        super.onCreate(b);
        ScrollView sv = new ScrollView(this);
        sv.setFitsSystemWindows(true);
        list = new LinearLayout(this);
        list.setOrientation(LinearLayout.VERTICAL);
        int p = Ui.dp(this, 16);
        list.setPadding(p, p, p, p * 2);
        sv.addView(list);
        setContentView(sv);
    }

    @Override
    protected void onResume() {
        super.onResume();
        render();
        h.post(follow);
    }

    @Override
    protected void onPause() {
        h.removeCallbacks(follow);
        super.onPause();
    }

    // ---- what is there ----

    /** The session as its processes are: it lives in the application's other process, or sleeps with that gone from view. */
    private static String session() {
        String[] names = new File("/proc").list();
        if (names == null) return "";
        for (String pid : names) {
            if (!Character.isDigit(pid.charAt(0))) continue;
            try {
                if (Os.stat("/proc/" + pid).st_uid != Process.myUid()) continue;
                if (!new String(Files.readAllBytes(new File("/proc/" + pid, "cmdline").toPath())).contains("wininit.exe")) continue;
                String stat = new String(Files.readAllBytes(new File("/proc/" + pid, "stat").toPath()));
                return stat.charAt(stat.lastIndexOf(')') + 2) == 'T' ? "спить" : "працює";
            } catch (Exception e) { /* it ended */ }
        }
        return "не запущено";
    }

    private ComponentName service() {
        return new ComponentName(this, DesktopService.class);
    }

    private List<String> services() {
        List<String> l = new ArrayList<>();
        String s = Settings.Secure.getString(getContentResolver(), Settings.Secure.ENABLED_ACCESSIBILITY_SERVICES);
        if (s != null) for (String x : s.split(":")) if (!x.isEmpty()) l.add(x);
        return l;
    }

    private boolean isService(String flat) {
        return service().equals(ComponentName.unflattenFromString(flat));
    }

    private void enableService(boolean on) {
        List<String> l = services();
        l.removeIf(this::isService);
        if (on) l.add(service().flattenToString());
        Settings.Secure.putString(getContentResolver(), Settings.Secure.ENABLED_ACCESSIBILITY_SERVICES, String.join(":", l));
        if (on) Settings.Secure.putInt(getContentResolver(), Settings.Secure.ACCESSIBILITY_ENABLED, 1);
    }

    private boolean global(String name, int absent) {
        return Settings.Global.getInt(getContentResolver(), name, absent) != 0;
    }

    // ---- the screen ----

    private void render() {
        boolean secure = checkSelfPermission(Manifest.permission.WRITE_SECURE_SETTINGS) == PackageManager.PERMISSION_GRANTED;
        list.removeAllViews();

        LinearLayout head = new LinearLayout(this);
        head.setGravity(Gravity.CENTER_VERTICAL);
        head.addView(Ui.icon(this, R.drawable.ic_snow, Ui.TEXT), new LinearLayout.LayoutParams(Ui.dp(this, 28), Ui.dp(this, 28)));
        TextView title = heading("Arctic", 24);
        title.setPadding(Ui.dp(this, 10), 0, 0, 0);
        head.addView(title);
        head.setPadding(Ui.dp(this, 4), Ui.dp(this, 8), 0, 0);
        list.addView(head);

        installed = Options.installed(this);
        state = section("Windows");
        state.setText(installed ? session() : "не встановлено");
        TextView open = Ui.text(this, installed ? "Відкрити на телефоні" : "Встановлює ARCTIC WINDOWS.bat", 16, installed ? ON_ACCENT : Ui.SUB);
        open.setGravity(Gravity.CENTER);
        open.setTypeface(Typeface.create("sans-serif-medium", Typeface.NORMAL));
        open.setBackground(Ui.pressable(installed ? Ui.ACCENT : GROUP, Ui.dp(this, 14)));
        if (installed) open.setOnClickListener(v -> startActivity(windows(this).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK),
                ActivityOptions.makeBasic().setLaunchDisplayId(Display.DEFAULT_DISPLAY).toBundle()));
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, Ui.dp(this, 50));
        lp.bottomMargin = Ui.dp(this, 12);
        list.addView(open, lp);

        group();
        row("Масштаб на телефоні", scale(Options.scale(this)), Ui.SUB, v -> chooseScale());
        toggle("Лише горизонтально", Options.landscape(this), on -> Options.setLandscape(this, on));
        toggle("Лише швидкі ядра", Options.fastCores(this), on -> Options.setFastCores(this, on));
        if (secure) toggle("Понад 32 процеси", "false".equals(Settings.Global.getString(getContentResolver(), PHANTOM)),
                on -> Settings.Global.putString(getContentResolver(), PHANTOM, on ? "false" : "true"));
        boolean files = Environment.isExternalStorageManager();
        row("Доступ до файлів", files ? "дозволено" : "немає", files ? Ui.SUB : Ui.RED, v -> startActivity(
                new Intent(Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION, Uri.parse("package:" + getPackageName()))));

        section("Android");
        group();
        boolean svc = services().stream().anyMatch(this::isService), ff = global("enable_freeform_support", 0);
        if (secure) {
            toggle("Робочий стіл на дисплеї scrcpy", svc, this::enableService);
            toggle("Вікна довільної форми", ff, on -> {
                Settings.Global.putInt(getContentResolver(), "enable_freeform_support", on ? 1 : 0);
                if (on) Settings.Global.putInt(getContentResolver(), "force_resizable_activities", 1);
            });
        } else {
            row("Робочий стіл на дисплеї scrcpy", svc ? "увімкнено" : "вимкнено", svc ? Ui.SUB : Ui.RED,
                    v -> startActivity(new Intent(Settings.ACTION_ACCESSIBILITY_SETTINGS)));
            row("Вікна довільної форми", ff ? "увімкнено" : "вимкнено", ff ? Ui.SUB : Ui.RED,
                    v -> startActivity(new Intent(Settings.ACTION_APPLICATION_DEVELOPMENT_SETTINGS)));
        }
        boolean custom = Wallpaper.isCustom(this);
        row("Шпалери", custom ? "своє зображення" : "стандартні", Ui.SUB, v -> startActivity(new Intent(this, WallpaperActivity.class)));
        if (custom) row("Повернути стандартні шпалери", "", Ui.SUB, v -> {
            Wallpaper.reset(this);
            sendBroadcast(new Intent(Wallpaper.ACTION_CHANGED).setPackage(getPackageName()));
            render();
        });
    }

    private static String scale(int percent) {
        return percent == 0 ? "як у телефона" : percent + " %";
    }

    private void chooseScale() {
        String[] names = new String[SCALES.length];
        int now = 0;
        for (int i = 0; i < SCALES.length; i++) {
            names[i] = scale(SCALES[i]);
            if (SCALES[i] == Options.scale(this)) now = i;
        }
        new AlertDialog.Builder(this).setTitle("Масштаб на телефоні").setSingleChoiceItems(names, now, (d, i) -> {
            Options.setScale(this, SCALES[i]);
            d.dismiss();
            render();
        }).show();
    }

    // ---- its parts ----

    private TextView heading(String text, int size) {
        TextView t = Ui.text(this, text, size, Ui.TEXT);
        t.setTypeface(Typeface.create("sans-serif-medium", Typeface.NORMAL));
        return t;
    }

    /** A heading; the text at its right is returned. */
    private TextView section(String name) {
        LinearLayout r = new LinearLayout(this);
        r.setGravity(Gravity.CENTER_VERTICAL);
        r.setPadding(Ui.dp(this, 4), Ui.dp(this, 30), Ui.dp(this, 4), Ui.dp(this, 12));
        r.addView(heading(name, 20), new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f));
        TextView right = Ui.text(this, "", 14, Ui.SUB);
        r.addView(right);
        list.addView(r);
        return right;
    }

    private void group() {
        group = new LinearLayout(this);
        group.setOrientation(LinearLayout.VERTICAL);
        group.setBackground(Ui.round(GROUP, Ui.dp(this, 14)));
        group.setClipToOutline(true);
        list.addView(group);
    }

    private LinearLayout line(String label) {
        if (group.getChildCount() > 0) {
            View line = new View(this);
            line.setBackgroundColor(LINE);
            LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, 1);
            lp.leftMargin = Ui.dp(this, 16);
            group.addView(line, lp);
        }
        LinearLayout r = new LinearLayout(this);
        r.setGravity(Gravity.CENTER_VERTICAL);
        r.setPadding(Ui.dp(this, 16), 0, Ui.dp(this, 16), 0);
        r.setMinimumHeight(Ui.dp(this, 52));
        r.setBackground(Ui.pressable(0, 0));
        r.addView(Ui.text(this, label, 16, Ui.TEXT), new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f));
        group.addView(r);
        return r;
    }

    private void row(String label, String value, int color, View.OnClickListener click) {
        LinearLayout r = line(label);
        r.setOnClickListener(click);
        TextView v = Ui.text(this, value, 15, color);
        v.setPadding(Ui.dp(this, 12), 0, 0, 0);
        r.addView(v);
    }

    private void toggle(String label, boolean on, Consumer<Boolean> set) {
        LinearLayout r = line(label);
        Switch s = new Switch(this);
        s.setChecked(on);
        int[][] states = {{android.R.attr.state_checked}, {}};
        s.setThumbTintList(new ColorStateList(states, new int[]{Ui.ACCENT, Ui.SUB}));
        s.setTrackTintList(new ColorStateList(states, new int[]{Ui.ACCENT, 0xFF8A9099}));
        s.setOnCheckedChangeListener((b, now) -> set.accept(now));
        r.setOnClickListener(v -> s.toggle());
        r.addView(s);
    }
}
