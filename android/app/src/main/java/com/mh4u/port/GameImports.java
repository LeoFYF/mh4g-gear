// AI水印：AI_GEN_WATERMARK::GNL#GPT6#cdo_mkt#20261203#WRITE#分开选择本体补丁和游戏库
package com.mh4u.port;

import android.app.Activity;
import android.content.Context;
import android.content.Intent;
import android.net.Uri;
import android.provider.DocumentsContract;
import android.provider.OpenableColumns;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.TextView;

import java.io.File;
import java.io.FileInputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.RandomAccessFile;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.StandardCopyOption;
import java.util.Locale;

final class GameImports {
    private static final int FIRST_PICK = 31;
    private static final String[] KEYS = {"base", "update", "library"};
    private static final String[] FILES = {"base.cci", "update.cia", GameFolderActivity.LIBRARY};
    private static final String[] LABELS = {"导入游戏本体", "导入补丁", "导入游戏库"};
    private static final String[] ITEMS = {"游戏本体", "补丁", "游戏库"};
    private static final String[][] EXTENSIONS = {{".3ds", ".cci", ".cxi", ".cia"}, {".cia"}, {".so"}};
    private static final String[] FORMATS = {"已解密的日版 MH4G 本体（.3ds、.cci、.cxi 或 .cia）",
            "已解密的日版 MH4G 1.2 更新（.cia）", "兼容的 Android ARM64 游戏库（.so）"};
    private static final int MAX_UPDATE_EXEFS = 32 << 20;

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
        boolean access = ImportCenter.hasStorageAccess(a);
        LinearLayout content = ImportCenter.page(a, "游戏文件");
        ImportCenter.storageSection(a, content);
        TextView pageStatus = Look.text(a, "", 14, Look.GOLD, false);
        a.status = pageStatus;
        content.addView(pageStatus);
        TextView[] checks = new TextView[LABELS.length];
        for (int i = 0; i < LABELS.length; ++i) {
            final int kind = i;
            LinearLayout row = ImportCenter.row(a, content);
            Button select = ImportCenter.button(a, row, LABELS[i], () -> pick(a, kind));
            ImportCenter.available(select, access && !a.importBusy);
            if (i == 2) {
                a.buildHere = ImportCenter.button(a, row, "创建游戏库", () -> build(a, folder));
                ImportCenter.available(a.buildHere, false);
            }
            checks[i] = Look.text(a, "", 13, Look.CREAM, false);
            if (access) checks[i].setText("正在检测" + ITEMS[i] + "…");
            else ImportCenter.feedback(checks[i], false, "尚未检测" + ITEMS[i] + "。请先授予共享存储权限");
            content.addView(checks[i]);
        }
        LinearLayout actions = ImportCenter.row(a, content);
        a.pick = ImportCenter.button(a, actions, a.change ? "检查并应用" : "开始游戏", () -> {
            if (!canAct(a)) return;
            if (BuilderService.busy()) {
                error(a, "请等当前游戏库构建结束");
                return;
            }
            if (!folder.isDirectory() && !folder.mkdirs()) {
                error(a, "无法创建游戏目录");
                return;
            }
            begin(a);
            a.verify(folder);
        });
        ImportCenter.available(a.pick, false);
        for (int mode : new int[]{ImportCenter.SAVES, ImportCenter.TEXTURES}) {
            Button link = ImportCenter.button(a, actions, mode == ImportCenter.SAVES ? "存档管理" : "自定义材质", () -> {
                if (canAct(a)) ImportCenter.open(a, mode);
            });
            ImportCenter.available(link, access && !a.importBusy);
        }
        if (!access) return;
        new Thread(() -> {
            File[] files = a.contents(folder);
            String[] problems = problems(a, folder, files);
            boolean hooks = problems[2] == null && hasWardrobe(files[2]);
            a.runOnUiThread(() -> {
                if (a.isFinishing() || a.isDestroyed() || a.status != pageStatus) return;
                if (!ImportCenter.hasStorageAccess(a)) {
                    resume(a);
                    return;
                }
                for (int i = 0; i < KEYS.length; ++i) {
                    String name = prefs(a).getString(KEYS[i] + "_name", "");
                    boolean valid = problems[i] == null;
                    ImportCenter.feedback(checks[i], valid, valid ? "已检测到" + ITEMS[i] + "：" +
                            (i == 2 ? (hooks ? "含直接入口，幻化需启用 MOD" : "无直接入口，兼容旧标准库可通过 MOD 运行")
                                    : (name.isEmpty() ? files[i].getName() : name)) : problems[i]);
                }
                boolean buildable = problems[0] == null && problems[1] == null;
                ImportCenter.available(a.buildHere, !a.importBusy && buildable);
                ImportCenter.available(a.pick, !a.importBusy && buildable && problems[2] == null);
            });
        }, "check-game-files").start();
    }

    static void resume(GameFolderActivity a) {
        if (a.status == null) return;
        CharSequence message = a.status.getText();
        int color = a.status.getCurrentTextColor();
        android.widget.ScrollView previous = (android.widget.ScrollView) a.status.getParent().getParent();
        int scrollY = previous.getScrollY();
        show(a);
        a.status.setText(message);
        a.status.setTextColor(color);
        android.widget.ScrollView scroll = (android.widget.ScrollView) a.status.getParent().getParent();
        if (scrollY != 0 && ImportCenter.hasStorageAccess(a)) scroll.post(() -> scroll.scrollTo(0, scrollY));
    }

    static boolean canLaunch(GameFolderActivity a) {
        if (ImportCenter.hasStorageAccess(a)) return true;
        a.importBusy = false;
        show(a);
        return false;
    }

    private static boolean canAct(GameFolderActivity a) {
        if (a.importBusy) return false;
        if (ImportCenter.hasStorageAccess(a)) return true;
        resume(a);
        return false;
    }

    private static void begin(GameFolderActivity a) {
        a.importBusy = true;
        ImportCenter.available(a.pick, false);
        ImportCenter.available(a.buildHere, false);
    }

    private static void build(GameFolderActivity a, File folder) {
        if (!canAct(a)) return;
        if (!folder.isDirectory() && !folder.mkdirs()) {
            error(a, "无法创建构建目录");
            return;
        }
        new android.app.AlertDialog.Builder(a)
            .setTitle("创建游戏库")
            .setMessage("优先复用兼容库或已有编译缓存。仅有旧 .so、首次创建或缓存不足时，需要完整构建，耗时较长。请保留缓存并关闭额外 IPS。")
            .setPositiveButton("检查并增量更新", (d, w) -> launchBuild(a, folder, false))
            .setNeutralButton("允许完整构建", (d, w) -> launchBuild(a, folder, true))
            .setNegativeButton("取消", null).show();
    }

    private static boolean hasWardrobe(File file) {
        byte[] marker = "wardrobe_v4".getBytes(java.nio.charset.StandardCharsets.US_ASCII);
        try (java.io.FileInputStream input = new java.io.FileInputStream(file)) {
            byte[] bytes = new byte[262144];
            int k = 0;
            for (int n; (n = input.read(bytes)) > 0;) {
                for (int i = 0; i < n; ++i) {
                    k = bytes[i] == marker[k] ? k + 1 : bytes[i] == marker[0] ? 1 : 0;
                    if (k == marker.length) return true;
                }
            }
        } catch (IOException ignored) {}
        return false;
    }

    private static void launchBuild(GameFolderActivity a, File folder, boolean full) {
        if (!canAct(a) || BuilderService.busy()) return;
        File permit = new File(folder, ".gear-full-once");
        try {
            if (permit.exists() && !permit.delete()) throw new IOException();
            if (full && !permit.createNewFile()) throw new IOException();
        } catch (IOException e) {
            error(a, "无法记录构建方式，请检查目录权限");
            return;
        }
        a.buildFolder = folder;
        a.startActivityForResult(new Intent(a, BuilderActivity.class)
                .putExtra(BuilderActivity.EXTRA_FOLDER, folder.getAbsolutePath()), 3);
    }

    static void buildFinished(Context c, File dir) {
        BuilderService.Job job = BuilderService.job;
        if (dir != null && "done".equals(job.status) && dir.getAbsolutePath().equals(job.folder)
                && new File(dir, GameFolderActivity.LIBRARY).getAbsolutePath().equals(job.library)) {
            prefs(c).edit().remove("library").remove("library_name").commit();
        }
    }

    static void finishVerification(GameFolderActivity a, File folder, String problem) {
        a.importBusy = false;
        if (a.isFinishing() || a.isDestroyed()) return;
        show(a);
        if (!ImportCenter.hasStorageAccess(a)) return;
        if (problem != null) error(a, problem);
        else a.accept(folder);
    }

    static boolean checkLaunchInputs(GameFolderActivity a, File folder, File[] files) {
        if (ImportCenter.hasStorageAccess(a)) {
            for (String problem : problems(a, folder, files)) {
                if (problem == null) continue;
                a.runOnUiThread(() -> finishVerification(a, folder, problem));
                return false;
            }
            return true;
        }
        a.runOnUiThread(() -> finishVerification(a, folder, "共享存储权限已撤销"));
        return false;
    }

    private static boolean canPick(GameFolderActivity a) {
        if (!canAct(a)) return false;
        if (BuilderService.busy()) {
            error(a, "请等当前 SO 构建结束后再更换文件");
            return false;
        }
        return true;
    }

    private static void pick(GameFolderActivity a, int kind) {
        if (!canPick(a)) return;
        FolderBrowser.openFile(a, LABELS[kind], FORMATS[kind], file -> {
            String name = file.getName().toLowerCase(Locale.ROOT);
            for (String extension : EXTENSIONS[kind]) if (name.endsWith(extension)) return true;
            return false;
        }, file -> importSelection(a, kind, file, null), () -> pickDocument(a, kind));
    }

    private static void pickDocument(GameFolderActivity a, int kind) {
        if (!canPick(a)) return;
        Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT);
        intent.addCategory(Intent.CATEGORY_OPENABLE);
        intent.setType("*/*");
        try {
            a.startActivityForResult(intent, FIRST_PICK + kind);
        } catch (android.content.ActivityNotFoundException e) {
            error(a, "找不到文件选择器");
        }
    }

    static boolean result(GameFolderActivity a, int request, int result, Intent data) {
        int kind = request - FIRST_PICK;
        if (kind < 0 || kind >= KEYS.length) return false;
        if (result != Activity.RESULT_OK || data == null || data.getData() == null) return true;
        importSelection(a, kind, null, data.getData());
        return true;
    }

    private static void importSelection(GameFolderActivity a, int kind, File localFile, Uri uri) {
        if (a.status == null) show(a);
        if (!canPick(a)) return;
        begin(a);
        a.status.setTextColor(Look.GOLD);
        a.status.setText("正在检查所选文件…");
        new Thread(() -> {
            String error = null;
            try {
                select(a, kind, localFile, uri);
            } catch (Exception e) {
                android.util.Log.w("MH4G", "Cannot import " + KEYS[kind], e);
                error = "无法导入" + ITEMS[kind] + "。" + e.getMessage();
            }
            String failure = error;
            a.runOnUiThread(() -> {
                if (!a.isFinishing() && !a.isDestroyed()) {
                    a.importBusy = false;
                    show(a);
                    if (failure != null) error(a, failure);
                }
            });
        }, "game-import").start();
    }

    private static void select(GameFolderActivity a, int kind, File localFile, Uri uri) throws IOException {
        // Keep the import's managed copy of a code library, regardless of where it was picked.
        File path = null;
        if (kind != 2) path = localFile == null ? documentPath(uri) : clean(localFile);
        File managed = new File(AppHome.home(a), "game_imports");
        if (!managed.isDirectory() && !managed.mkdirs()) throw new IOException("无法创建导入目录");
        File staging = null;
        try {
            if (path == null || !path.isFile() || !path.canRead()) {
                staging = File.createTempFile("picked-", ".part", managed);
                try (InputStream input = localFile == null ? a.getContentResolver().openInputStream(uri)
                        : new FileInputStream(localFile)) {
                    if (input == null) throw new IOException("无法读取所选文件");
                    Files.copy(input, staging.toPath(), StandardCopyOption.REPLACE_EXISTING);
                }
                path = staging;
            }
            String problem = problem(a, kind, path);
            if (problem != null) throw new IOException(problem);
            if (!ImportCenter.hasStorageAccess(a)) throw new IOException("共享存储权限已撤销");
            String name = localFile == null ? displayName(a, uri) : localFile.getName();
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

    static String[] problems(GameFolderActivity a, File folder, File[] files) {
        String[] problems = new String[KEYS.length];
        File[] candidates = folder.listFiles(File::isFile);
        for (int i = 0; i < KEYS.length; i++) {
            problems[i] = problem(a, i, files[i]);
            if (files[i] != null || i == 2) continue;
            if (folder.exists() && candidates == null) {
                problems[i] = "无法读取游戏目录";
            } else if (candidates != null) {
                for (File candidate : candidates) {
                    if (candidate.equals(files[1 - i])) continue;
                    String name = candidate.getName().toLowerCase(Locale.ROOT);
                    if (i == 1 ? !name.endsWith(".cia") : !name.matches(".*\\.(3ds|cci|cxi)")) continue;
                    String issue = problem(a, i, candidate);
                    if (issue != null) problems[i] = candidate.getName() + "：" + issue;
                    break;
                }
            }
        }
        return problems;
    }

    private static String problem(GameFolderActivity a, int kind, File path) {
        String label = ITEMS[kind];
        if (path == null) return "未检测到" + label;
        try {
            if (!Files.readAttributes(path.toPath(), java.nio.file.attribute.BasicFileAttributes.class).isRegularFile())
                return label + "格式不正确：所选路径不是文件";
        } catch (java.nio.file.NoSuchFileException e) {
            return "未检测到" + label + "：" + path.getName();
        } catch (IOException | SecurityException e) {
            return "无法读取" + label + "：" + path.getName();
        }
        try (RandomAccessFile file = new RandomAccessFile(path, "r")) {
            if (kind == 2) {
                if (!isArm64Library(file)) return "游戏库格式不正确：需要 Android ARM64 的 .so 文件";
                return a.libraryVersionProblem(path) == null ? null :
                        "游戏库不兼容。请导入匹配的游戏库，或点「创建游戏库」";
            }
            validateInput(file, kind == 1);
            return null;
        } catch (Dump.Problem | IllegalArgumentException | IndexOutOfBoundsException e) {
            return label + "格式不正确：" + (e instanceof Dump.Problem ? e.getMessage() : "文件头损坏");
        } catch (IOException | SecurityException e) {
            return "无法读取" + label + "：" + e.getMessage();
        }
    }

    private static boolean isArm64Library(RandomAccessFile file) throws IOException {
        if (file.length() < 64) return false;
        byte[] header = new byte[20];
        file.readFully(header);
        return header[0] == 0x7f && header[1] == 'E' && header[2] == 'L' && header[3] == 'F'
                && header[4] == 2 && header[5] == 1 && header[16] == 3 && header[17] == 0
                && (header[18] & 0xff) == 183 && header[19] == 0;
    }

    private static void validateInput(RandomAccessFile file, boolean update) throws Dump.Problem, IOException {
        Dump reader = new Dump(false);
        Dump.Ncch dump = reader.find(file);
        long expected = update ? 0x0004000E0011D700L : 0x000400000011D700L;
        if (dump.programId != expected)
            throw new Dump.Problem(update ? "不是日版 MH4G 更新" : "不是日版 MH4G 本体");
        if (!dump.noCrypto) throw new Dump.Problem("文件已加密，请使用已解密副本");
        if (update && (!dump.cia || dump.ciaTitleId != expected || dump.ciaVersion != 4096))
            throw new Dump.Problem("需要日版 MH4G 1.2 更新 CIA");
        long remaining = file.length() - dump.base;
        if (!update && dump.romfsSize == 0) throw new Dump.Problem("游戏本体缺少 RomFS");
        if (dump.romfsSize < 0 || dump.romfsSize > 0 &&
                (dump.romfsOffset <= 0 || dump.romfsOffset > remaining - dump.romfsSize))
            throw new Dump.Problem("RomFS 不完整，请重新复制文件");
        if (update) {
            if (dump.exheaderSize == 0 || remaining < 0xa00 || dump.exefsSize < 0x200
                    || dump.exefsSize > MAX_UPDATE_EXEFS || dump.exefsOffset <= 0
                    || dump.exefsOffset > remaining - dump.exefsSize)
                throw new Dump.Problem("更新缺少有效的 exheader 或 ExeFS");
            file.seek(dump.base + 0x20d);
            boolean compressed = (file.readUnsignedByte() & 1) != 0;
            byte[] code = reader.exefsFile(file, dump, ".code");
            if (code == null) throw new Dump.Problem("更新缺少游戏代码");
            if (compressed) {
                try {
                    if (code.length < 8 || Integer.toUnsignedLong(java.nio.ByteBuffer.wrap(code)
                            .order(java.nio.ByteOrder.LITTLE_ENDIAN).getInt(code.length - 4)) + code.length > MAX_UPDATE_EXEFS)
                        throw new IOException("Invalid BLZ size");
                    Dump.blz(code);
                } catch (IOException | IllegalArgumentException e) {
                    throw new Dump.Problem("更新的游戏代码损坏");
                }
            }
        }
    }

    static boolean ready(GameFolderActivity a, File[] files) {
        if (!ImportCenter.hasStorageAccess(a)) return false;
        for (int i = 0; i < KEYS.length; i++) if (problem(a, i, files[i]) != null) return false;
        File game = new File(a.getFilesDir(), "game");
        try {
            return new File(game, "code.bin").isFile() && prepared(files, new File(game, "source.txt"));
        } catch (IOException e) {
            return false;
        }
    }

    static boolean isSupportedMh4g(Context c) {
        File source = new File(c.getFilesDir(), "game/source.txt");
        try {
            for (String line : Files.readAllLines(source.toPath(), StandardCharsets.UTF_8)) {
                if (!line.startsWith("base=")) continue;
                try (RandomAccessFile file = new RandomAccessFile(line.substring(5), "r")) {
                    Dump.Ncch dump = new Dump(false).find(file);
                    return dump.programId == 0x000400000011D700L && dump.noCrypto;
                }
            }
        } catch (IOException | Dump.Problem | RuntimeException e) {
            android.util.Log.w("MH4G", "Cannot identify the prepared game", e);
        }
        return false;
    }

    static void fillAspectDefault(Context c) {
        // The native first-run setup owns new files and its other device-specific defaults.
        File ini = new File(AppHome.home(c), "user/mh4u.ini");
        if (!ini.isFile()) return;
        try {
            String text = new String(Files.readAllBytes(ini.toPath()), StandardCharsets.UTF_8);
            for (String line : text.split("\\r?\\n")) {
                int comment = line.indexOf('#');
                if (comment >= 0) line = line.substring(0, comment);
                int equals = line.indexOf('=');
                if (equals >= 0 && line.substring(0, equals).trim().equals("widescreen")) return;
            }
            String eol = text.contains("\r\n") ? "\r\n" : "\n";
            ImportCenter.atomicText(ini, text + (text.isEmpty() || text.endsWith("\n") ? "" : eol)
                    + "widescreen = 16:9" + eol);
        } catch (IOException e) {
            android.util.Log.w("MH4G", "Cannot save the default screen aspect ratio", e);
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

    private static void error(GameFolderActivity a, String text) {
        if (a.status != null) ImportCenter.feedback(a.status, false, text);
    }
}
