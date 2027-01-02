package com.mh4u.port;

import android.app.Activity;
import android.app.Dialog;
import android.graphics.drawable.ColorDrawable;
import android.view.Gravity;
import android.view.KeyEvent;
import android.view.View;
import android.view.ViewGroup;
import android.widget.ArrayAdapter;
import android.widget.LinearLayout;
import android.widget.ListView;
import android.widget.TextView;
import android.widget.Toast;

import java.io.File;
import java.nio.file.Files;
import java.util.ArrayList;
import java.util.List;

/** Directory picker and duplicate-save list. Files are always visible, never selectable as a path. */
final class SaveBrowse {
    private final Activity a;
    private final Dialog dialog;
    private final LinearLayout box;
    private final ListView list;
    private final int pad;

    private SaveBrowse(Activity a, String title, Runnable back) {
        this.a = a;
        pad = TowerPanel.px(a, 10);
        dialog = TowerPanel.dialog(a);
        box = TowerPanel.line(a, true);
        box.setPadding(7, 7, 7, 7);
        box.setBackground(TowerPanel.frame());
        LinearLayout header = TowerPanel.line(a, false);
        header.setBackground(TowerPanel.fill(0xff5d3024, 0xff40201b, 0));
        header.setPadding(pad, pad / 3, pad / 2, pad / 3);
        TextView heading = TowerPanel.label(a, title, TowerPanel.INK, TowerPanel.px(a, 16));
        heading.setTypeface(android.graphics.Typeface.DEFAULT_BOLD);
        header.addView(heading, new LinearLayout.LayoutParams(0, -2, 1));
        TextView x = TowerPanel.button(a, "×", pad * 2, false, dialog::dismiss);
        x.setContentDescription("关闭");
        header.addView(x, pad * 4, pad * 4);
        box.addView(header);
        list = new ListView(a);
        list.setDivider(new ColorDrawable(Look.BRONZE));
        list.setDividerHeight(1);
        list.setSelector(new ColorDrawable(0xff684625));
        dialog.setOnKeyListener((d, code, e) -> {
            if (code != KeyEvent.KEYCODE_BUTTON_B && code != KeyEvent.KEYCODE_ESCAPE && code != KeyEvent.KEYCODE_BACK)
                return false;
            if (e.getAction() == KeyEvent.ACTION_UP) close(back);
            return true;
        });
    }

    private void close(Runnable next) {
        dialog.dismiss();
        next.run();
    }

    private TextView action(String label, boolean main, Runnable onClick) {
        return TowerPanel.button(a, label, TowerPanel.px(a, 14), main, () -> close(onClick));
    }

    private void show(TextView footer) {
        box.addView(list, new LinearLayout.LayoutParams(-1, 0, 1));
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(-1, -2);
        lp.setMargins(pad, pad / 2, pad, pad);
        box.addView(footer, lp);
        dialog.setContentView(box);
        dialog.show();
        int width = TowerPanel.width(a);
        dialog.getWindow().setLayout(Math.min(width - pad * 2, Math.max(pad * 46, (int)(width * .68f))),
                (int)(TowerPanel.height(a) * .93f));
    }

    private void rows(List<String> labels) {
        list.setAdapter(new ArrayAdapter<String>(a, android.R.layout.simple_list_item_1, labels) {
            @Override public View getView(int i, View old, ViewGroup parent) {
                TextView t = old == null ? Look.text(a, "", 15, Look.CREAM, false) : (TextView) old;
                t.setPadding(pad, pad, pad, pad);
                t.setGravity(Gravity.CENTER_VERTICAL);
                t.setMinHeight(Look.dp(a, 46));
                t.setText(getItem(i));
                return t;
            }
        });
    }

    static void choose(Activity a, String message, List<File> found, FolderBrowser.Use use, Runnable again) {
        SaveBrowse browser = new SaveBrowse(a, "请选择存档目录", again);
        TextView summary = Look.text(a, message, 14, Look.CREAM, false);
        summary.setPadding(browser.pad, browser.pad, browser.pad, browser.pad);
        browser.box.addView(summary);
        List<String> labels = new ArrayList<>();
        for (File f : found) labels.add("▸  " + f.getAbsolutePath());
        browser.rows(labels);
        browser.list.setOnItemClickListener((p, v, i, id) -> browser.close(() -> use.folder(found.get(i))));
        browser.show(browser.action("重新选择", false, again));
    }

    static void open(Activity a, File at, String label, boolean textures, FolderBrowser.Use use, Runnable back) {
        List<File> roots = FolderBrowser.roots(a, false);
        File home = AppHome.home(a);
        if (!roots.contains(home)) roots.add(home);
        File dir = at.toPath().normalize().toFile();
        File root = null;
        for (File r : roots)
            if (dir.toPath().startsWith(r.toPath()) && (root == null || r.getPath().length() > root.getPath().length()))
                root = r;
        if (root == null) dir = root = roots.get(0);
        File here = dir;
        FolderBrowser.Use go = next -> open(a, next, label, textures, use, back);
        boolean top = here.equals(root);
        Runnable up = top ? back : () -> go.folder(here.getParentFile());
        SaveBrowse b = new SaveBrowse(a, "更改目录　·　" + label, up);
        LinearLayout tabs = new LinearLayout(a);
        for (int i = 0; i < roots.size(); i++) {
            File r = roots.get(i);
            String tab = r.equals(home) ? "应用目录" : i == 0 ? "内部存储" : "SD 卡 " + i;
            tabs.addView(b.action(tab, r.equals(root), () -> go.folder(r)), new LinearLayout.LayoutParams(0, -2, 1));
        }
        b.box.addView(tabs);
        LinearLayout bar = new LinearLayout(a);
        bar.setGravity(Gravity.CENTER_VERTICAL);
        bar.addView(b.action(top ? "返回" : "上一级", false, up));
        TextView path = Look.text(a, here.getAbsolutePath(), 13, Look.CREAM, false);
        path.setPadding(b.pad, 0, 0, 0);
        path.setSingleLine(true);
        path.setEllipsize(android.text.TextUtils.TruncateAt.MIDDLE);
        path.setOnClickListener(v -> Toast.makeText(a, here.getAbsolutePath(), Toast.LENGTH_LONG).show());
        bar.addView(path, new LinearLayout.LayoutParams(0, -2, 1));
        b.box.addView(bar);
        TextView apply = b.action(textures ? "使用此材质目录" : "查找" + label + "\n搜索当前目录及所有子文件夹",
                true, () -> use.folder(here));
        apply.setEnabled(false);
        b.rows(java.util.Collections.singletonList("正在读取目录…"));
        b.show(apply);
        Thread worker = new Thread(() -> b.read(here, apply, go), "gear-list-folder");
        b.dialog.setOnDismissListener(d -> worker.interrupt());
        worker.start();
    }

    private void read(File dir, TextView apply, FolderBrowser.Use go) {
        List<File> folders = new ArrayList<>();
        List<File> files = new ArrayList<>();
        boolean ok = false;
        try {
            File[] entries = Files.isSymbolicLink(dir.toPath()) ? null : dir.listFiles();
            if (entries != null) {
                for (File f : entries) {
                    if (Thread.currentThread().isInterrupted()) return;
                    if (!Files.isSymbolicLink(f.toPath()) && f.isDirectory()) folders.add(f);
                    else files.add(f);
                }
                folders.sort((x, y) -> x.getName().compareToIgnoreCase(y.getName()));
                files.sort((x, y) -> x.getName().compareToIgnoreCase(y.getName()));
                ok = true;
            }
        } catch (SecurityException ignored) {}
        final boolean readable = ok;
        List<String> labels = new ArrayList<>();
        if (readable) {
            for (File f : folders) labels.add("▸  " + f.getName() + "　　文件夹　›");
            for (File f : files) labels.add("•  " + f.getName() + "　　文件");
            if (labels.isEmpty()) labels.add("（空目录）");
        } else labels.add("无法读取此目录，请检查权限或选择其他目录。");
        a.runOnUiThread(() -> {
            if (a.isFinishing() || a.isDestroyed() || !dialog.isShowing()) return;
            rows(labels);
            apply.setEnabled(readable);
            if (!readable) return;
            list.setOnItemClickListener((p, v, i, id) -> {
                if (i < folders.size()) close(() -> go.folder(folders.get(i)));
                else if (!files.isEmpty()) Toast.makeText(a, "文件仅供查看，请选择所在文件夹", Toast.LENGTH_SHORT).show();
            });
        });
    }
}
