package com.mh4u.port;

import android.app.Activity;
import android.app.Dialog;
import android.content.Context;
import android.graphics.Color;
import android.graphics.drawable.ColorDrawable;
import android.net.Uri;
import android.os.Environment;
import android.provider.DocumentsContract;
import android.util.DisplayMetrics;
import android.view.Gravity;
import android.view.Window;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;

import java.io.File;
import java.io.FileFilter;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;

/**
 * The game's browser for files and folders on shared storage. The Android picker remains available for locations
 * supplied by a document provider, and pathOf turns supported folder results into local paths.
 */
final class FolderBrowser {
    /** What the screen looks for: a folder that holds it gets a ✓. */
    interface Mark { boolean holds(File dir); }
    /** The line under the path for the folder shown. */
    interface Hint { String text(File dir, boolean holds); }
    interface Use { void folder(File path); }

    private FolderBrowser() {}

    /**
     * The storage roots: the phone's own and each SD card's (from the app's folders on them). `writable` (the save
     * folder): an SD card only when the game can write in it (AppHome.probe). Android 9 and 10 never let an app write on
     * a removable card outside its own folder there, so every folder of it would only be refused once chosen.
     */
    static List<File> roots(Context c, boolean writable) {
        List<File> out = new ArrayList<>();
        out.add(Environment.getExternalStorageDirectory());
        File[] mine = c.getExternalFilesDirs(null);
        if (mine != null)
            for (File f : mine) {
                if (f == null) continue;
                String p = f.getAbsolutePath();
                int cut = p.indexOf("/Android/data/");
                if (cut <= 0) continue;
                File root = new File(p.substring(0, cut));
                if (!root.equals(out.get(0)) && root.isDirectory() && (!writable || AppHome.probe(root) == 0)) out.add(root);
            }
        return out;
    }

    /** A picked folder as a plain path (null: a provider with no real folder behind it, Drive and the like). */
    static File pathOf(Uri tree) {
        try {
            String id = DocumentsContract.getTreeDocumentId(tree);
            String authority = tree.getAuthority();
            if ("com.android.providers.downloads.documents".equals(authority) && id.startsWith("raw:"))
                return new File(id.substring(4));
            if (!"com.android.externalstorage.documents".equals(authority)) return null;
            int colon = id.indexOf(':');
            if (colon < 0) return null;
            String volume = id.substring(0, colon), rest = id.substring(colon + 1);
            File base = "primary".equalsIgnoreCase(volume) ? Environment.getExternalStorageDirectory() : new File("/storage", volume);
            return rest.isEmpty() ? base : new File(base, rest);
        } catch (Exception e) {
            return null;
        }
    }

    /**
     * Opens the browser at `at` (null: the phone's storage). `use` gets the folder shown when "Use this folder" is
     * pressed; `system` (may be null) opens Android's picker instead. `writable`: the game will write in the folder
     * chosen (the save folder), so only the storage it can write on is offered (roots).
     */
    static Dialog open(Activity a, File at, String title, Mark mark, Hint hint, Use use, Runnable system, boolean writable) {
        return open(a, at, title, mark, hint, use, system, writable, null);
    }

    /** Recognized extensions sort first, and other files remain selectable for content validation. */
    static Dialog openFile(Activity a, String title, String formats, FileFilter preferred, Use use, Runnable system) {
        return open(a, null, title, dir -> false, (dir, holds) -> formats, use, system, false, preferred);
    }

    private static Dialog open(Activity a, File at, String title, Mark mark, Hint hint, Use use, Runnable system,
                               boolean writable, FileFilter preferred) {
        return open(a, at, title, mark, hint, use, system, writable, preferred, false);
    }

    /** Let the user's file manager open the live directory without changing the path setting. */
    static void viewDirectory(Activity a, File current) {
        try {
            File dir = PathRules.directory(current, false);
            for (File volume : roots(a, false)) {
                File base = volume.getCanonicalFile();
                if (!dir.toPath().startsWith(base.toPath())) continue;
                String id = volume.equals(Environment.getExternalStorageDirectory()) ? "primary" : volume.getName();
                Uri uri = DocumentsContract.buildDocumentUri("com.android.externalstorage.documents",
                        id + ":" + base.toPath().relativize(dir.toPath()));
                android.content.Intent view = new android.content.Intent(android.content.Intent.ACTION_VIEW)
                        .setDataAndType(uri, DocumentsContract.Document.MIME_TYPE_DIR)
                        .putExtra(DocumentsContract.EXTRA_INITIAL_URI, uri);
                a.startActivity(android.content.Intent.createChooser(view, "打开目录"));
                return;
            }
        } catch (java.io.IOException | RuntimeException ignored) {
            // Missing volumes, private locations and blocked viewers fall back to a visible path.
        }
        TowerPanel.show(a, "打开目录", current.getAbsolutePath(), "无法请求外部访问此目录。请检查存储位置和权限。",
                null, null, "返回", null);
    }

    static Dialog openFileAt(Activity a, File at, String title, String formats, FileFilter preferred, Use use) {
        return open(a, at, title, dir -> false, (dir, holds) -> formats, use, null, false, preferred, true);
    }

    private static boolean contains(File root, File dir) {
        return dir.getAbsoluteFile().toPath().normalize().startsWith(root.getAbsoluteFile().toPath().normalize());
    }

    private static Dialog open(Activity a, File at, String title, Mark mark, Hint hint, Use use, Runnable system,
                               boolean writable, FileFilter preferred, boolean exact) {
        boolean files = preferred != null;
        boolean es = Look.es();
        List<File> roots = roots(a, writable);
        File app = AppHome.home(a);
        if (exact && !roots.contains(app) && app.isDirectory()) roots.add(app);
        int pad = Look.dp(a, 12);
        LinearLayout box = new LinearLayout(a);
        box.setOrientation(LinearLayout.VERTICAL);
        box.setBackground(Look.plate(a, Look.PANEL, 8));
        box.setPadding(pad, pad, pad, pad);
        TextView head = Look.text(a, title, 17, Look.GOLD, true);
        head.setGravity(Gravity.CENTER);
        box.addView(head);
        Dialog d = new Dialog(a);
        // the roots, as tabs
        LinearLayout tabs = new LinearLayout(a);
        tabs.setGravity(Gravity.CENTER);
        File dir = at != null && (exact || at.isDirectory()) ? at : roots.get(0);
        File root = null;
        for (File r : roots) if (contains(r, dir) && (root == null || root.getPath().length() < r.getPath().length())) root = r;
        if (root == null && exact && at != null && dir.getParentFile() != null) {
            // A previously selected removable volume may be absent. Keep that path visible without exposing /data or /.
            root = dir;
            roots.add(root);
        }
        if (root == null) dir = root = roots.get(0);
        for (int i = 0; i < roots.size(); i++) {
            File r = roots.get(i);
            Button t = Look.button(a, exact && r.equals(app) ? "应用目录" :
                    exact && r.equals(at) && !r.isDirectory() ? "当前目录" : i == 0 ? (es ? "Memoria interna" : "内部存储")
                                             : (es ? "Tarjeta SD" : "SD 卡") + (roots.size() > 2 ? " " + i : ""), r.equals(root));
            t.setOnClickListener(v -> { d.dismiss(); open(a, r, title, mark, hint, use, system, writable, preferred, exact); });
            LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(LinearLayout.LayoutParams.WRAP_CONTENT, Look.dp(a, 40));
            lp.setMargins(Look.dp(a, 4), Look.dp(a, 6), Look.dp(a, 4), Look.dp(a, 4));
            tabs.addView(t, lp);
        }
        box.addView(tabs);
        String shown = exact ? dir.getAbsolutePath() : dir.getAbsolutePath().substring(root.getAbsolutePath().length());
        TextView where = Look.text(a, shown.isEmpty() ? "/" : shown, 13, Look.CREAM, false);
        where.setPadding(Look.dp(a, 4), Look.dp(a, 2), Look.dp(a, 4), Look.dp(a, 4));
        box.addView(where);
        boolean holds = mark.holds(dir);
        TextView line = Look.text(a, hint.text(dir, holds), 13, holds ? Look.GOLD : Look.CREAM, holds);
        line.setPadding(Look.dp(a, 4), 0, Look.dp(a, 4), Look.dp(a, 6));
        box.addView(line);
        // the folders here
        LinearLayout list = new LinearLayout(a);
        list.setOrientation(LinearLayout.VERTICAL);
        final File here = dir;
        if (!dir.equals(root)) {
            Button up = Look.button(a, "⬑  " + (es ? "Subir" : "上一级"), false);
            up.setGravity(Gravity.START | Gravity.CENTER_VERTICAL);
            up.setOnClickListener(v -> { d.dismiss(); open(a, here.getParentFile(), title, mark, hint, use, system, writable, preferred, exact); });
            list.addView(up, rowParams(a));
        }
        File[] kids;
        try {
            kids = dir.listFiles(f -> f.isDirectory()
                    ? !f.getName().startsWith(".") && (!exact || !java.nio.file.Files.isSymbolicLink(f.toPath()))
                    : files && f.isFile() && (!exact || !java.nio.file.Files.isSymbolicLink(f.toPath()) && preferred.accept(f)));
        } catch (SecurityException e) {
            kids = null;
        }
        if (exact && kids == null) line.setText("此目录不可读取。请检查存储权限或选择其他目录。");
        if (kids != null) {
            Arrays.sort(kids, (x, y) -> {
                int order = files ? Integer.compare(fileOrder(x, preferred), fileOrder(y, preferred)) : 0;
                return order != 0 ? order : x.getName().compareToIgnoreCase(y.getName());
            });
            for (File k : kids) {
                boolean folder = k.isDirectory();
                boolean has = !files && mark.holds(k);
                String prefix = folder ? (has ? "✓  " : "▸  ") : "";
                Button b = Look.button(a, prefix + k.getName(), has || files && !folder && preferred.accept(k));
                b.setGravity(Gravity.START | Gravity.CENTER_VERTICAL);
                b.setOnClickListener(v -> {
                    d.dismiss();
                    if (folder) open(a, k, title, mark, hint, use, system, writable, preferred, exact);
                    else use.folder(k);
                });
                list.addView(b, rowParams(a));
            }
        }
        if (kids == null || kids.length == 0) {
            String empty = files ? (es ? "(no hay archivos ni carpetas)" : "（没有文件或子文件夹）")
                    : (es ? "(no hay carpetas)" : "（没有子文件夹）");
            TextView none = Look.text(a, empty, 13, Look.CREAM, false);
            none.setPadding(Look.dp(a, 6), Look.dp(a, 8), Look.dp(a, 6), Look.dp(a, 8));
            list.addView(none);
        }
        ScrollView scroll = new ScrollView(a);
        scroll.addView(list);
        box.addView(scroll, new LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, 0, 1));
        // use it, Android's picker, cancel
        LinearLayout row = new LinearLayout(a);
        row.setGravity(Gravity.CENTER);
        row.setPadding(0, Look.dp(a, 8), 0, 0);
        Button ok = files ? null : Look.button(a, es ? "Usar esta carpeta" : "使用此文件夹", true);
        if (ok != null) {
            if (exact && kids == null) ok.setEnabled(false);
            ok.setOnClickListener(v -> { d.dismiss(); use.folder(here); });
            row.addView(ok, buttonParams(a));
        }
        if (system != null) {
            String label = es ? "Selector de Android" : files ? "系统文件选择器" : "系统文件夹选择器";
            Button other = Look.button(a, label, false);
            other.setOnClickListener(v -> { d.dismiss(); system.run(); });
            row.addView(other, buttonParams(a));
        }
        Button cancel = Look.button(a, es ? "Cancelar" : "取消", false);
        cancel.setOnClickListener(v -> d.dismiss());
        row.addView(cancel, buttonParams(a));
        box.addView(row);
        d.requestWindowFeature(Window.FEATURE_NO_TITLE);
        d.setContentView(box);
        Window w = d.getWindow();
        if (w != null) {
            w.setBackgroundDrawable(new ColorDrawable(Color.TRANSPARENT));
            DisplayMetrics m = a.getResources().getDisplayMetrics();
            w.setLayout(Math.min(Look.dp(a, 640), (int) (m.widthPixels * .92f)), (int) (m.heightPixels * .92f));
        }
        if (exact) d.setOnKeyListener((dialog, code, event) -> {
            if (code != android.view.KeyEvent.KEYCODE_BUTTON_B && code != android.view.KeyEvent.KEYCODE_ESCAPE) return false;
            if (event.getAction() == android.view.KeyEvent.ACTION_UP) d.dismiss();
            return true;
        });
        d.show();
        if (ok != null && ok.isEnabled()) ok.requestFocus();
        else if (exact) cancel.requestFocus();
        return d;
    }

    private static int fileOrder(File file, FileFilter preferred) {
        if (file.isDirectory()) return 0;
        return preferred.accept(file) ? 1 : 2;
    }

    private static LinearLayout.LayoutParams rowParams(Context c) {
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, Look.dp(c, 42));
        lp.setMargins(0, Look.dp(c, 3), 0, Look.dp(c, 3));
        return lp;
    }

    private static LinearLayout.LayoutParams buttonParams(Context c) {
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(LinearLayout.LayoutParams.WRAP_CONTENT, Look.dp(c, 44));
        lp.setMargins(Look.dp(c, 5), 0, Look.dp(c, 5), 0);
        return lp;
    }
}
