package com.mh4u.port;

import java.io.*;
import java.nio.file.*;
import java.security.MessageDigest;
import java.security.NoSuchAlgorithmException;
import java.util.Arrays;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;

/** Validated quest-only import. No save-folder migration or full-save replacement. */
final class OriginalQuests {
    private static final int SIZE = 328704;
    private static final String SHA = "67032f32591931ffb3a9c83c662bcef6ebcedc5c13dc37614c839db972578d36";
    private OriginalQuests() {}

    private static byte[] read(InputStream in, int limit) throws IOException {
        ByteArrayOutputStream out = new ByteArrayOutputStream();
        byte[] buf = new byte[16384];
        int n;
        while ((n = in.read(buf)) != -1) {
            if (out.size() + n > limit) throw new IOException("任务文件超出大小限制。");
            out.write(buf, 0, n);
        }
        return out.toByteArray();
    }

    private static byte[][] unpack(InputStream in) throws IOException {
        byte[] raw = read(in, 277648);
        try {
            byte[] digest = MessageDigest.getInstance("SHA-256").digest(raw);
            for (int i = 0; i < digest.length; i++)
                if ((digest[i] & 255) != Integer.parseInt(SHA.substring(2*i, 2*i+2), 16))
                    throw new IOException("内置任务包校验失败。");
        } catch (NoSuchAlgorithmException e) { throw new IOException(e); }
        byte[][] data = new byte[5][];
        try (ZipInputStream zip = new ZipInputStream(new ByteArrayInputStream(raw))) {
            ZipEntry entry;
            while ((entry = zip.getNextEntry()) != null) {
                String name = entry.getName();
                if (!name.matches("quest[1-5]")) throw new IOException("任务包文件名异常。");
                int i = name.charAt(5) - '1';
                if (data[i] != null) throw new IOException("任务包包含重复文件。");
                data[i] = read(zip, SIZE);
            }
        }
        for (byte[] file : data)
            if (file == null || file.length != SIZE) throw new IOException("任务包不完整。");
        return data;
    }

    private static byte[] snapshot(File file) throws IOException {
        if (!PathRules.present(file)) return null;
        if (Files.isSymbolicLink(file.toPath()) || !file.isFile() || file.length() > 2L * SIZE)
            throw new IOException("无法安全读取 " + file.getName() + "，请检查副存档。");
        try (InputStream in = new FileInputStream(file)) { return read(in, 2 * SIZE); }
    }

    private static void verify(File file, byte[] expected) throws IOException {
        if (!Arrays.equals(snapshot(file), expected)) throw new IOException(file.getName() + " 校验失败或已改变。");
    }

    private static void store(File file, byte[] bytes) throws IOException {
        try (FileOutputStream out = new FileOutputStream(file)) {
            out.write(bytes);
            out.getFD().sync();
        }
        verify(file, bytes);
    }

    private static void replace(File temp, File target) throws IOException {
        Files.move(temp.toPath(), target.toPath(), StandardCopyOption.ATOMIC_MOVE, StandardCopyOption.REPLACE_EXISTING);
    }

    static synchronized String install(InputStream source, File extra, File main) throws IOException {
        byte[][] data = unpack(source), old = new byte[5][];
        File root = PathRules.directory(extra, true);
        if (PathRules.overlap(root, main)) throw new IOException("主存档和副存档需要分开。");
        File user = new File(root, "user");
        if (!PathRules.present(user)) Files.createDirectory(user.toPath());
        user = PathRules.directory(user, true);
        if (!root.equals(user.getParentFile())) throw new IOException("副存档路径异常。");
        File[] target = new File[5], temp = new File[5];
        boolean[] replaced = new boolean[5];
        boolean identical = true;
        for (int i = 0; i < 5; i++) {
            target[i] = new File(user, "quest" + (i+1));
            old[i] = snapshot(target[i]);
            identical &= Arrays.equals(data[i], old[i]);
        }
        if (identical) return "当前副存档已包含这五个任务文件，无需重复导入。";
        try {
            for (int i = 0; i < 5; i++) {
                if (Arrays.equals(data[i], old[i])) continue;
                temp[i] = File.createTempFile(".quest-", ".tmp", user);
                store(temp[i], data[i]);
            }
            for (int i = 0; i < 5; i++) {
                if (temp[i] == null) continue;
                verify(target[i], old[i]);
                replace(temp[i], target[i]);
                replaced[i] = true;
                temp[i] = null;
            }
            for (int i = 0; i < 5; i++) verify(target[i], data[i]);
        } catch (IOException | RuntimeException problem) {
            boolean restored = true;
            for (int i = 4; i >= 0; i--) if (replaced[i]) {
                try {
                    verify(target[i], data[i]);
                    if (old[i] == null) Files.delete(target[i].toPath());
                    else {
                        temp[i] = File.createTempFile(".restore-", ".tmp", user);
                        store(temp[i], old[i]);
                        replace(temp[i], target[i]);
                        temp[i] = null;
                    }
                    verify(target[i], old[i]);
                } catch (IOException | RuntimeException failure) {
                    restored = false;
                    problem.addSuppressed(failure);
                }
            }
            throw new IOException((restored ? "已撤销本次写入。" : "部分任务未能恢复，请检查副存档。")
                    + "\n" + problem.getMessage(), problem);
        } finally {
            for (File pending : temp) if (pending != null) pending.delete();
        }
        return "已导入 quest1 至 quest5，请重启游戏后查看。";
    }
}
