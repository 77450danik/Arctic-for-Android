package com.arctic.desktop;

import android.content.ClipData;
import android.content.ClipboardManager;
import android.content.Context;
import android.content.Intent;
import android.content.res.ColorStateList;
import android.graphics.PixelFormat;
import android.graphics.Rect;
import android.graphics.drawable.Drawable;
import android.net.Uri;
import android.os.SystemClock;
import android.text.Editable;
import android.text.InputType;
import android.text.TextWatcher;
import android.util.Log;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewGroup;
import android.view.WindowManager;
import android.view.inputmethod.EditorInfo;
import android.view.inputmethod.InputMethodManager;
import android.widget.EditText;
import android.widget.FrameLayout;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;

import java.util.ArrayList;
import java.util.List;
import java.util.Locale;

/**
 * App launcher bubble above the launcher button: search box, recent apps, then all apps
 * in a grid. Typing replaces the grid with results (apps, calculation, site, web search).
 */
final class LauncherPanel {
    private static final int COLS = 5;
    private static final int MAX_APP_HITS = 8;

    private static final class Item {
        final Drawable icon;
        final boolean tintIcon;
        final String title, sub;
        final AppRepo.AppEntry app;
        final Runnable run;

        Item(Drawable icon, boolean tintIcon, String title, String sub, AppRepo.AppEntry app, Runnable run) {
            this.icon = icon;
            this.tintIcon = tintIcon;
            this.title = title;
            this.sub = sub;
            this.app = app;
            this.run = run;
        }
    }

    private final DesktopSession s;
    private final Context c;
    private FrameLayout root;
    private EditText input;
    private ScrollView scroll;
    private LinearLayout content;
    private boolean shown, gridMode;
    private long hiddenAt;
    private int sel;
    private final List<Item> items = new ArrayList<>();
    private final List<View> views = new ArrayList<>();
    // Grid position of each item, for arrow keys across the recent row and the grid.
    private final List<int[]> pos = new ArrayList<>();

    LauncherPanel(DesktopSession s) {
        this.s = s;
        this.c = s.ctx;
        build();
    }

    boolean isShown() {
        return shown;
    }

    void toggle() {
        if (shown) hide();
        // A click on the shelf button first arrives as an outside touch that closes the panel.
        else if (SystemClock.uptimeMillis() - hiddenAt > 300) show();
    }

    private void build() {
        root = new FrameLayout(c) {
            @Override
            public boolean dispatchKeyEvent(KeyEvent e) {
                int k = e.getKeyCode();
                if (k == KeyEvent.KEYCODE_ESCAPE || k == KeyEvent.KEYCODE_BACK) {
                    if (e.getAction() == KeyEvent.ACTION_UP) hide();
                    return true;
                }
                return super.dispatchKeyEvent(e);
            }
        };
        root.setOnTouchListener((v, e) -> {
            if (e.getActionMasked() == MotionEvent.ACTION_OUTSIDE) {
                hide();
                return true;
            }
            return false;
        });

        LinearLayout card = new LinearLayout(c);
        card.setOrientation(LinearLayout.VERTICAL);
        Ui.frosted(card, Ui.PANEL_GLASS, Ui.PANEL, s.dp(20), s.dp(48));
        card.setClipToOutline(true);
        root.addView(card, new FrameLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.MATCH_PARENT));

        LinearLayout box = new LinearLayout(c);
        box.setOrientation(LinearLayout.HORIZONTAL);
        box.setGravity(Gravity.CENTER_VERTICAL);
        box.setBackground(Ui.round(0x33FFFFFF, s.dp(24)));
        box.setPadding(s.dp(16), 0, s.dp(16), 0);
        box.addView(Ui.icon(c, R.drawable.ic_search, Ui.SUB), new LinearLayout.LayoutParams(s.dp(20), s.dp(20)));
        input = new EditText(c);
        input.setBackground(null);
        input.setSingleLine(true);
        input.setHint("Пошук застосунків і в інтернеті");
        input.setTextColor(Ui.TEXT);
        input.setHintTextColor(Ui.SUB);
        input.setTextSize(TypedValue.COMPLEX_UNIT_SP, 15);
        input.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS);
        input.setImeOptions(EditorInfo.IME_ACTION_GO | EditorInfo.IME_FLAG_NO_EXTRACT_UI);
        input.setPadding(s.dp(12), 0, 0, 0);
        box.addView(input, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.MATCH_PARENT, 1f));
        LinearLayout.LayoutParams boxLp = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, s.dp(48));
        boxLp.setMargins(s.dp(16), s.dp(16), s.dp(16), s.dp(8));
        card.addView(box, boxLp);

        scroll = new ScrollView(c);
        scroll.setVerticalScrollBarEnabled(false);
        scroll.setOverScrollMode(View.OVER_SCROLL_NEVER);
        content = new LinearLayout(c);
        content.setOrientation(LinearLayout.VERTICAL);
        content.setPadding(s.dp(10), s.dp(4), s.dp(10), s.dp(12));
        scroll.addView(content, new FrameLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT));
        card.addView(scroll, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, 0, 1f));

        input.addTextChangedListener(new TextWatcher() {
            @Override
            public void beforeTextChanged(CharSequence a, int b, int cc, int d) {
            }

            @Override
            public void onTextChanged(CharSequence a, int b, int cc, int d) {
            }

            @Override
            public void afterTextChanged(Editable e) {
                refresh();
            }
        });
        input.setOnEditorActionListener((v, id, ev) -> {
            activate();
            return true;
        });
        input.setOnKeyListener((v, code, e) -> {
            if (e.getAction() != KeyEvent.ACTION_DOWN) return false;
            switch (code) {
                case KeyEvent.KEYCODE_DPAD_DOWN:
                    if (gridMode) moveRow(1);
                    else move(1);
                    return true;
                case KeyEvent.KEYCODE_DPAD_UP:
                    if (gridMode) moveRow(-1);
                    else move(-1);
                    return true;
                case KeyEvent.KEYCODE_DPAD_RIGHT:
                    if (!gridMode) return false;
                    move(1);
                    return true;
                case KeyEvent.KEYCODE_DPAD_LEFT:
                    if (!gridMode) return false;
                    move(-1);
                    return true;
                case KeyEvent.KEYCODE_ENTER:
                case KeyEvent.KEYCODE_NUMPAD_ENTER:
                    activate();
                    return true;
                case KeyEvent.KEYCODE_ESCAPE:
                    hide();
                    return true;
                default:
                    return false;
            }
        });
    }

    void show() {
        if (shown) return;
        input.setText("");
        refresh();
        Rect b = s.bounds();
        int w = Math.min(s.dp(640), b.width() - s.dp(16));
        int h = Math.min(s.dp(688), b.height() - s.shelfHeight() - s.dp(16));
        WindowManager.LayoutParams lp = new WindowManager.LayoutParams(
                w, h,
                WindowManager.LayoutParams.TYPE_ACCESSIBILITY_OVERLAY,
                WindowManager.LayoutParams.FLAG_WATCH_OUTSIDE_TOUCH
                        | WindowManager.LayoutParams.FLAG_NOT_TOUCH_MODAL
                        | WindowManager.LayoutParams.FLAG_LAYOUT_IN_SCREEN,
                PixelFormat.TRANSLUCENT);
        lp.gravity = Gravity.BOTTOM | Gravity.START;
        lp.x = s.dp(8);
        lp.y = s.shelfHeight() + s.dp(8);
        lp.softInputMode = WindowManager.LayoutParams.SOFT_INPUT_STATE_VISIBLE
                | WindowManager.LayoutParams.SOFT_INPUT_ADJUST_NOTHING;
        lp.setTitle("ArcticLauncher");
        try {
            s.wm.addView(root, lp);
            shown = true;
        } catch (Exception e) {
            Log.w(App.TAG, "launcher", e);
            return;
        }
        input.requestFocus();
        input.post(() -> {
            InputMethodManager imm = c.getSystemService(InputMethodManager.class);
            if (imm != null) imm.showSoftInput(input, 0);
        });
    }

    void hide() {
        if (!shown) return;
        shown = false;
        hiddenAt = SystemClock.uptimeMillis();
        try {
            s.wm.removeViewImmediate(root);
        } catch (Exception ignored) {
        }
    }

    void onAppsChanged() {
        if (shown) refresh();
    }

    // ---- results ----

    static int score(String lower, String q) {
        if (lower.equals(q)) return 1000;
        if (lower.startsWith(q)) return 800 - lower.length();
        int idx = lower.indexOf(q);
        if (idx > 0) {
            char before = lower.charAt(idx - 1);
            if (before == ' ' || before == '-' || before == '.' || before == '_') return 600 - lower.length();
            return 400 - lower.length();
        }
        // Letters in order: "gm" finds "Gmail", "ytm" finds "YouTube Music".
        int j = 0;
        for (int i = 0; i < lower.length() && j < q.length(); i++) if (lower.charAt(i) == q.charAt(j)) j++;
        return j == q.length() ? 200 - lower.length() : -1;
    }

    private static boolean looksLikeUrl(String q) {
        return !q.contains(" ") && q.matches("(?i)(https?://)?[\\w-]+(\\.[\\w-]+)+(:\\d+)?(/\\S*)?");
    }

    private int recentCount;

    private void refresh() {
        String q = input.getText().toString().trim();
        String lq = q.toLowerCase(Locale.ROOT);
        items.clear();
        sel = 0;
        recentCount = 0;
        AppRepo repo = AppRepo.get(c);
        if (q.isEmpty()) {
            gridMode = true;
            for (String flat : Prefs.recent(c)) {
                AppRepo.AppEntry e = repo.byFlat(flat);
                if (e == null || recentCount >= COLS) continue;
                items.add(appItem(e));
                recentCount++;
            }
            for (AppRepo.AppEntry e : repo.apps()) items.add(appItem(e));
        } else {
            gridMode = false;
            String calc = Calc.tryEval(q);
            if (calc != null) {
                items.add(new Item(c.getDrawable(R.drawable.ic_calc), true, calc, "Скопіювати", null, () -> {
                    ClipboardManager cm = c.getSystemService(ClipboardManager.class);
                    cm.setPrimaryClip(ClipData.newPlainText("calc", calc));
                    hide();
                }));
            }
            List<AppRepo.AppEntry> hits = new ArrayList<>();
            List<Integer> scores = new ArrayList<>();
            for (AppRepo.AppEntry e : repo.apps()) {
                int sc = score(e.lower, lq);
                if (sc < 0) continue;
                int at = 0;
                while (at < scores.size() && scores.get(at) >= sc) at++;
                hits.add(at, e);
                scores.add(at, sc);
            }
            for (int i = 0; i < Math.min(MAX_APP_HITS, hits.size()); i++) items.add(appItem(hits.get(i)));
            if (looksLikeUrl(q)) {
                String url = q.matches("(?i)https?://.*") ? q : "https://" + q;
                items.add(new Item(c.getDrawable(R.drawable.ic_globe), true, q, "Відкрити сайт", null,
                        () -> web(Uri.parse(url))));
            }
            items.add(new Item(c.getDrawable(R.drawable.ic_search), true, q, "Пошук в інтернеті", null,
                    () -> web(Uri.parse("https://www.google.com/search?q=" + Uri.encode(q)))));
        }
        render();
    }

    private void web(Uri uri) {
        hide();
        s.launchIntent(new Intent(Intent.ACTION_VIEW, uri).addCategory(Intent.CATEGORY_BROWSABLE));
    }

    private Item appItem(AppRepo.AppEntry e) {
        return new Item(e.icon(c.getResources()), false, e.label, null, e, () -> {
            hide();
            s.launch(e);
        });
    }

    private void render() {
        content.removeAllViews();
        views.clear();
        pos.clear();
        if (gridMode) {
            int row = 0;
            if (recentCount > 0) {
                LinearLayout r = gridRow();
                for (int i = 0; i < recentCount; i++) addCell(r, i, 0, i);
                padRow(r, recentCount);
                View div = new View(c);
                div.setBackgroundColor(0x1FFFFFFF);
                LinearLayout.LayoutParams dl = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, 1);
                dl.setMargins(s.dp(14), s.dp(6), s.dp(14), s.dp(6));
                content.addView(div, dl);
                row = 1;
            }
            LinearLayout r = null;
            int n = 0;
            for (int i = recentCount; i < items.size(); i++, n++) {
                if (n % COLS == 0) {
                    r = gridRow();
                    if (n > 0) row++;
                }
                addCell(r, i, row, n % COLS);
            }
            if (r != null) padRow(r, n % COLS == 0 ? COLS : n % COLS);
        } else {
            for (int i = 0; i < items.size(); i++) {
                View v = listRow(items.get(i), i);
                content.addView(v);
                views.add(v);
                pos.add(new int[]{i, 0});
            }
        }
        updateSel();
        scroll.scrollTo(0, 0);
    }

    private LinearLayout gridRow() {
        LinearLayout r = new LinearLayout(c);
        r.setOrientation(LinearLayout.HORIZONTAL);
        content.addView(r);
        return r;
    }

    private void padRow(LinearLayout r, int filled) {
        for (int i = filled; i < COLS; i++) r.addView(new View(c), new LinearLayout.LayoutParams(0, 1, 1f));
    }

    private void addCell(LinearLayout row, int index, int gridRow, int col) {
        View cell = gridCell(items.get(index), index);
        row.addView(cell, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f));
        views.add(cell);
        pos.add(new int[]{gridRow, col});
    }

    private void bind(View v, Item it, int index) {
        v.setOnClickListener(x -> it.run.run());
        v.setOnHoverListener((x, e) -> {
            if (e.getActionMasked() == MotionEvent.ACTION_HOVER_ENTER) {
                sel = index;
                updateSel();
            }
            return false;
        });
        if (it.app != null) {
            v.setOnLongClickListener(x -> {
                s.showAppMenu(x, it.app, false);
                return true;
            });
            v.setOnContextClickListener(x -> {
                s.showAppMenu(x, it.app, false);
                return true;
            });
        }
    }

    private View gridCell(Item it, int index) {
        LinearLayout cell = new LinearLayout(c);
        cell.setOrientation(LinearLayout.VERTICAL);
        cell.setGravity(Gravity.CENTER_HORIZONTAL);
        cell.setPadding(s.dp(6), s.dp(12), s.dp(6), s.dp(10));
        ImageView iv = new ImageView(c);
        iv.setImageDrawable(it.icon);
        cell.addView(iv, new LinearLayout.LayoutParams(s.dp(48), s.dp(48)));
        TextView t = Ui.text(c, it.title, 13, Ui.TEXT);
        t.setGravity(Gravity.CENTER);
        t.setPadding(0, s.dp(8), 0, 0);
        cell.addView(t, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT));
        bind(cell, it, index);
        return cell;
    }

    private View listRow(Item it, int index) {
        LinearLayout r = new LinearLayout(c);
        r.setOrientation(LinearLayout.HORIZONTAL);
        r.setGravity(Gravity.CENTER_VERTICAL);
        r.setPadding(s.dp(12), 0, s.dp(14), 0);
        r.setMinimumHeight(s.dp(48));
        ImageView iv = new ImageView(c);
        iv.setImageDrawable(it.icon);
        if (it.tintIcon) iv.setImageTintList(ColorStateList.valueOf(Ui.SUB));
        int isz = it.tintIcon ? s.dp(22) : s.dp(30);
        LinearLayout.LayoutParams ilp = new LinearLayout.LayoutParams(isz, isz);
        if (it.tintIcon) ilp.leftMargin = ilp.rightMargin = s.dp(4);
        r.addView(iv, ilp);
        TextView t = Ui.text(c, it.title, 15, Ui.TEXT);
        t.setPadding(s.dp(14), 0, s.dp(12), 0);
        r.addView(t, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f));
        if (it.sub != null) r.addView(Ui.text(c, it.sub, 13, Ui.SUB));
        bind(r, it, index);
        return r;
    }

    private void updateSel() {
        for (int i = 0; i < views.size(); i++) {
            views.get(i).setBackground(Ui.pressable(i == sel ? Ui.SEL : 0, s.dp(12)));
        }
    }

    private void move(int d) {
        if (items.isEmpty()) return;
        select(Math.max(0, Math.min(items.size() - 1, sel + d)));
    }

    /** Same column in the next or previous row, or the last cell of a shorter row. */
    private void moveRow(int d) {
        if (items.isEmpty()) return;
        int[] p = pos.get(sel);
        int target = -1;
        for (int i = 0; i < pos.size(); i++) {
            if (pos.get(i)[0] != p[0] + d) continue;
            target = i;
            if (pos.get(i)[1] >= p[1]) break;
        }
        if (target >= 0) select(target);
    }

    private void select(int i) {
        sel = i;
        updateSel();
        View v = views.get(sel);
        v.post(() -> {
            Rect r = new Rect();
            v.getDrawingRect(r);
            content.offsetDescendantRectToMyCoords(v, r);
            scroll.requestChildRectangleOnScreen(content, r, false);
        });
    }

    private void activate() {
        if (sel >= 0 && sel < items.size()) items.get(sel).run.run();
    }
}
