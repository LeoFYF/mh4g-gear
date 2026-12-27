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

    // The effective game paths are frozen until the next successful launch gate.
    private static volatile File[] running;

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
            } catch (IOException | SecurityException e) {
                activity.runOnUiThread(() -> recovery(activity, continuation, e.getMessage()));
            }
        }, "prepare-save-parts").start();
    }

    private static void recovery(Activity a, Runnable next, String reason) {
        if (a.isFinishing() || a.isDestroyed()) return;
        Look.notice(a, "无法准备游戏数据", reason,
                new Look.Choice("重试", true, () -> beforeGame(a, next)),
                new Look.Choice("重新选择存档目录", false, () ->
                        GearPaths.recover(a, () -> beforeGame(a, next), () -> recovery(a, next, reason))),
                new Look.Choice("返回", false, a::finish));
    }

    static synchronized void prepareRuntime(Context c) throws IOException {
        File home = AppHome.home(c);
        File root = SaveFolder.active(c);
        File migrated = new File(home, "flat_saves_ready");
        boolean firstRecovery = !migrated.isFile() && separatePaths(c);
        if (firstRecovery && !resumed(c, false) && !resumed(c, true))
            throw new IOException("存档初始化记录不完整。请重新选择原来的存档目录，确认后再继续。不会迁移或覆盖存档。");
        if (!migrated.isFile() && !firstRecovery) {
            // Only genuinely pre-flat installs take this original migration path.
            File main = requested(c, false);
            File extra = requested(c, true);
            validatePair(main, extra);
            if (SaveFolder.chosen(c) != null && (!SaveFolder.sdmc(root).isDirectory() || !SaveFolder.sdmc(root).canRead()))
                throw new IOException("无法读取原存档目录。请恢复该目录的访问权限后重试：" + root);
            File oldMain = SaveFolder.dataDir(root, JAPAN);
            File oldExtra = extDir(root, JAPAN);
            main = prepareDirectory(c, main, oldMain, SaveFolder.metaFile(root, JAPAN), extra, false);
            extra = prepareDirectory(c, extra, oldExtra, null, main, true);
            validatePair(main, extra);
            writePath(c, false, main);
            writePath(c, true, extra);
            File legacyChoice = new File(home, "save_folder.txt");
            if (legacyChoice.isFile()) {
                Files.move(legacyChoice.toPath(), new File(home, "legacy_save_folder.txt").toPath(),
                        StandardCopyOption.REPLACE_EXISTING);
            }
            ImportCenter.atomicText(migrated, "1");
            Files.deleteIfExists(pendingPath(c, false).toPath());
            Files.deleteIfExists(pendingPath(c, true).toPath());
        }
        File main = readForLaunch(c, false);
        File extra = readForLaunch(c, true);
        if (PathRules.overlap(main, extra)) throw new IOException("主存档和副存档需要各自独立的目录。");
        boolean manualMain = hasChoice(c, false), manualExtra = hasChoice(c, true);
        boolean staged = staged(c);
        File texture = ImportCenter.textures(c);
        for (boolean side : new boolean[]{false, true}) {
            File dir = side ? extra : main;
            boolean manual = side ? manualExtra : manualMain;
            if (manual && (firstRecovery || staged) && !resumed(c, side))
                throw new IOException("请重新选择" + (side ? "副" : "主") +
                        "存档读取目录。旧版切换或导入会保留并暂停，不会写入所选目录。");
            if (manual || firstRecovery) {
                if (!manual && firstRecovery && originalNotCreated(c, side, dir, texture)) continue;
                checkLocation(c, dir);
                File checked = PathRules.save(dir, side, side ? main : extra, baseline(c, side), texture);
                if (side) extra = checked; else main = checked;
            } else checkOriginal(dir, side);
        }
        running = new File[]{main, extra};
        // A confirmed path is a read selection only. Keep all legacy queues untouched,
        // including the other side of a two-part import, across every restart.
        if (!manualMain && !manualExtra && !firstRecovery) {
            applyImport(c, false);
            applyImport(c, true);
        }
        ImportCenter.applyCheats(c);
        CodeVariants.selectForLaunch(c);
        GearGX.preflight(c);
    }

    private static File baseline(Context c, boolean extra) {
        String chosen = AppHome.read(pathFile(c, extra));
        if (!chosen.isEmpty()) return new File(chosen);
        String folder = AppHome.read(new File(AppHome.home(c), "game_folder.txt"));
        File game = GameImports.folder(c, folder.isEmpty() ? null : new File(folder));
        return new File(game, extra ? "extitle" : "title");
    }

    static File target(Context c, boolean extra) {
        File[] active = running;
        return active == null ? baseline(c, extra) : active[extra ? 1 : 0];
    }

    private static File choice(Context c, boolean extra) {
        return resumed(c, extra) ? resumeFile(c, extra) : PathRules.selection(AppHome.home(c), extra);
    }

    // One atomic selection, distinct from a pre-conflict setting. Never rewrite a
    // v71 queue or synthesize a migration marker when a user resumes an original save.
    private static File resumeFile(Context c, boolean extra) {
        return new File(AppHome.home(c), extra ? "extitle_resume_v72.txt" : "title_resume_v72.txt");
    }

    private static boolean resumed(Context c, boolean extra) {
        return PathRules.present(resumeFile(c, extra));
    }

    private static boolean hasChoice(Context c, boolean extra) {
        return PathRules.present(choice(c, extra)) || PathRules.present(pendingPath(c, extra));
    }

    private static File readForLaunch(Context c, boolean extra) throws IOException {
        File choice = choice(c, extra);
        if (PathRules.present(choice)) {
            File selected = PathRules.readSelection(choice);
            if (!selected.equals(selected.getCanonicalFile()))
                throw new IOException("读取目录指向已改变。请重新选择目录。");
            return selected;
        }
        // A pending v71 path may be used in place only if it already contains the right save.
        File legacy = pendingPath(c, extra);
        if (PathRules.present(legacy)) return PathRules.readSelection(legacy);
        File setting = pathFile(c, extra);
        if (PathRules.present(setting) && AppHome.read(setting).isEmpty())
            throw new IOException("无法读取原存档路径设置。请重新选择目录。");
        return baseline(c, extra);
    }

    static File requested(Context c, boolean extra) {
        // Display only. No failure here can switch the path used by the runtime.
        try {
            return readForLaunch(c, extra);
        } catch (IOException | SecurityException e) {
            return target(c, extra);
        }
    }

    // At least one valid side was explicitly confirmed. The other side may
    // legitimately have no files yet. This exception is never a picker rule.
    private static boolean originalNotCreated(Context c, boolean side, File dir, File texture) throws IOException {
        File setting = pathFile(c, side);
        String label = (side ? "副" : "主") + "存档";
        if (!PathRules.present(setting) || !PathRules.readSelection(setting).equals(dir)
                || !dir.equals(dir.getCanonicalFile()) || PathRules.overlap(dir, texture))
            throw new IOException("请重新确认" + label + "的原读取目录。");
        boolean absent = Files.notExists(dir.toPath(), java.nio.file.LinkOption.NOFOLLOW_LINKS);
        if (!absent) {
            if (!dir.isDirectory()) throw new IOException("无法访问原" + label + "目录。请检查路径和权限。");
            File[] items = dir.listFiles();
            if (items == null) throw new IOException("无法读取原" + label + "目录。请检查权限。");
            if (items.length != 0) {
                // An unchanged v71 extra save may contain only user/boss, icon,
                // metadata or companion data before any quest/card is created.
                if (!side || archiveProblem(dir, true) == null) return false;
                PathRules.extraStructure(items);
            }
        }
        File parent = dir.getParentFile();
        if (parent == null || !parent.isDirectory() || !parent.canWrite() || !parent.canExecute()
                || PathRules.present(previous(dir)) || PathRules.present(new File(parent, ".mh4g-" + dir.getName() + ".incoming")))
            throw new IOException("无法确认原" + label + "目录的状态。请检查原存储位置与待恢复记录。");
        checkLocation(c, dir);
        checkOriginal(dir, side);
        return true;
    }

    private static void checkOriginal(File dir, boolean extra) throws IOException {
        // A v71 default may not exist until the game creates it. Do not create or redirect it here.
        if (!dir.exists()) {
            if (!Files.notExists(dir.toPath()) || Files.isSymbolicLink(dir.toPath()))
                throw new IOException("无法访问原存档目录。请检查存储权限。");
            return;
        }
        if (!dir.isDirectory() || !dir.canRead() || !dir.canWrite() || !dedicated(dir, extra))
            throw new IOException("无法安全使用原存档目录。请检查权限并移出无关文件，或重新选择目录。\n" + dir);
    }

    // The old launcher can consume staged data before prepareRuntime() gets control.
    private static boolean separatePaths(Context c) {
        return hasChoice(c, false) || hasChoice(c, true)
                || (!new File(AppHome.home(c), "flat_saves_ready").isFile()
                && (PathRules.present(pathFile(c, false)) || PathRules.present(pathFile(c, true))));
    }

    static String launchFolder(Context c) {
        return separatePaths(c) ? null : SaveFolder.applyPending(c);
    }

    static String[] launchSave(Context c) {
        return separatePaths(c) ? null : SaveActivity.applyPending(c);
    }

    static void launchEvents(Context c) {
        if (!separatePaths(c)) ExtraImportActivity.applyPending(c);
    }

    private static final String[] QUEUES = {PENDING_MAIN, PENDING_EXTRA, "save_import", "save_import_extra"};

    static boolean staged(Context c) {
        File home = AppHome.home(c);
        if (PathRules.present(new File(home, "save_folder_pending.txt"))) return true;
        for (String name : QUEUES)
            if (PathRules.present(new File(home, name + "/ready"))) return true;
        return false;
    }

    private static void checkLocation(Context c, File dir) throws IOException {
        boolean missing = Files.notExists(dir.toPath(), java.nio.file.LinkOption.NOFOLLOW_LINKS);
        File actual = missing && dir.getParentFile() != null
                ? new File(dir.getParentFile().toPath().toRealPath().toFile(), dir.getName())
                : dir.toPath().toRealPath().toFile();
        for (String name : QUEUES) {
            File queue = new File(AppHome.home(c), name);
            String error = "不能把暂存区当作存档目录。请选择原存档目录。";
            if (PathRules.overlap(dir, queue)) throw new IOException(error);
            if (!PathRules.present(queue)) continue;
            java.nio.file.Path base = queue.toPath().toRealPath();
            for (File p = missing ? actual.getParentFile() : actual; p != null; p = p.getParentFile())
                if (Files.isSameFile(base, p.toPath())) throw new IOException(error);
        }
        checkTemporary(dir);
        checkTemporary(actual);
    }

    private static void checkTemporary(File dir) throws IOException {
        for (File p = dir; p != null; p = p.getParentFile()) {
            String name = p.getName();
            if (name.startsWith(".mh4g-") && (name.endsWith(".incoming") || name.endsWith(".previous")))
                throw new IOException("不能把迁移中的临时目录当作存档。");
        }
    }

    static File live(Context c, String title, boolean extra) {
        if (JAPAN.equalsIgnoreCase(title) && (running != null || new File(AppHome.home(c), "flat_saves_ready").isFile()))
            return target(c, extra);
        File root = SaveFolder.active(c);
        return extra ? extDir(root, title) : SaveFolder.dataDir(root, title);
    }

    static void configureRuntime(Context c) {
        GearPaths.syncDisplay(c);
        if (running == null && !new File(AppHome.home(c), "flat_saves_ready").isFile()) return;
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

    static synchronized void requestPath(Context c, boolean extra, File path) throws IOException {
        boolean incomplete = !new File(AppHome.home(c), "flat_saves_ready").isFile();
        boolean recovering = incomplete || staged(c);
        if (recovering && !separatePaths(c))
            throw new IOException("请先完成原存档的启动检查，再更改读取目录。");
        checkLocation(c, path);
        // A corrupt unconfirmed v71 queue may have the two directories swapped.
        // Keep protecting the actual peer. Revalidate both selections at the gate.
        File other = recovering && !resumed(c, !extra) ? target(c, !extra) : requested(c, !extra);
        File value = PathRules.save(path, extra, other, target(c, extra), ImportCenter.textures(c));
        if (PathRules.overlap(value, target(c, !extra)) || PathRules.overlap(value, baseline(c, !extra)))
            throw new IOException("主存档和副存档需要各自独立的目录。");
        File original = baseline(c, extra).getCanonicalFile();
        if (!value.equals(original) && PathRules.overlap(value, original))
            throw new IOException("请选择与原存档目录分开的路径。");
        if (!recovering && !hasChoice(c, extra) && value.equals(requested(c, extra))) return;
        File field = recovering ? resumeFile(c, extra) : choice(c, extra);
        if (PathRules.present(field)) {
            try {
                if (value.equals(PathRules.readSelection(field))) return;
            } catch (IOException invalid) {
                // Explicit confirmation repairs a malformed selection, never its target.
            }
        }
        ImportCenter.atomicText(field, value.getPath());
    }

    private static File pendingPath(Context c, boolean extra) {
        return new File(AppHome.home(c), extra ? "extitle_path_pending.txt" : "title_path_pending.txt");
    }

    private static void validatePair(File main, File extra) throws IOException {
        if (overlap(main, extra))
            throw new IOException("主存档和副存档需要各自独立的目录。");
    }

    private static boolean overlap(File a, File b) throws IOException {
        java.nio.file.Path left = a.getCanonicalFile().toPath(), right = b.getCanonicalFile().toPath();
        return left.startsWith(right) || right.startsWith(left);
    }

    private static void checkAccessible(File dir) throws IOException {
        String value = dir.getCanonicalPath();
        if (value.contains("\n") || value.contains("\r")) throw new IOException("目录名称不能包含换行。");
        if (!dir.isDirectory()) {
            File parent = dir.getParentFile();
            if (parent != null && (parent.isDirectory() || parent.mkdirs()) && parent.canWrite()) return;
            throw new IOException("无法创建存档目录 " + dir);
        }
        if (!dir.canRead() || !dir.canWrite()) throw new IOException("无法读写存档目录 " + dir);
    }

    private static boolean dedicated(File dir, boolean extra) throws IOException {
        if (!dir.exists()) return true;
        if (!dir.isDirectory()) return false;
        File[] files = dir.listFiles();
        if (files == null) throw new IOException("无法读取存档目录 " + dir);
        for (File file : files) if (!archiveMember(file, extra)) return false;
        return true;
    }

    private static boolean archiveMember(File file, boolean extra) {
        if (Files.isSymbolicLink(file.toPath())) return false;
        String name = file.getName();
        if (!extra) return file.isFile() && name.matches("system|user[1-3]|\\.metadata");
        return name.equals("user") || name.equals("boss") ? file.isDirectory() :
                (name.equals("metadata") || name.equals("icon")) && file.isFile();
    }

    private static boolean hasSave(File dir, boolean extra) {
        if (extra) return new File(dir, "user").isDirectory() || new File(dir, "boss").isDirectory();
        return new File(dir, "system").isFile();
    }

    static final class Detection {
        final boolean found;
        final String message;

        Detection(boolean found, String message) {
            this.found = found;
            this.message = message;
        }
    }

    static Detection detect(Context c, File path, boolean extra) {
        try {
            File pending = new File(AppHome.home(c), extra ? PENDING_EXTRA : PENDING_MAIN);
            if (new File(pending, "ready").isFile()) {
                if (!JAPAN.equalsIgnoreCase(AppHome.read(new File(pending, "title"))))
                    return new Detection(false, "暂存存档格式不正确：地区与日版 MH4G 不匹配");
                String problem = archiveProblem(new File(pending, "data"), extra);
                if (problem == null) return new Detection(true, "已检测并暂存存档，下次启动游戏时应用");
                return new Detection(false, "暂存存档：" + problem);
            }
            if (path.exists() && !path.isDirectory()) return new Detection(false, "格式不正确：所选存档路径不是目录");
            if (path.isDirectory() && path.listFiles() == null) return new Detection(false, "无法读取存档目录");
            if (extra) {
                String problem = archiveProblem(path, true);
                return problem == null ? new Detection(true, "已检测到副存档") : new Detection(false, problem);
            }
            File archive = existingArchive(path, false);
            if (archive == null && !new File(AppHome.home(c), "flat_saves_ready").isFile()) {
                File root = SaveFolder.active(c);
                File legacy = SaveFolder.dataDir(root, JAPAN);
                archive = existingArchive(legacy, false);
                if (archive != null) {
                    String problem = archiveProblem(archive, false);
                    return problem == null ? new Detection(true, "已检测到旧路径的主存档，启动时将迁移")
                            : new Detection(false, problem);
                }
            }
            if (archive == null) {
                if (new File(path, "system").exists())
                    return new Detection(false, "格式不正确：system 应为文件");
                return new Detection(false, "未检测到主存档。首次游玩可由游戏创建");
            }
            String problem = archiveProblem(archive, false);
            return problem == null ? new Detection(true, "已检测到主存档") : new Detection(false, problem);
        } catch (IOException | SecurityException e) {
            return new Detection(false, "无法读取存档：" + e.getMessage());
        }
    }

    static String archiveProblem(File dir, boolean extra) throws IOException {
        if (extra) {
            if (!dir.isDirectory()) return "未检测到副存档";
            return extraSaveUser(dir) == null ?
                    "未在所选目录或其 user 子目录中检测到 card1–3 或 quest1–5，副存档可选" : null;
        }
        if (dir.isDirectory() && dir.listFiles() == null) return "无法读取主存档";
        if (!new File(dir, "system").isFile()) return "未检测到主存档的 system 文件";
        for (String name : new String[]{"system", "user1", "user2", "user3"}) {
            File file = new File(dir, name);
            if (!file.exists()) continue;
            if (!file.isFile()) return "主存档格式不正确：" + name + " 应为文件";
            try (java.io.RandomAccessFile input = new java.io.RandomAccessFile(file, "r")) {
                if (!validMainSize(name, input.length())) return "主存档文件损坏或地区不匹配：" + name;
            }
        }
        return null;
    }

    private static boolean isExtraSaveFile(String name) {
        return name.toLowerCase(Locale.ROOT).matches("card[1-3]|quest[1-5]");
    }

    private static File extraSaveUser(File dir) throws IOException {
        File child = new File(dir, "user");
        if (hasExtraSaveFiles(child)) return child;
        return hasExtraSaveFiles(dir) ? dir : null;
    }

    private static boolean hasExtraSaveFiles(File dir) throws IOException {
        if (!dir.isDirectory() || Files.isSymbolicLink(dir.toPath())) return false;
        File[] files = dir.listFiles();
        if (files == null) throw new IOException("无法读取 " + dir.getName());
        for (File file : files) {
            if (Files.isSymbolicLink(file.toPath())) continue;
            if (file.isFile() && isExtraSaveFile(file.getName())) {
                try (InputStream stream = Files.newInputStream(file.toPath())) {
                    if (stream.read() >= 0) return true;
                }
            }
        }
        return false;
    }

    private static boolean validMainSize(String name, long bytes) {
        return name.equals("system") ? bytes == 512 : bytes == 0 || bytes >= 81408 && bytes <= (512L << 10);
    }

    private static File prepareDirectory(Context c, File selected, File previous, File legacyMetadata,
                                         File other, boolean extra) throws IOException {
        restorePrevious(selected);
        checkAccessible(selected);
        File dest = dedicated(selected, extra) ? selected : availableSibling(selected, other);
        checkAccessible(dest);
        if (!hasSave(dest, extra)) {
            File source = existingArchive(selected, extra);
            boolean selectedSource = source != null;
            if (!selectedSource) source = existingArchive(previous, extra);
            if (source != null) {
                if (extra && source.equals(extraSaveUser(source))) {
                    File staged = Files.createTempDirectory(AppHome.home(c).toPath(), "extra-path-").toFile();
                    try {
                        File user = new File(staged, "user");
                        Files.createDirectory(user.toPath());
                        File[] files = source.listFiles();
                        if (files == null) throw new IOException("无法读取副存档 " + source);
                        for (File file : files) {
                            if (file.isFile() && !Files.isSymbolicLink(file.toPath()))
                                SaveFolder.copyChecked(file, new File(user, file.getName()));
                        }
                        replace(c, dest, staged, false, true);
                    } finally {
                        SaveFolder.deleteTree(staged);
                    }
                } else {
                    replace(c, dest, source, false, extra);
                }
                if (!extra) {
                    File meta = selectedSource || legacyMetadata == null
                            ? new File(source.getParentFile(), "00000001.metadata") : legacyMetadata;
                    if (!new File(source, ".metadata").isFile() && meta.isFile())
                        SaveFolder.copyChecked(meta, new File(dest, ".metadata"));
                }
            }
        }
        return dest;
    }

    private static File existingArchive(File dir, boolean extra) throws IOException {
        if (extra && extraSaveUser(dir) != null) return dir;
        if (hasSave(dir, extra)) return dir;
        if (!extra) {
            for (String suffix : new String[]{"00040000/" + JAPAN + "/data/00000001", "data/00000001", "00000001"}) {
                File candidate = new File(dir, suffix);
                if (hasSave(candidate, false)) return candidate;
            }
        } else {
            for (String id : new String[]{"000011D7", "000011d7"}) {
                File candidate = new File(dir, "00000000/" + id);
                if (hasSave(candidate, true)) return candidate;
                candidate = new File(dir, id);
                if (hasSave(candidate, true)) return candidate;
            }
        }
        return null;
    }

    private static File availableSibling(File occupied, File other) throws IOException {
        String base = occupied.getName() + "-live";
        File parent = occupied.getParentFile();
        File next = new File(parent, base);
        for (int n = 2; next.exists() || previous(next).exists() || overlap(next, other); n++)
            next = new File(parent, base + "-" + n);
        return next;
    }

    private static void applyImport(Context c, boolean extra) throws IOException {
        File target = target(c, extra);
        restorePrevious(target);
        File pending = new File(AppHome.home(c), extra ? PENDING_EXTRA : PENDING_MAIN);
        if (new File(pending, "ready").isFile()) {
            String title = AppHome.read(new File(pending, "title"));
            if (!title.equals(SaveFolder.gameTitle(c))) throw new IOException("暂存的存档地区与游戏不一致");
            replace(c, target, new File(pending, "data"), new File(pending, "user_only").isFile(), extra);
            SaveFolder.deleteTree(pending);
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
        File[] members = data.listFiles();
        if (members == null) throw new IOException("无法读取存档 " + data);
        for (File member : members) {
            if (archiveMember(member, extra)) SaveFolder.copyTree(member, new File(incoming, member.getName()));
        }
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

    static void exportExtra(ContentResolver resolver, File data, Uri title, String gameId) throws IOException {
        exportNamed(resolver, data, title, SaveActivity.extId(gameId));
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
        if (data == null) throw new IOException(extra ? "请选择直接含 card1–3 或 quest1–5 的目录，或它上一级的副存档目录"
                : "请选择含 system 的主存档文件夹，或选择备份的 title 目录");
        File home = AppHome.home(c);
        File pending = new File(home, extra ? PENDING_EXTRA : PENDING_MAIN);
        File staged = Files.createTempDirectory(home.toPath(), "save-section-").toFile();
        try {
            File destination = new File(staged, "data");
            if (extra) {
                List<Document> children = tree.children(data);
                Document user = extraSaveUser(tree, data, children);
                if (user == null) throw new IOException("所选副存档已变更，请重新选择");
                boolean userOnly = user == data;
                File stagedUser = new File(destination, "user");
                long[] remaining = {MAX_EXTRA_BYTES};
                if (userOnly) {
                    for (Document file : children) {
                        if (!file.directory) transfer(tree, file, saveChild(stagedUser, file.name), 0, remaining);
                    }
                } else {
                    transfer(tree, data, destination, 0, remaining);
                }
                if (!hasExtraSaveFiles(stagedUser))
                    throw new IOException("副存档没有可读取的 card1–3 或 quest1–5 文件");
                if (userOnly) ImportCenter.atomicText(new File(staged, "user_only"), "");
            } else {
                for (Document child : tree.children(data)) {
                    if (child.directory) continue;
                    String lower = child.name.toLowerCase(Locale.ROOT);
                    if (!lower.matches("system|user[1-3]")) continue;
                    File target = new File(destination, lower);
                    transfer(tree, child, target, 0, new long[]{512L << 10});
                    long bytes = target.length();
                    if (!validMainSize(lower, bytes))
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
        if (extra && depth > 0 && (name.equals("user") || name.equals("boss"))) return null;
        List<Document> children = tree.children(dir);
        if (extra) {
            if (extraSaveUser(tree, dir, children) != null) return dir;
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

    private static Document extraSaveUser(Tree tree, Document dir, List<Document> children) throws IOException {
        for (Document child : children) {
            if (!child.directory || !child.name.equals("user")) continue;
            for (Document file : tree.children(child)) {
                if (!file.directory && isExtraSaveFile(file.name)) return child;
            }
        }
        for (Document file : children) {
            if (!file.directory && isExtraSaveFile(file.name)) return dir;
        }
        return null;
    }

    private static void transfer(Tree tree, Document doc, File to, int depth, long[] remaining) throws IOException {
        if (depth > 12) throw new IOException("存档目录层级过深");
        if (doc.directory) {
            if (!to.isDirectory() && !to.mkdirs()) throw new IOException("无法建立存档目录");
            for (Document child : tree.children(doc))
                transfer(tree, child, saveChild(to, child.name), depth + 1, remaining);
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

    private static File saveChild(File parent, String name) throws IOException {
        if (name.isEmpty() || name.equals(".") || name.equals("..") || name.contains("/") || name.contains("\\"))
            throw new IOException("无效的存档文件名");
        return new File(parent, name);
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
