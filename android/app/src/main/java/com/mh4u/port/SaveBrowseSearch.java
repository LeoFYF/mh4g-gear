package com.mh4u.port;

import java.io.File;
import java.io.IOException;
import java.nio.file.FileVisitResult;
import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.file.SimpleFileVisitor;
import java.nio.file.attribute.BasicFileAttributes;
import java.util.ArrayList;
import java.util.List;

/** Read-only discovery. Never invoke the legacy importer's first-hit or copy paths. */
final class SaveBrowseSearch extends SimpleFileVisitor<Path> {
    final List<File> matches = new ArrayList<>();
    int skipped;
    private final boolean extra;
    private final File home, other, current, textures;

    SaveBrowseSearch(boolean extra, File home, File other, File current, File textures) {
        this.extra = extra;
        this.home = home;
        this.other = other;
        this.current = current;
        this.textures = textures;
    }

    void scan(File start) throws IOException {
        // No FOLLOW_LINKS. Starting inside "user" must still resolve to its containing archive.
        Files.walkFileTree(PathRules.directory(start, false).toPath(), this);
        matches.sort((a, b) -> a.getPath().compareToIgnoreCase(b.getPath()));
    }

    private File check(File archive) throws IOException {
        for (File p = archive; p != null; p = p.getParentFile()) {
            String name = p.getName();
            if (name.matches("\\.mh4g-.*\\.(incoming|previous)") ||
                    (home.equals(p.getParentFile()) && name.matches("title_import|extitle_import|save_import|save_import_extra")))
                throw new IOException("不能使用暂存中的存档。");
        }
        File valid = PathRules.save(archive, extra, other, current, textures);
        if (!extra && !hasCharacter(valid))
            throw new IOException("主存档需要 system 和至少一个有效的角色文件。");
        return valid;
    }

    private static boolean hasCharacter(File archive) {
        for (int i = 1; i <= 3; i++)
            if (new File(archive, "user" + i).length() > 0) return true;
        return false;
    }

    void recheck(File selected) throws IOException {
        if (!selected.equals(check(selected))) throw new IOException("目录发生变化，请重新选择。");
    }

    @Override public FileVisitResult preVisitDirectory(Path path, BasicFileAttributes attrs) {
        if (Thread.currentThread().isInterrupted()) return FileVisitResult.TERMINATE;
        File dir = path.toFile();
        try {
            if (extra) {
                if ("user".equals(dir.getName()) && dir.getParentFile() != null)
                    matches.add(check(dir.getParentFile()));
            } else if (new File(dir, "system").isFile()) {
                matches.add(check(dir));
            }
        } catch (IOException | SecurityException ignored) {
            // Non-dedicated, wrong region, incomplete or conflicting archive. Keep looking below it.
        }
        return FileVisitResult.CONTINUE;
    }

    @Override public FileVisitResult visitFile(Path file, BasicFileAttributes attrs) {
        return Thread.currentThread().isInterrupted() ? FileVisitResult.TERMINATE : FileVisitResult.CONTINUE;
    }

    @Override public FileVisitResult visitFileFailed(Path file, IOException failure) {
        skipped++;
        return Thread.currentThread().isInterrupted() ? FileVisitResult.TERMINATE : FileVisitResult.CONTINUE;
    }

    @Override public FileVisitResult postVisitDirectory(Path dir, IOException failure) {
        if (failure != null) skipped++;
        return FileVisitResult.CONTINUE;
    }
}
