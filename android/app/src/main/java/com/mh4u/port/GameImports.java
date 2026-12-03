// AI水印：AI_GEN_WATERMARK::GNL#GPT6#cdo_mkt#20261203#WRITE#分开选择本体补丁和游戏库
package com.mh4u.port;

import android.app.Activity;
import android.content.Context;
import android.content.Intent;
import android.net.Uri;
import android.provider.DocumentsContract;
import android.provider.OpenableColumns;
import android.widget.LinearLayout;

import java.io.File;
import java.io.IOException;
import java.io.InputStream;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.StandardCopyOption;

final class GameImports {
    private static final int FIRST_PICK = 31;
    private static final String[] KEYS = {"base", "update", "library"};
    private static final String[] FILES = {"base.cci", "update.cia", GameFolderActivity.LIBRARY};
    private static final String[] LABELS = {"导入游戏本体", "导入补丁", "导入游戏库"};

    private GameImports() {}

    static File folder(Context c, File saved) {
        return saved != null ? saved : new File(AppHome.home(c), "game_files");
    }

    private static android.content.SharedPreferences prefs(Context c) {
        return c.getSharedPreferences("game_imports", Context.MODE_PRIVATE);
    }

    static File[] inputs(Context c, File[] found) {
        for (int i = 0; i < KEYS.length; ++i) found[i] = input(c, i, found[i]);
        return found;
    }

    static File input(Context c, int kind, File fallback) {
        String path = prefs(c).getString(KEYS[kind], "");
        return path.isEmpty() ? fallback : new File(path);
    }

    static boolean prepared(File[] inputs, File source) throws IOException {
        if (inputs[0] == null || inputs[1] == null || inputs[2] == null || !inputs[2].canRead()) return false;
        String[] lines = new String(Files.readAllBytes(source.toPath()), StandardCharsets.UTF_8).split("\n");
        for (int i = 0; i < 2; ++i) {
            File file = inputs[i];
            if (!file.canRead() || file.lastModified() > source.lastModified()
                    || !java.util.Arrays.asList(lines).contains(KEYS[i] + "=" + file.getAbsolutePath())) return false;
        }
        return true;
    }

    static void show(GameFolderActivity a) {
        File folder = folder(a, a.saved());
        File[] files = a.contents(folder);
        LinearLayout content = ImportCenter.page(a, "游戏文件");
        for (int i = 0; i < LABELS.length; ++i) {
            final int kind = i;
            LinearLayout row = ImportCenter.row(a, content);
            ImportCenter.button(a, row, LABELS[i], () -> pick(a, kind));
            if (i == 2) {
                a.buildHere = ImportCenter.button(a, row, "创建游戏库", () -> build(a, folder, files));
                a.buildHere.setEnabled(readable(files[0]) && readable(files[1]));
            }
            String name = prefs(a).getString(KEYS[i] + "_name", "");
            content.addView(Look.text(a, readable(files[i]) ? (name.isEmpty() ? files[i].getName() : name) : "尚未选择",
                    13, Look.CREAM, false));
        }
        a.status = Look.text(a, "", 14, Look.GOLD, false);
        content.addView(a.status);
        LinearLayout actions = ImportCenter.row(a, content);
        a.pick = ImportCenter.button(a, actions, a.change ? "检查并应用" : "开始游戏", () -> {
            if (!folder.isDirectory() && !folder.mkdirs()) {
                message(a, "无法创建游戏目录");
                return;
            }
            if (busy(a)) return;
            a.getWindow().getDecorView().setTag(android.R.id.custom, true);
            a.verify(folder);
        });
        a.pick.setEnabled(readable(files[0]) && readable(files[1]) && readable(files[2]));
        ImportCenter.button(a, actions, "存档管理", () -> ImportCenter.open(a, ImportCenter.SAVES));
        ImportCenter.button(a, actions, "自定义材质", () -> ImportCenter.open(a, ImportCenter.TEXTURES));
        LinearLayout options = ImportCenter.row(a, content);
        ImportCenter.button(a, options, "手动检测更新", () -> GearUpdates.checkNow(a));
        if (!a.hasAccess()) ImportCenter.button(a, options, "共享存储权限", () -> ImportCenter.storagePermission(a));
    }

    private static boolean readable(File file) {
        return file != null && file.isFile() && file.canRead();
    }

    private static void build(GameFolderActivity a, File folder, File[] files) {
        if (busy(a)) return;
        if (!readable(files[0]) || !readable(files[1])) return;
        if (!folder.isDirectory() && !folder.mkdirs()) {
            message(a, "无法创建构建目录");
            return;
        }
        a.buildFolder = folder;
        a.startActivityForResult(new Intent(a, BuilderActivity.class)
                .putExtra(BuilderActivity.EXTRA_FOLDER, folder.getAbsolutePath()), 3);
    }

    static void buildFinished(Context c, File dir) {
        BuilderService.Job job = BuilderService.job;
        if (dir != null && "done".equals(job.status) && dir.getAbsolutePath().equals(job.folder)
                && new File(dir, GameFolderActivity.LIBRARY).isFile()) {
            prefs(c).edit().remove("library").remove("library_name").commit();
        }
    }

    private static boolean busy(GameFolderActivity a) {
        return Boolean.TRUE.equals(a.getWindow().getDecorView().getTag(android.R.id.custom));
    }

    static void verified(GameFolderActivity a) {
        a.getWindow().getDecorView().setTag(android.R.id.custom, null);
    }

    private static void pick(GameFolderActivity a, int kind) {
        if (busy(a)) return;
        if (BuilderService.busy()) {
            message(a, "请等当前 SO 构建结束后再更换文件");
            return;
        }
        Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT);
        intent.addCategory(Intent.CATEGORY_OPENABLE);
        intent.setType("*/*");
        try {
            a.startActivityForResult(intent, FIRST_PICK + kind);
        } catch (android.content.ActivityNotFoundException e) {
            message(a, "找不到文件选择器");
        }
    }

    static boolean result(GameFolderActivity a, int request, int result, Intent data) {
        int kind = request - FIRST_PICK;
        if (kind < 0 || kind >= KEYS.length) return false;
        if (result != Activity.RESULT_OK || data == null || data.getData() == null) return true;
        a.getWindow().getDecorView().setTag(android.R.id.custom, true);
        a.pick.setEnabled(false);
        a.buildHere.setEnabled(false);
        a.status.setText("正在检查所选文件…");
        Uri uri = data.getData();
        new Thread(() -> {
            String outcome;
            try {
                select(a, kind, uri);
                outcome = "已选择" + LABELS[kind].substring(2);
            } catch (Exception e) {
                outcome = "无法导入。 " + e.getMessage();
            }
            String status = outcome;
            a.runOnUiThread(() -> {
                if (!a.isFinishing() && !a.isDestroyed()) {
                    a.getWindow().getDecorView().setTag(android.R.id.custom, null);
                    show(a);
                    message(a, status);
                }
            });
        }, "game-import").start();
        return true;
    }

    private static void select(GameFolderActivity a, int kind, Uri uri) throws IOException {
        File path = kind == 2 ? null : documentPath(uri);
        File managed = new File(AppHome.home(a), "game_imports");
        if (!managed.isDirectory() && !managed.mkdirs()) throw new IOException("无法创建导入目录");
        File staging = null;
        try {
            if (!readable(path)) {
                staging = File.createTempFile("picked-", ".part", managed);
                try (InputStream input = a.getContentResolver().openInputStream(uri)) {
                    if (input == null) throw new IOException("无法读取所选文件");
                    Files.copy(input, staging.toPath(), StandardCopyOption.REPLACE_EXISTING);
                }
                path = staging;
            }
            if (kind == 2) {
                if (!GameFolderActivity.looksLikeLibrary(path)) throw new IOException("请选择 Android ARM64 游戏库");
                String problem = a.libraryVersionProblem(path);
                if (problem != null) throw new IOException("游戏库不兼容。请导入此版本构建的游戏库，或点「创建游戏库」。");
            } else {
                validateInput(path, kind == 1);
            }
            String name = displayName(a, uri);
            if (staging != null) {
                File target = new File(managed, staging.getName() + "-" + FILES[kind]);
                Files.move(staging.toPath(), target.toPath());
                path = target;
            }
            if (!prefs(a).edit().putString(KEYS[kind], path.getAbsolutePath())
                    .putString(KEYS[kind] + "_name", name).commit()) {
                if (staging != null) path.delete();
                throw new IOException("无法保存选择");
            }
        } finally {
            if (staging != null) staging.delete();
        }
    }

    private static void validateInput(File path, boolean update) throws IOException {
        try (java.io.RandomAccessFile file = new java.io.RandomAccessFile(path, "r")) {
            Dump.Ncch dump = new Dump(false).find(file);
            long expected = update ? 0x0004000E0011D700L : 0x000400000011D700L;
            if (dump.programId != expected || !dump.noCrypto
                    || (update && (!dump.cia || dump.ciaTitleId != expected || dump.ciaVersion != 4096))) {
                throw new IOException(update ? "请选择已解密的日版 MH4G 1.2 更新 CIA" : "请选择已解密的日版 MH4G 本体");
            }
        } catch (Dump.Problem e) {
            throw new IOException(e.getMessage(), e);
        }
    }

    static boolean ready(Context c, File[] files) {
        File game = new File(c.getFilesDir(), "game");
        try {
            return new File(game, "code.bin").isFile() && prepared(files, new File(game, "source.txt"));
        } catch (IOException e) {
            return false;
        }
    }

    private static File documentPath(Uri uri) {
        try {
            String id = DocumentsContract.getDocumentId(uri);
            if ("com.android.providers.downloads.documents".equals(uri.getAuthority()) && id.startsWith("raw:"))
                return clean(new File(id.substring(4)));
            if (!"com.android.externalstorage.documents".equals(uri.getAuthority())) return null;
            int colon = id.indexOf(':');
            if (colon < 0) return null;
            String volume = id.substring(0, colon);
            File base = volume.equals("primary") ? android.os.Environment.getExternalStorageDirectory()
                    : new File("/storage", volume);
            return clean(new File(base, id.substring(colon + 1)));
        } catch (IllegalArgumentException e) {
            return null;
        }
    }

    private static File clean(File file) {
        String path = file.getPath();
        return path.indexOf('\n') < 0 && path.indexOf('\r') < 0 && path.equals(path.trim()) ? file : null;
    }

    private static String displayName(Context c, Uri uri) {
        try (android.database.Cursor cursor = c.getContentResolver().query(
                uri, new String[]{OpenableColumns.DISPLAY_NAME}, null, null, null)) {
            if (cursor != null && cursor.moveToFirst() && !cursor.isNull(0)) return cursor.getString(0);
        } catch (RuntimeException ignored) {
        }
        return "已选文件";
    }

    private static void message(GameFolderActivity a, String text) {
        if (a.status != null) a.status.setText(text);
    }
}
