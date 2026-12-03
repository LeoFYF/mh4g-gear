// AI水印：AI_GEN_WATERMARK::GNL#GPT6#cdo_mkt#20261203#WRITE#分别暂存和应用主存档与额外存档
// AI水印：AI_GEN_WATERMARK::GNL#GPT6#cdo_mkt#20261203#FIX#存档使用独立的平铺路径并保留旧目录
package com.mh4u.port;

import android.app.Activity;
import android.content.ContentResolver;
import android.content.Context;
import android.database.Cursor;
import android.net.Uri;
import android.provider.DocumentsContract;

import java.io.File;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.file.Files;
import java.nio.file.StandardCopyOption;
import java.util.ArrayList;
import java.util.List;
import java.util.Locale;

final class SaveParts {
    private static final String PENDING_EXTRA = "extitle_import";
    private static final String PENDING_MAIN = "title_import";
    private static final String JAPAN = "0011d700";
    private static final byte[] MAIN_METADATA = {0, 0, 4, 0, 0, 0, 0, 0, 4, 0, 0, 0, 1, 0, 0, 0};
    private static final int MAX_DOCUMENTS = 4096;
    private static final long MAX_EXTRA_BYTES = 256L << 20;

    private SaveParts() {}

    static File extDir(File root, String title) {
        File sdmc = SaveFolder.sdmc(root);
        String suffix = "00000000/" + SaveActivity.extId(title);
        File preferred = new File(sdmc, "extitle/" + suffix);
        File legacy = new File(sdmc, "extdata/" + suffix);
        return !preferred.exists() && legacy.isDirectory() ? legacy : preferred;
    }

    static void beforeGame(Activity activity, Runnable continuation) {
        new Thread(() -> {
            try {
                prepareRuntime(activity.getApplicationContext());
                activity.runOnUiThread(() -> {
                    if (!activity.isFinishing() && !activity.isDestroyed()) continuation.run();
                });
            } catch (IOException e) {
                activity.runOnUiThread(() -> {
                    if (!activity.isFinishing() && !activity.isDestroyed())
                        Look.notice(activity, "无法准备游戏数据", e.getMessage(),
                                new Look.Choice("重试", true, () -> beforeGame(activity, continuation)),
                                new Look.Choice("返回", false, activity::finish));
                });
            }
        }, "prepare-save-parts").start();
    }

    static synchronized void prepareRuntime(Context c) throws IOException {
        File home = AppHome.home(c);
        File root = SaveFolder.active(c);
        File migrated = new File(home, "flat_saves_ready");
        if (!migrated.isFile()) {
            File main = requested(c, false);
            File extra = requested(c, true);
            validatePair(main, extra);
            if (SaveFolder.chosen(c) != null && (!SaveFolder.sdmc(root).isDirectory() || !SaveFolder.sdmc(root).canRead()))
                throw new IOException("无法读取原存档目录。请恢复该目录的访问权限后重试：" + root);
            File oldMain = SaveFolder.dataDir(root, JAPAN);
            File oldExtra = extDir(root, JAPAN);
            boolean copyOldMetadata = !hasSave(main, false) && hasSave(oldMain, false);
            migrate(c, oldMain, main, false);
            migrate(c, oldExtra, extra, true);
            File oldMeta = SaveFolder.metaFile(root, JAPAN);
            if (copyOldMetadata && oldMeta.isFile())
                SaveFolder.copyChecked(oldMeta, new File(main, ".metadata"));
            writePath(c, false, main);
            writePath(c, true, extra);
            File legacyChoice = new File(home, "save_folder.txt");
            if (legacyChoice.isFile()) {
                Files.move(legacyChoice.toPath(), new File(home, "legacy_save_folder.txt").toPath(),
                        StandardCopyOption.REPLACE_EXISTING);
            }
            ImportCenter.atomicText(migrated, "1");
        }
        applyPathChange(c, false);
        applyPathChange(c, true);
        validatePair(target(c, false), target(c, true));
        applyImport(c, false);
        applyImport(c, true);
        ImportCenter.applyCheats(c);
    }

    static File target(Context c, boolean extra) {
        String chosen = AppHome.read(pathFile(c, extra));
        if (!chosen.isEmpty()) return new File(chosen);
        String folder = AppHome.read(new File(AppHome.home(c), "game_folder.txt"));
        File game = GameImports.folder(c, folder.isEmpty() ? null : new File(folder));
        return new File(game, extra ? "extitle" : "title");
    }

    static File requested(Context c, boolean extra) {
        String value = AppHome.read(pendingPath(c, extra));
        return value.isEmpty() ? target(c, extra) : new File(value);
    }

    static File live(Context c, String title, boolean extra) {
        if (JAPAN.equalsIgnoreCase(title) && new File(AppHome.home(c), "flat_saves_ready").isFile())
            return target(c, extra);
        File root = SaveFolder.active(c);
        return extra ? extDir(root, title) : SaveFolder.dataDir(root, title);
    }

    static void configureRuntime(Context c) {
        if (!new File(AppHome.home(c), "flat_saves_ready").isFile()) return;
        try {
            File main = target(c, false);
            android.system.Os.setenv("MH4G_MAIN_SAVE", main.getAbsolutePath() + "/", true);
            android.system.Os.setenv("MH4G_MAIN_SAVE_META", new File(main, ".metadata").getAbsolutePath(), true);
            android.system.Os.setenv("MH4G_EXTRA_SAVE", target(c, true).getAbsolutePath() + "/", true);
        } catch (android.system.ErrnoException e) {
            throw new IllegalStateException("无法设置存档路径", e);
        }
    }

    private static File pathFile(Context c, boolean extra) {
        return new File(AppHome.home(c), extra ? "extitle_path.txt" : "title_path.txt");
    }

    private static void writePath(Context c, boolean extra, File path) throws IOException {
        ImportCenter.atomicText(pathFile(c, extra), path.getCanonicalPath());
    }

    static void requestPath(Context c, boolean extra, File path) throws IOException {
        File value = path.getCanonicalFile();
        String current = target(c, extra).getCanonicalPath(), next = value.getPath();
        if (next.startsWith(current + "/") || current.startsWith(next + "/"))
            throw new IOException("请选择与当前存档目录分开的路径。");
        validatePair(extra ? requested(c, false) : value, extra ? value : requested(c, true));
        validateFolder(value, extra);
        ImportCenter.atomicText(pendingPath(c, extra), value.getPath());
    }

    private static File pendingPath(Context c, boolean extra) {
        return new File(AppHome.home(c), extra ? "extitle_path_pending.txt" : "title_path_pending.txt");
    }

    private static void validatePair(File main, File extra) throws IOException {
        String a = main.getCanonicalPath(), b = extra.getCanonicalPath();
        if (a.equals(b) || a.startsWith(b + "/") || b.startsWith(a + "/"))
            throw new IOException("主存档和副存档需要各自独立的目录。");
    }

    private static void validateFolder(File dir, boolean extra) throws IOException {
        String value = dir.getCanonicalPath();
        if (value.contains("\n") || value.contains("\r")) throw new IOException("目录名称不能包含换行。");
        if (!dir.exists()) {
            File parent = dir.getParentFile();
            if (parent != null && (parent.isDirectory() || parent.mkdirs()) && parent.canWrite()) return;
            throw new IOException("无法创建存档目录 " + dir);
        }
        File[] files = dir.listFiles();
        if (files == null || !dir.canWrite()) throw new IOException("无法读写存档目录 " + dir);
        for (File file : files) {
            String name = file.getName();
            boolean supported = extra ? name.equals("user") || name.equals("boss") ||
                    name.equals("metadata") || name.equals("icon") : name.matches("system|user[1-3]|\\.metadata");
            if (!supported) throw new IOException("请选择专用的存档目录，或选择一个空目录。\n" + dir);
        }
    }

    private static boolean hasSave(File dir, boolean extra) {
        if (extra) return new File(dir, "user").isDirectory() || new File(dir, "boss").isDirectory();
        return new File(dir, "system").isFile();
    }

    private static void applyPathChange(Context c, boolean extra) throws IOException {
        File choice = pendingPath(c, extra);
        String value = AppHome.read(choice);
        if (value.isEmpty()) return;
        File from = target(c, extra), to = new File(value);
        validatePair(extra ? target(c, false) : to, extra ? to : target(c, true));
        migrate(c, from, to, extra);
        writePath(c, extra, to);
        Files.deleteIfExists(choice.toPath());
    }

    private static void migrate(Context c, File source, File target, boolean extra) throws IOException {
        restorePrevious(target);
        validateFolder(target, extra);
        if (!hasSave(target, extra) && hasSave(source, extra)) replace(c, target, source, false, extra);
    }

    private static void applyImport(Context c, boolean extra) throws IOException {
        File target = target(c, extra);
        restorePrevious(target);
        File pending = new File(AppHome.home(c), extra ? PENDING_EXTRA : PENDING_MAIN);
        if (new File(pending, "ready").isFile()) {
            String title = AppHome.read(new File(pending, "title"));
            if (!title.equals(SaveFolder.gameTitle(c))) throw new IOException("暂存的存档地区与游戏不一致");
            validateFolder(target, extra);
            replace(c, target, new File(pending, "data"), new File(pending, "user_only").isFile(), extra);
            SaveFolder.deleteTree(pending);
        } else {
            validateFolder(target, extra);
        }
    }

    private static File previous(File target) {
        return new File(target.getParentFile(), ".mh4g-" + target.getName() + ".previous");
    }

    private static void restorePrevious(File target) throws IOException {
        File previous = previous(target);
        if (previous.isDirectory() && !target.exists() && !previous.renameTo(target))
            throw new IOException("无法恢复原来的存档目录 " + target);
    }

    private static void replace(Context c, File target, File data, boolean userOnly, boolean extra) throws IOException {
        File parent = target.getParentFile();
        if (!parent.isDirectory() && !parent.mkdirs()) throw new IOException("无法创建 " + parent);
        File incoming = new File(parent, ".mh4g-" + target.getName() + ".incoming");
        File rollback = previous(target);
        restorePrevious(target);
        SaveFolder.deleteTree(incoming);
        SaveFolder.deleteTree(rollback);
        if (userOnly && target.isDirectory()) {
            SaveFolder.copyTree(target, incoming);
            SaveFolder.deleteTree(new File(incoming, "user"));
        }
        SaveFolder.copyTree(data, incoming);
        File meta = new File(target, ".metadata");
        File stagedMeta = new File(incoming, ".metadata");
        if (!extra && !stagedMeta.isFile()) {
            if (meta.isFile()) SaveFolder.copyChecked(meta, stagedMeta);
            else Files.write(stagedMeta.toPath(), MAIN_METADATA);
        }
        if (target.exists()) {
            if (hasSave(target, extra)) {
                File backup = new File(SaveFolder.backups(c), System.currentTimeMillis() + (extra ? "-extitle" : "-title"));
                SaveFolder.copyTree(target, backup);
            }
            if (!target.renameTo(rollback)) throw new IOException("无法备份存档");
        }
        if (!incoming.renameTo(target)) {
            restorePrevious(target);
            throw new IOException("无法写入存档");
        }
        SaveFolder.deleteTree(rollback);
    }

    static void exportMain(ContentResolver resolver, File data, Uri title) throws IOException {
        Uri dir = SaveActivity.child(resolver, title, "00000001", true);
        for (String name : SaveFolder.FILES) {
            File file = new File(data, name);
            if (file.isFile()) exportNamed(resolver, file, dir, name);
        }
        File meta = new File(data, ".metadata");
        if (!meta.isFile()) meta = new File(data.getParentFile(), "00000001.metadata");
        if (meta.isFile()) exportNamed(resolver, meta, title, "00000001.metadata");
    }

    static void exportExtra(ContentResolver resolver, File data, Uri title) throws IOException {
        String name = data.getName();
        exportNamed(resolver, data, title, name.matches("(?i)[0-9a-f]{8}") ? name : "000011D7");
    }

    private static void exportNamed(ContentResolver resolver, File data, Uri parent, String name) throws IOException {
        Uri out = SaveActivity.child(resolver, parent, name, data.isDirectory());
        if (data.isDirectory()) {
            File[] files = data.listFiles();
            if (files == null) throw new IOException("无法读取 " + data);
            for (File file : files) exportNamed(resolver, file, out, file.getName());
        } else {
            try (OutputStream stream = resolver.openOutputStream(out, "wt")) {
                if (stream == null) throw new IOException("无法写入 " + name);
                if (Files.copy(data.toPath(), stream) != data.length()) throw new IOException("存档导出不完整 " + name);
            }
        }
    }

    static synchronized void stage(Context c, Uri uri, boolean extra) throws IOException {
        String title = SaveFolder.gameTitle(c);
        String extId = SaveActivity.extId(title);
        String id = DocumentsContract.getTreeDocumentId(uri);
        for (String other : SaveFolder.TITLES) {
            if (other.equals(title)) continue;
            for (String part : id.split("[/:]")) {
                if (part.equalsIgnoreCase(other) || part.equalsIgnoreCase(SaveActivity.extId(other)))
                    throw new IOException("存档地区与游戏不一致");
            }
        }
        Tree tree = new Tree(c.getContentResolver(), uri);
        String name = id.substring(Math.max(id.lastIndexOf('/'), id.lastIndexOf(':')) + 1);
        Document selected = new Document(id, name, true);
        Document data = locate(tree, selected, title, extId, extra, 0);
        if (data == null) throw new IOException(extra ? "请选择本区的额外存档文件夹（含 user），或选择备份的 extitle / extdata 目录"
                : "请选择含 system 的主存档文件夹，或选择备份的 title 目录");
        File home = AppHome.home(c);
        File pending = new File(home, extra ? PENDING_EXTRA : PENDING_MAIN);
        File staged = Files.createTempDirectory(home.toPath(), "save-section-").toFile();
        try {
            File destination = new File(staged, "data");
            if (extra) {
                boolean full = false;
                for (Document child : tree.children(data)) {
                    if (child.directory && child.name.equals("user")) full = true;
                }
                File user = new File(destination, "user");
                transfer(tree, data, full ? destination : user, 0, new long[]{MAX_EXTRA_BYTES});
                String[] files = user.list();
                if (files == null || files.length == 0) throw new IOException("额外存档为空");
                if (!full) ImportCenter.atomicText(new File(staged, "user_only"), "");
            } else {
                for (Document child : tree.children(data)) {
                    if (child.directory) continue;
                    String lower = child.name.toLowerCase(Locale.ROOT);
                    if (!lower.matches("system|user[1-3]")) continue;
                    File target = new File(destination, lower);
                    transfer(tree, child, target, 0, new long[]{512L << 10});
                    long bytes = target.length();
                    if (lower.equals("system") ? bytes != 512 : bytes > 0 && bytes < 81408)
                        throw new IOException("存档文件损坏或地区不匹配。 " + child.name);
                    if (bytes == 0) target.delete();
                }
                if (!new File(destination, "system").isFile()) throw new IOException("主存档缺少 system 文件");
            }
            ImportCenter.atomicText(new File(staged, "title"), title);
            ImportCenter.atomicText(new File(staged, "ready"), "");
            if (pending.exists()) throw new IOException("已有等待应用的导入。请先启动游戏");
            if (!staged.renameTo(pending)) throw new IOException("无法暂存存档");
        } finally {
            if (staged.isDirectory()) SaveFolder.deleteTree(staged);
        }
    }

    private static Document locate(Tree tree, Document dir, String title, String extId,
                                   boolean extra, int depth) throws IOException {
        if (depth > 11) return null;
        String name = dir.name.toLowerCase(Locale.ROOT);
        if (name.matches("00[0-9a-f]{6}") && !name.equals("00000000") && !name.equals("00000001")
                && !name.equals("00040000") && !name.equalsIgnoreCase(extId) && !name.equalsIgnoreCase(title))
            return null;
        List<Document> children = tree.children(dir);
        if (extra) {
            if (name.equals("user") && !children.isEmpty()) return dir;
            for (Document child : children) {
                String part = child.name.toLowerCase(Locale.ROOT);
                if (child.directory && child.name.equals("user")) return dir;
                if (!child.directory && (part.matches("quest[0-9]{1,2}") || part.matches("(card|otomo|item|equip).*")))
                    return dir;
            }
        } else {
            for (Document child : children) {
                if (!child.directory && child.name.equalsIgnoreCase("system")) return dir;
            }
        }
        for (Document child : children) {
            if (!child.directory || child.name.startsWith(".")) continue;
            String part = child.name.toLowerCase(Locale.ROOT);
            if (extra ? part.equals("title") : part.equals("extitle") || part.equals("extdata")) continue;
            Document found = locate(tree, child, title, extId, extra, depth + 1);
            if (found != null) return found;
        }
        return null;
    }

    private static void transfer(Tree tree, Document doc, File to, int depth, long[] remaining) throws IOException {
        if (depth > 12) throw new IOException("存档目录层级过深");
        if (doc.directory) {
            if (!to.isDirectory() && !to.mkdirs()) throw new IOException("无法建立存档目录");
            for (Document child : tree.children(doc)) {
                String name = child.name;
                if (name.equals(".") || name.equals("..") || name.contains("/") || name.contains("\\"))
                    throw new IOException("无效的存档文件名");
                transfer(tree, child, new File(to, name), depth + 1, remaining);
            }
            return;
        }
        File parent = to.getParentFile();
        if (!parent.isDirectory() && !parent.mkdirs()) throw new IOException("无法建立存档目录");
        try (InputStream in = tree.resolver.openInputStream(DocumentsContract.buildDocumentUriUsingTree(tree.uri, doc.id));
             java.io.OutputStream out = Files.newOutputStream(to.toPath())) {
            if (in == null) throw new IOException("无法读取 " + doc.name);
            byte[] buffer = new byte[64 << 10];
            for (int read; (read = in.read(buffer)) > 0; ) {
                remaining[0] -= read;
                if (remaining[0] < 0) throw new IOException("存档文件超过大小限制");
                out.write(buffer, 0, read);
            }
        }
    }

    private static final class Document {
        final String id, name;
        final boolean directory;

        Document(String id, String name, boolean directory) {
            this.id = id;
            this.name = name;
            this.directory = directory;
        }
    }

    private static final class Tree {
        final ContentResolver resolver;
        final Uri uri;
        int seen;

        Tree(ContentResolver resolver, Uri uri) {
            this.resolver = resolver;
            this.uri = uri;
        }

        List<Document> children(Document dir) throws IOException {
            if (++seen > MAX_DOCUMENTS) throw new IOException("目录内容过多，请选择更内层的存档目录");
            Uri children = DocumentsContract.buildChildDocumentsUriUsingTree(uri, dir.id);
            List<Document> result = new ArrayList<>();
            try (Cursor docs = resolver.query(children, new String[]{DocumentsContract.Document.COLUMN_DOCUMENT_ID,
                    DocumentsContract.Document.COLUMN_DISPLAY_NAME, DocumentsContract.Document.COLUMN_MIME_TYPE}, null, null, null)) {
                if (docs == null) throw new IOException("无法读取目录 " + dir.name);
                while (docs.moveToNext()) {
                    if (result.size() >= MAX_DOCUMENTS) throw new IOException("目录内容过多，请选择更内层的存档目录");
                    result.add(new Document(docs.getString(0), docs.getString(1),
                            DocumentsContract.Document.MIME_TYPE_DIR.equals(docs.getString(2))));
                }
            }
            return result;
        }
    }
}
