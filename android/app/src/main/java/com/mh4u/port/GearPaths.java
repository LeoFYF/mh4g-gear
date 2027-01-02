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

    private static final String QUEST_TITLE = "原版配信任务";

    public static void showOriginalQuests() {
        Activity a = org.libsdl.app.SDLActivity.getContext();
        if (a == null) return;
        a.runOnUiThread(() -> {
            if (!alive(a)) return;
            File current = SaveParts.target(a, true);
            TowerPanel.show(a, QUEST_TITLE, new File(current, "user").getAbsolutePath(),
                    "导入原版汉化配信任务，覆盖现在配信任务", null, null, "导入", () -> importOriginal(a, current));
        });
    }

    private static void importOriginal(Activity a, File current) {
        Dialog wait = Look.notice(a, QUEST_TITLE, "正在校验并导入任务…");
        Context c = a.getApplicationContext();
        new Thread(() -> {
            String result;
            try (java.io.InputStream stream = c.getAssets().open("original-quests.zip")) {
                if (!current.equals(SaveParts.target(c, true)))
                    throw new IOException("当前副存档已切换，请重新确认。");
                result = OriginalQuests.install(stream, current, SaveParts.target(c, false));
            } catch (IOException | RuntimeException e) {
                result = "导入失败。"+(e.getMessage() == null ? "请检查存储权限和剩余空间。" : e.getMessage());
            }
            final String message = result;
            a.runOnUiThread(() -> {
                if (!alive(a)) return;
                wait.dismiss();
                TowerPanel.show(a, QUEST_TITLE, null, message, null, null, "返回", null);
            });
        }, "gear-original-quests").start();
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

    private static File textureAtOpen;

    private static File active(Activity a, int mode) {
        if (mode != 2) return SaveParts.target(a, mode == 1);
        String loaded = android.system.Os.getenv("MH4N_TEXTURE_PACKS");
        if (loaded != null && !loaded.isEmpty()) return new File(loaded);
        // Disabled packs have no runtime variable. Preserve their initial path across repeated picks.
        if (textureAtOpen == null) textureAtOpen = ImportCenter.textures(a);
        return textureAtOpen;
    }

    private static void browse(Activity a, int mode, Runnable refresh) {
        File current = active(a, mode);
        File selected = path(a, mode);
        String pending = current.equals(selected) ? null : "重启后生效\n" + selected.getAbsolutePath();
        TowerPanel.show(a, LABELS[mode], current.getAbsolutePath(), pending,
                "打开目录", () -> FolderBrowser.viewDirectory(a, current),
                "更改目录", () -> change(a, mode, selected, refresh), true);
    }

    private static void change(Activity a, int mode, File start, Runnable refresh) {
        if (!alive(a)) return;
        SaveBrowse.open(a, start, LABELS[mode], mode == 2, here -> {
            Runnable again = () -> change(a, mode, here, refresh);
            if (mode == 2) confirm(a, mode, here, refresh, again, "");
            else search(a, mode, here, refresh, again);
        }, () -> browse(a, mode, refresh));
    }

    private static SaveBrowseSearch finder(Context c, int mode) throws IOException {
        boolean extra = mode == 1;
        File other = SaveParts.staged(c) ? SaveParts.target(c, !extra) : SaveParts.requested(c, !extra);
        return new SaveBrowseSearch(extra, AppHome.home(c).getCanonicalFile(), other,
                SaveParts.target(c, extra), ImportCenter.textures(c));
    }

    private static void search(Activity a, int mode, File here, Runnable refresh, Runnable again) {
        String title = "查找" + LABELS[mode];
        Dialog wait = Look.notice(a, title, "正在搜索当前目录及所有子文件夹…\n" + here,
                new Look.Choice("取消", false, again));
        Context c = a.getApplicationContext();
        Thread worker = new Thread(() -> {
            try {
                SaveBrowseSearch result = finder(c, mode);
                result.scan(here);
                if (Thread.currentThread().isInterrupted()) return;
                int count = result.matches.size();
                String skipped = result.skipped == 0 ? "" : "\n已跳过 " + result.skipped + " 个无法读取的项目。";
                a.runOnUiThread(() -> {
                    if (!alive(a) || !wait.isShowing()) return;
                    wait.dismiss();
                    FolderBrowser.Use select = dir -> confirm(a, mode, dir, refresh, again, skipped);
                    if (count == 0) {
                        TowerPanel.show(a, title, here.getAbsolutePath(),
                                "未找到匹配的" + LABELS[mode] + "，请检查文件、地区和读写权限。" + skipped,
                                null, null, "重新选择", again);
                    } else if (count == 1) select.folder(result.matches.get(0));
                    else SaveBrowse.choose(a, "找到 " + count + " 份" + LABELS[mode] + "，请选择要使用的目录。" + skipped,
                            result.matches, select, again);
                });
            } catch (IOException | RuntimeException e) {
                a.runOnUiThread(() -> {
                    if (!alive(a) || !wait.isShowing()) return;
                    wait.dismiss();
                    TowerPanel.show(a, title, here.getAbsolutePath(), "搜索未完成，请检查存储权限或选择其他目录。",
                            null, null, "重新选择", again);
                });
            }
        }, "gear-find-save");
        wait.setOnDismissListener(d -> worker.interrupt());
        worker.start();
    }

    private static void confirm(Activity a, int mode, File chosen, Runnable refresh, Runnable again, String skipped) {
        String message = "所选目录\n" + chosen.getAbsolutePath() + "\n\n下次启动时使用所选目录。不会移动或覆盖原文件。";
        if (mode != 2) {
            message += "\n游戏之后会在所选目录中读写存档。";
            if (SaveParts.staged(a)) message += "\n旧版导入和切换会暂停，暂存文件原样保留。";
        }
        TowerPanel.show(a, "使用此" + LABELS[mode] + "目录", active(a, mode).getAbsolutePath(), message + skipped,
                "重新选择", again, "使用此目录", () -> apply(a, mode, chosen, refresh, again));
    }

    private static void apply(Activity a, int mode, File chosen, Runnable refresh, Runnable again) {
        Dialog wait = Look.notice(a, "正在检查" + LABELS[mode] + "目录", chosen.getAbsolutePath());
        Context context = a.getApplicationContext();
        new Thread(() -> {
            String failure = null;
            try {
                if (mode == 2) writeTextures(context, chosen);
                else {
                    finder(context, mode).recheck(chosen);
                    SaveParts.requestPath(context, mode == 1, chosen);
                }
            } catch (IOException | RuntimeException e) {
                failure = e.getMessage() == null ? "无法读取这个目录。请检查文件与存储权限。" : e.getMessage();
            }
            final String error = failure;
            a.runOnUiThread(() -> {
                if (!alive(a)) return;
                wait.dismiss();
                if (error != null) {
                    TowerPanel.show(a, LABELS[mode] + "读取目录", null, error, null, null, "重新选择", again);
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
