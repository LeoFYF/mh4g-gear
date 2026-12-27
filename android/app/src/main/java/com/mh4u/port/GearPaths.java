package com.mh4u.port;

import android.app.Activity;
import android.app.Dialog;
import android.content.Context;
import android.content.Intent;
import android.graphics.Color;
import android.graphics.drawable.ColorDrawable;
import android.view.Gravity;
import android.view.KeyEvent;
import android.view.Window;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;
import android.widget.Toast;

import java.io.File;
import java.io.IOException;

/** Entry points from GameActivity and the pre-game launcher. Modes: main, extra, textures. */
public final class GearPaths {
    private GearPaths() {}
    private static final String[] LABELS = {"主存档", "副存档", "材质"};
    private static final String[] DISPLAY = {"MH4G_MAIN_SAVE_DISPLAY", "MH4G_EXTRA_SAVE_DISPLAY", "MH4G_TEXTURES_DISPLAY"};

    private static boolean alive(Activity a) { return a != null && !a.isFinishing() && !a.isDestroyed(); }

    private static File path(Context c, int mode) {
        return mode == 2 ? ImportCenter.textures(c) : SaveParts.requested(c, mode == 1);
    }

    static void syncDisplay(Context c) {
        for (int mode = 0; mode < DISPLAY.length; mode++) {
            try {
                android.system.Os.setenv(DISPLAY[mode], path(c, mode).getAbsolutePath(), true);
            } catch (android.system.ErrnoException | SecurityException e) {
                android.util.Log.w("MH4G", "Unable to display the selected directory", e);
            }
        }
    }

    public static void showSaves() { showSaves(org.libsdl.app.SDLActivity.getContext()); }
    public static void showSaves(Activity a) {
        if (a != null) a.runOnUiThread(() -> { if (alive(a)) list(a, null, null); });
    }

    public static void pick(int mode) { pick(org.libsdl.app.SDLActivity.getContext(), mode); }
    public static void pick(Activity a, int mode) {
        if (mode < 0 || mode >= LABELS.length || a == null) return;
        a.runOnUiThread(() -> { if (alive(a)) browse(a, mode, () -> {}); });
    }

    static void recover(Activity a, Runnable retry, Runnable back) {
        if (alive(a)) list(a, retry, back);
    }

    private static void list(Activity a, Runnable retry, Runnable cancel) {
        Dialog dialog = new Dialog(a);
        dialog.requestWindowFeature(Window.FEATURE_NO_TITLE);
        LinearLayout panel = new LinearLayout(a);
        panel.setOrientation(LinearLayout.VERTICAL);
        int pad = Look.dp(a, 12);
        panel.setPadding(pad, pad, pad, pad);
        panel.setBackground(Look.plate(a, Look.WINE, 8));
        TextView heading = Look.text(a, "存档管理", 19, Look.GOLD, true);
        heading.setGravity(Gravity.CENTER);
        panel.addView(heading);
        Button[] paths = {Look.button(a, "", true), Look.button(a, "", true)};
        Runnable refresh = () -> {
            for (int mode = 0; mode < 2; mode++) {
                File selected = path(a, mode);
                String suffix = selected.equals(SaveParts.target(a, mode == 1)) ? "" : "  ·  重启后生效";
                paths[mode].setText(LABELS[mode] + suffix + "\n" + selected.getAbsolutePath());
            }
        };
        for (int mode = 0; mode < 2; mode++) {
            final int id = mode;
            Button button = paths[mode];
            button.setGravity(Gravity.START | Gravity.CENTER_VERTICAL);
            button.setSingleLine(false);
            button.setPadding(pad, pad / 2, pad, pad / 2);
            button.setOnClickListener(v -> browse(a, id, refresh));
            panel.addView(button, row(a));
        }
        refresh.run();
        Button export = Look.button(a, "导出存档", false);
        export.setOnClickListener(v -> a.startActivity(new Intent(a, SaveActivity.class)
                .putExtra(SaveActivity.EXTRA_EXPORT, true)));
        if (retry == null) panel.addView(export, row(a));
        else {
            Button resume = Look.button(a, "检查并继续", true);
            resume.setOnClickListener(v -> {
                dialog.setOnDismissListener(null);
                dialog.dismiss();
                retry.run();
            });
            panel.addView(resume, row(a));
            dialog.setOnDismissListener(d -> cancel.run());
        }
        Button back = Look.button(a, "返回", false);
        back.setOnClickListener(v -> dialog.dismiss());
        panel.addView(back, row(a));
        ScrollView scroll = new ScrollView(a);
        scroll.addView(panel);
        dialog.setContentView(scroll);
        dialog.setOnKeyListener((d, key, event) -> {
            if (key != KeyEvent.KEYCODE_BUTTON_B && key != KeyEvent.KEYCODE_ESCAPE) return false;
            if (event.getAction() == KeyEvent.ACTION_UP) d.dismiss();
            return true;
        });
        dialog.show();
        Window window = dialog.getWindow();
        if (window != null) {
            window.setBackgroundDrawable(new ColorDrawable(Color.TRANSPARENT));
            window.setLayout(Math.min(Look.dp(a, 650), (int) (a.getResources().getDisplayMetrics().widthPixels * .92f)),
                    android.view.WindowManager.LayoutParams.WRAP_CONTENT);
        }
        paths[0].requestFocus();
    }

    private static LinearLayout.LayoutParams row(Context c) {
        LinearLayout.LayoutParams params = new LinearLayout.LayoutParams(-1, -2);
        params.topMargin = Look.dp(c, 7);
        return params;
    }

    private static void browse(Activity a, int mode, Runnable refresh) {
        File start = path(a, mode);
        String name = LABELS[mode];
        String hint = "选择读取" + (mode == 2 ? "材质包" : name) + "的文件夹";
        FolderBrowser.openRead(a, start, "选择" + name + "读取目录", hint, chosen -> {
            if (!alive(a)) return;
            String message = "当前目录\n" + start.getAbsolutePath() + "\n\n所选目录\n" + chosen.getAbsolutePath() +
                    "\n\n重启后生效。不会复制、移动或覆盖原文件。";
            if (mode != 2) message += "\n游戏之后会在所选目录中读写存档。";
            if (mode != 2 && SaveParts.staged(a)) message += "\n旧版导入和切换会暂停，暂存文件原样保留。";
            Look.notice(a, "确认" + name + "读取目录", message,
                    new Look.Choice("确认更改", true, () -> apply(a, mode, chosen, refresh)),
                    new Look.Choice("取消", false, null));
        });
    }

    private static void apply(Activity a, int mode, File chosen, Runnable refresh) {
        Dialog wait = Look.notice(a, "正在检查" + LABELS[mode] + "目录", chosen.getAbsolutePath());
        Context context = a.getApplicationContext();
        new Thread(() -> {
            String failure = null;
            try {
                if (mode == 2) writeTextures(context, chosen);
                else SaveParts.requestPath(context, mode == 1, chosen);
            } catch (IOException | RuntimeException e) {
                failure = e.getMessage() == null ? "无法读取这个目录。请检查文件与存储权限。" : e.getMessage();
            }
            final String error = failure;
            a.runOnUiThread(() -> {
                if (!alive(a)) return;
                wait.dismiss();
                if (error != null) {
                    Look.notice(a, LABELS[mode] + "读取目录", error, new Look.Choice("返回", true, null));
                    return;
                }
                syncDisplay(a);
                refresh.run();
                Toast.makeText(a, "已确认" + LABELS[mode] + "目录，重启后生效", Toast.LENGTH_SHORT).show();
            });
        }, "gear-read-directory").start();
    }

    static void writeTextures(Context c, File chosen) throws IOException {
        for (File root : FolderBrowser.roots(c, false))
            if (root.getCanonicalFile().equals(chosen.getCanonicalFile()))
                throw new IOException("请选择具体的材质包目录。");
        File home = AppHome.home(c);
        File value = PathRules.textures(chosen, SaveParts.requested(c, false), SaveParts.requested(c, true), home);
        if (PathRules.overlap(value, SaveParts.target(c, false)) || PathRules.overlap(value, SaveParts.target(c, true)))
            throw new IOException("存档与材质需要各自独立的目录。");
        synchronized (SaveParts.class) {
            if (PathRules.overlap(value, SaveParts.requested(c, false)) || PathRules.overlap(value, SaveParts.requested(c, true)))
                throw new IOException("存档与材质需要各自独立的目录。");
            if (!value.equals(ImportCenter.textures(c)))
                ImportCenter.atomicText(new File(home, "textures_folder.txt"), value.getAbsolutePath());
        }
    }
}
