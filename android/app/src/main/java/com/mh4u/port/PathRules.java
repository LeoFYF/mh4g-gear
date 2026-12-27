package com.mh4u.port;

import java.io.File;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.LinkOption;
import java.util.Locale;

/** Validation only. No creation, copying, migration or repair in a chosen folder. */
final class PathRules {
    private PathRules() {}

    static File selection(File home, boolean extra) {
        return new File(home, extra ? "extitle_read_v72.txt" : "title_read_v72.txt");
    }

    static boolean present(File file) {
        // An I/O error is not proof of absence.
        return !Files.notExists(file.toPath(), LinkOption.NOFOLLOW_LINKS);
    }

    static File readSelection(File file) throws IOException {
        if (Files.isSymbolicLink(file.toPath()) || !file.isFile() || file.length() == 0 || file.length() > 4096)
            throw new IOException("无法读取已选目录设置。请重新选择目录。");
        String raw = new String(Files.readAllBytes(file.toPath()), StandardCharsets.UTF_8);
        File path = new File(raw);
        if (!path.isAbsolute() || !raw.equals(path.getPath()) || raw.contains("\uFFFD"))
            throw new IOException("读取目录设置无效。请重新选择目录。");
        return path;
    }

    static boolean overlap(File a, File b) throws IOException {
        File left = a.getCanonicalFile(), right = b.getCanonicalFile();
        String x = (left.getPath() + File.separator).toLowerCase(Locale.ROOT);
        String y = (right.getPath() + File.separator).toLowerCase(Locale.ROOT);
        if (x.startsWith(y) || y.startsWith(x)) return true;
        return left.exists() && right.exists() && Files.isSameFile(left.toPath(), right.toPath());
    }

    static File directory(File dir, boolean writable) throws IOException {
        String path = dir.getPath();
        if (!dir.isAbsolute() || path.indexOf('\n') >= 0 || path.indexOf('\r') >= 0
                || !path.equals(path.trim()) || path.getBytes(StandardCharsets.UTF_8).length > 4000)
            throw new IOException("目录路径无效。请选择本机目录。");
        // Android may alias /data/user/0. Canonicalize that trusted prefix, but never accept a linked leaf.
        if (Files.isSymbolicLink(dir.toPath())) throw new IOException("请选择实际目录，不支持符号链接。");
        File value = dir.getCanonicalFile();
        if (value.getParentFile() == null || !value.isDirectory() || !value.canRead() || !value.canExecute())
            throw new IOException("无法读取这个目录。请检查存储权限或重新选择。\n" + dir);
        if (writable && !value.canWrite()) throw new IOException("目录不可写入。请选择可读写的存档目录。\n" + dir);
        return value;
    }

    private static File[] members(File dir) throws IOException {
        File[] files = dir.listFiles();
        if (files == null) throw new IOException("无法读取目录 " + dir);
        for (File file : files) {
            if (Files.isSymbolicLink(file.toPath()) || (!file.isFile() && !file.isDirectory()))
                throw new IOException("目录包含不支持的链接或特殊文件。");
            if (!file.canRead() || !file.canWrite() || (file.isDirectory() && !file.canExecute()))
                throw new IOException("无法读写存档内容 " + file.getName());
        }
        return files;
    }

    static File save(File selected, boolean extra, File other, File current, File texture) throws IOException {
        File dir = directory(selected, true);
        if (overlap(dir, other)) throw new IOException("主存档和副存档需要各自独立的目录。");
        if (current != null && !dir.equals(current.getCanonicalFile()) && overlap(dir, current))
            throw new IOException("请选择与当前存档目录分开的路径。");
        if (texture != null && overlap(dir, texture)) throw new IOException("存档与材质需要各自独立的目录。");
        for (File p = dir; p != null; p = p.getParentFile()) {
            if (p.getName().matches("(?i)(?:00040000)?00126[13]00|0000126[13]|0004008c"))
                throw new IOException("所选目录不是日版 MH4G 存档。");
        }
        File[] files = members(dir);
        if (files.length == 0)
            throw new IOException("所选文件夹为空。请选择已有存档的目录，原存档未改动。");
        if (extra) {
            File user = new File(dir, "user");
            if (!user.isDirectory()) throw new IOException("请选择直接包含 user 子目录的副存档目录。");
            extraStructure(files);
        } else {
            for (File file : files)
                if (!file.isFile() || !file.getName().matches("system|user[1-3]|\\.metadata"))
                    throw new IOException("请选择只包含主存档文件的专用目录。");
        }
        // Reuse the v71 system/user size and non-empty card/quest checks, never its import/search functions.
        String problem = SaveParts.archiveProblem(dir, extra);
        if (problem != null) throw new IOException(extra ? "未在 user 子目录中找到有效的 card1–3 或 quest1–5。" : problem);
        return dir;
    }

    static void extraStructure(File[] files) throws IOException {
        for (File file : files) {
            if (file.isDirectory() && file.getName().matches("user|boss")) {
                for (File member : members(file)) if (!member.isFile())
                    throw new IOException("请选择独立的副存档目录。");
            } else if (!file.isFile() || !file.getName().matches("metadata|icon"))
                throw new IOException("请选择只包含副存档文件的专用目录。");
        }
    }

    static File textures(File selected, File main, File extra, File home) throws IOException {
        File dir = directory(selected, false);
        if (overlap(dir, main) || overlap(dir, extra) || home.getCanonicalFile().toPath().startsWith(dir.toPath()))
            throw new IOException("请选择独立的材质目录。");
        File parent = dir.getParentFile();
        if (parent == null || dir.getName().equalsIgnoreCase("Android") || dir.getName().equalsIgnoreCase("Download"))
            throw new IOException("请选择具体的材质包目录。");
        String issue = TexturePackCheck.problem(dir);
        if (issue != null) throw new IOException(issue);
        return dir;
    }
}
