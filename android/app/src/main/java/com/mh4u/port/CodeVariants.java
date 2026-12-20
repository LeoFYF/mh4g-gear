package com.mh4u.port;

import android.content.Context;

import java.io.File;
import java.io.IOException;
import java.io.InputStream;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.security.MessageDigest;
import java.security.NoSuchAlgorithmException;
import java.util.ArrayList;
import java.util.Collections;
import java.util.List;
import java.util.Map;
import java.util.TreeMap;

final class CodeVariants {
    private static final String TITLE = "000400000011D700", UPDATE = "0004000E0011D700";
    private static final String[] IPS = {"exefs/code.ips", "code.ips"};
    private static final String[] OTHER = {"exefs/code.bps", "exefs/code.bin", "code.bps", "code.bin", "exheader.bin"};
    private static final long MAX_PATCH = 16L << 20;

    private CodeVariants() {}

    private static File firstFile(File folder, String[] names) {
        for (String name : names) {
            File path = new File(folder, name);
            if (path.isFile()) return path;
        }
        return null;
    }

    private static boolean containsCode(File dir) {
        return firstFile(dir, IPS) != null || firstFile(dir, OTHER) != null;
    }

    private static boolean modName(String name) {
        return !name.isEmpty() && !name.startsWith(".") && !name.startsWith("_")
                && (!name.matches("(?i)[0-9a-f]{16}") || name.equalsIgnoreCase(TITLE) || name.equalsIgnoreCase(UPDATE));
    }

    static List<String> codeMods(File directory) {
        List<String> out = new ArrayList<>();
        File[] folders = directory.listFiles(File::isDirectory);
        if (folders != null) {
            for (File folder : folders) {
                if (!modName(folder.getName())) continue;
                if (containsCode(folder) || containsCode(new File(folder, TITLE)) || containsCode(new File(folder, UPDATE))) {
                    out.add(folder.getName());
                }
            }
        }
        Collections.sort(out);
        return out;
    }

    static List<File> enabledMods(File root) throws IOException {
        Map<String, File> folders = new TreeMap<>(CodeVariants::compareNames);
        File[] children = root.listFiles(File::isDirectory);
        if (children == null && root.isDirectory()) throw new IOException("无法读取模组目录");
        if (children != null) {
            for (File folder : children) {
                String name = folder.getName();
                if (modName(name) && !name.equalsIgnoreCase(UPDATE)) folders.put(name, folder);
            }
        }
        List<File> enabled = new ArrayList<>();
        File order = new File(root, "load_order.txt");
        if (order.isFile()) {
            for (String line : Files.readAllLines(order.toPath(), StandardCharsets.UTF_8)) {
                String name = line.trim();
                if (name.startsWith("# off: ")) folders.remove(name.substring(7).trim());
                else if (!name.startsWith("#")) {
                    File folder = folders.remove(name);
                    if (folder != null) enabled.add(folder);
                }
            }
        }
        enabled.addAll(folders.values());
        return enabled;
    }

    private static List<File> activePatches(File root) throws IOException {
        List<File> enabled = enabledMods(root);
        List<File> patches = new ArrayList<>();
        for (File folder : enabled) {
            if (firstFile(folder, OTHER) != null) throw new IOException("当前模组包含其他代码文件");
            File patch = firstFile(folder, IPS);
            if (patch == null) continue;
            if (patch.length() > MAX_PATCH) throw new IOException("IPS 补丁过大");
            patches.add(patch);
        }
        return patches;
    }

    private static int compareNames(String a, String b) {
        int i = 0, j = 0;
        while (i < a.length() && j < b.length()) {
            int x = a.codePointAt(i), y = b.codePointAt(j);
            if (x != y) return Integer.compare(x, y);
            i += Character.charCount(x);
            j += Character.charCount(y);
        }
        return Integer.compare(a.length() - i, b.length() - j);
    }

    private static String identity(File file) throws IOException {
        if (!file.isFile() || !file.canRead()) throw new IOException("无法读取游戏文件");
        return file.getAbsolutePath() + "\n" + file.length() + "\n" + (file.lastModified() / 1000) + "\n";
    }

    private static MessageDigest digest() {
        try {
            return MessageDigest.getInstance("SHA-256");
        } catch (NoSuchAlgorithmException e) {
            throw new IllegalStateException(e);
        }
    }

    private static String hex(byte[] bytes) {
        StringBuilder result = new StringBuilder(bytes.length * 2);
        for (byte b : bytes) {
            result.append(Character.forDigit((b >>> 4) & 15, 16));
            result.append(Character.forDigit(b & 15, 16));
        }
        return result.toString();
    }

    private static String hash(File file) throws IOException {
        MessageDigest digest = digest();
        try (InputStream input = Files.newInputStream(file.toPath())) {
            byte[] bytes = new byte[65536];
            for (int n; (n = input.read(bytes)) != -1; ) digest.update(bytes, 0, n);
        }
        return hex(digest.digest());
    }

    private static String option(List<String> lines, String key) {
        String prefix = key + "=";
        for (String line : lines) if (line.startsWith(prefix)) return line.substring(prefix.length());
        return "";
    }

    static void selectForLaunch(Context context) throws IOException {
        File variants = new File(context.getFilesDir(), "builder/work/variants");
        File stamp = new File(context.getFilesDir(), "active_ips_library.txt");
        if (!variants.isDirectory() && !stamp.isFile()) return;
        String selected = variants.isDirectory() ? changeLaunchLibrary(context, variants) : "";
        if (!selected.equals(AppHome.read(stamp))) {
            // The native copy's old size/mtime check cannot distinguish two equal-size library variants.
            Files.deleteIfExists(new File(context.getFilesDir(), "libmh4g_code_native.so").toPath());
            if (selected.isEmpty()) Files.deleteIfExists(stamp.toPath());
            else ImportCenter.atomicText(stamp, selected + "\n");
        }
    }

    private static String changeLaunchLibrary(Context context, File variants) {
        File launch = new File(AppHome.home(context), "launch.txt");
        try {
            List<String> lines = Files.readAllLines(launch.toPath(), StandardCharsets.UTF_8);
            String game = option(lines, "game"), user = option(lines, "user");
            if (game.isEmpty() || user.isEmpty() || option(lines, "code").isEmpty()) return "";
            List<String> sources = Files.readAllLines(new File(game, "source.txt").toPath(), StandardCharsets.UTF_8);
            String base = option(sources, "base"), update = option(sources, "update");
            String libId = GameFolderActivity.wantedId(context);
            if (base.isEmpty() || update.isEmpty() || libId.isEmpty()) return "";
            StringBuilder signature = new StringBuilder(libId).append('\n')
                    .append(identity(new File(base))).append(identity(new File(update)));
            List<File> patches = activePatches(new File(user, "load/mods"));
            // Standard builds own the base library. Never override it with a pre-upgrade cache.
            if (patches.isEmpty()) return "";
            for (File file : patches) signature.append(hash(file)).append('\n');
            for (String format : new String[]{"mh4g-ips-v2\n", "mh4g-ips-v1\n"}) {
                String key = hex(digest().digest((format + signature).getBytes(StandardCharsets.UTF_8)));
                File cache = new File(variants, key);
                File library = new File(cache, "libmh4g_code_native.so");
                String checksum = AppHome.read(new File(cache, "sha256.txt"));
                if (!library.isFile() || !libId.equals(AppHome.read(new File(cache, "libmh4g_code_native.id")))
                        || !hash(library).equals(checksum)) continue;
                for (int i = 0; i < lines.size(); ++i) {
                    if (lines.get(i).startsWith("code=")) lines.set(i, "code=" + library.getAbsolutePath());
                }
                ImportCenter.atomicText(launch, String.join("\n", lines) + "\n");
                android.util.Log.i("MH4G", "Loaded the cached game library for IPS variant " + key);
                return key + " " + checksum;
            }
            return "";
        } catch (IOException | SecurityException e) {
            android.util.Log.i("MH4G", "IPS library cache unavailable: " + e.getMessage());
            return "";
        }
    }
}
