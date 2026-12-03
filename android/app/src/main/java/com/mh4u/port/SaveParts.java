// AI水印：AI_GEN_WATERMARK::GNL#GPT6#cdo_mkt#20261203#WRITE#分别暂存和应用主存档与额外存档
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
import java.nio.file.Files;
import java.util.ArrayList;
import java.util.List;
import java.util.Locale;

final class SaveParts {
    private static final String PENDING_EXTRA = "extitle_import";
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
        try {
            prepareRuntime(activity);
            continuation.run();
        } catch (IOException e) {
            Look.notice(activity, "无法准备游戏数据", e.getMessage(),
                    new Look.Choice("重试", true, () -> beforeGame(activity, continuation)),
                    new Look.Choice("返回", false, activity::finish));
        }
    }

    static void prepareRuntime(Context c) throws IOException {
        File root = SaveFolder.active(c);
        File sdmc = SaveFolder.sdmc(root);
        File previous = new File(sdmc, "extdata");
        File next = new File(sdmc, "extitle");
        if (previous.isDirectory() && !next.exists() && !previous.renameTo(next))
            throw new IOException("无法将旧额外存档目录迁移到 " + next);
        // Some existing folders already have an extitle tree. Bring over only titles not yet present there.
        if (previous.isDirectory() && next.isDirectory()) {
            for (String title : SaveFolder.TITLES) {
                String relative = "00000000/" + SaveActivity.extId(title);
                File from = new File(previous, relative), to = new File(next, relative);
                if (from.isDirectory() && !to.exists()) {
                    File parent = to.getParentFile();
                    if (!parent.isDirectory() && !parent.mkdirs() || !from.renameTo(to))
                        throw new IOException("无法迁移额外存档 " + from);
                }
            }
        }
        File pending = new File(AppHome.home(c), PENDING_EXTRA);
        if (new File(pending, "ready").isFile()) {
            String title = AppHome.read(new File(pending, "title"));
            if (!title.equals(SaveFolder.gameTitle(c))) throw new IOException("暂存的额外存档地区与游戏不一致");
            File target = extDir(root, title);
            File parent = target.getParentFile();
            if (!parent.isDirectory() && !parent.mkdirs()) throw new IOException("无法创建 " + parent);
            File incoming = new File(parent, "." + target.getName() + ".incoming");
            File rollback = new File(parent, "." + target.getName() + ".previous");
            if (rollback.exists() && !target.exists() && !rollback.renameTo(target))
                throw new IOException("无法恢复原来的额外存档");
            SaveFolder.deleteTree(incoming);
            SaveFolder.deleteTree(rollback);
            if (new File(pending, "user_only").isFile() && target.isDirectory()) {
                SaveFolder.copyTree(target, incoming);
                SaveFolder.deleteTree(new File(incoming, "user"));
            }
            SaveFolder.copyTree(new File(pending, "data"), incoming);
            if (target.exists()) {
                File backup = new File(SaveFolder.backups(c), System.currentTimeMillis() + "-extitle/" + title);
                SaveFolder.copyTree(target, backup);
                if (!target.renameTo(rollback)) throw new IOException("无法备份额外存档");
            }
            if (!incoming.renameTo(target)) {
                if (rollback.exists()) rollback.renameTo(target);
                throw new IOException("无法写入额外存档");
            }
            SaveFolder.deleteTree(rollback);
            SaveFolder.deleteTree(pending);
        }
        ImportCenter.applyCheats(c);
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
        File pending = new File(home, extra ? PENDING_EXTRA : "save_import");
        File staged = Files.createTempDirectory(home.toPath(), "save-section-").toFile();
        try {
            File destination = new File(staged, extra ? "data" : title + "/data");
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
                ImportCenter.atomicText(new File(staged, "title"), title);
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
                ImportCenter.atomicText(new File(staged, "from.txt"), data.name);
            }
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
