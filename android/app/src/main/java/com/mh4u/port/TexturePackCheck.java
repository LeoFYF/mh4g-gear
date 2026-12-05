package com.mh4u.port;

import android.graphics.Bitmap;
import android.graphics.BitmapFactory;

import org.json.JSONArray;
import org.json.JSONException;
import org.json.JSONObject;

import java.io.File;
import java.io.IOException;
import java.io.RandomAccessFile;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.HashSet;
import java.util.Iterator;
import java.util.Set;
import java.util.regex.Pattern;
import java.util.stream.Stream;

/** Checks for a readable colour texture using the renderer's pack layout and name rules. */
final class TexturePackCheck {
    private static final byte[] KTX2 = {(byte) 0xab, 'K', 'T', 'X', ' ', '2', '0', (byte) 0xbb, 13, 10, 26, 10};
    private static final Pattern STEM = Pattern.compile("tex1_[0-9]+x[0-9]+_(?:0[xX])?[a-fA-F0-9]{1,16}_[0-9]+.*");
    private static final Pattern HASH = Pattern.compile("^\\s*(?:0[xX])?[a-fA-F0-9]{1,16}(?![a-fA-F0-9])");
    private static final String MISSING = "未检测到材质包。材质包可选";

    private TexturePackCheck() {}

    static String problem(File root) {
        try {
            if (!root.exists()) return MISSING;
            if (!root.isDirectory()) return "格式不正确：材质路径不是目录";
            File[] members = root.listFiles();
            if (members == null) return "无法读取材质目录";
            for (File file : members) {
                if (file.isFile() && (file.getName().equals("pack.json") || file.getName().startsWith("tex1_")))
                    return inspectPack(root);
            }
            String problem = MISSING;
            for (File file : members) {
                if (file.isDirectory()) {
                    String issue = inspectPack(file);
                    if (issue == null) return null;
                    if (!MISSING.equals(issue)) problem = issue;
                } else if (file.isFile() && looksLikePackFile(file.getName())) {
                    problem = "格式不正确：请选择解压后的材质包目录，内含带哈希的 PNG 或 KTX2";
                }
            }
            return problem;
        } catch (SecurityException e) {
            return "无法读取材质目录";
        }
    }

    private static String inspectPack(File folder) {
        try {
            Set<String> mapped = mappedFiles(new File(folder, "pack.json"));
            boolean candidate = false;
            String issue = null;
            try (Stream<Path> paths = Files.walk(folder.toPath(), 65)) {
                Iterator<Path> entries = paths.iterator();
                while (entries.hasNext()) {
                    Path path = entries.next();
                    if (!Files.isRegularFile(path)) continue;
                    File file = path.toFile();
                    String name = file.getName();
                    String[] parts = name.split("\\.", -1);
                    candidate |= looksLikePackFile(name) || name.equals("pack.json");
                    if (parts.length < 2 || parts.length > 3 || parts.length == 3 && parts[1].equals("norm")) continue;
                    String ext = parts[parts.length - 1];
                    if ((!ext.equals("png") && !ext.equals("ktx2"))
                            || (!mapped.contains(name) && !STEM.matcher(parts[0]).matches())) continue;
                    try (RandomAccessFile input = new RandomAccessFile(file, "r")) {
                        if (ext.equals("png") ? readablePng(file, input) : readableKtx2(input)) return null;
                        issue = "材质文件损坏或编码不受支持：" + name;
                    } catch (IOException e) {
                        issue = "无法读取材质文件：" + name;
                    }
                }
            }
            if (issue != null) return issue;
            return candidate ? "材质包格式不正确：未找到带哈希的 PNG 或 KTX2 颜色贴图" : MISSING;
        } catch (JSONException e) {
            return "材质包格式不正确：pack.json " + e.getMessage();
        } catch (IOException | java.io.UncheckedIOException | SecurityException e) {
            return "无法读取材质包目录：" + folder.getName();
        }
    }

    private static boolean looksLikePackFile(String name) {
        return name.startsWith("tex1_") || name.matches("(?i).*\\.(png|ktx2?|dds|zip|7z|rar)");
    }

    private static Set<String> mappedFiles(File config) throws IOException, JSONException {
        Set<String> mapped = new HashSet<>();
        if (!config.isFile()) return mapped;
        JSONObject pack = new JSONObject(new String(Files.readAllBytes(config.toPath()), StandardCharsets.UTF_8));
        JSONObject options = pack.getJSONObject("options");
        for (String key : new String[]{"skip_mipmap", "flip_png_files", "use_new_hash"})
            if (!(options.opt(key) instanceof Boolean)) throw new JSONException("缺少布尔选项 " + key);
        if (!pack.has("textures")) return mapped;
        JSONObject textures = pack.getJSONObject("textures");
        for (Iterator<String> keys = textures.keys(); keys.hasNext();) {
            String key = keys.next();
            if (!HASH.matcher(key).find()) continue;
            Object value = textures.opt(key);
            if (value instanceof String) mapped.add(basename((String) value));
            else if (value instanceof JSONArray) {
                JSONArray names = (JSONArray) value;
                for (int i = 0; i < names.length(); i++)
                    if (names.opt(i) instanceof String) mapped.add(basename((String) names.opt(i)));
            }
        }
        return mapped;
    }

    private static String basename(String path) {
        return path.substring(Math.max(path.lastIndexOf('/'), path.lastIndexOf('\\')) + 1);
    }

    private static boolean readablePng(File path, RandomAccessFile input) throws IOException {
        if (input.length() < 33 || input.readLong() != 0x89504e470d0a1a0aL) return false;
        BitmapFactory.Options options = new BitmapFactory.Options();
        options.inJustDecodeBounds = true;
        BitmapFactory.decodeFile(path.getPath(), options);
        if (!validSize(options.outWidth, options.outHeight)) return false;
        options.inJustDecodeBounds = false;
        options.inSampleSize = Integer.highestOneBit(Math.max(1, Math.max(options.outWidth, options.outHeight) / 256));
        Bitmap image = BitmapFactory.decodeFile(path.getPath(), options);
        if (image == null) return false;
        image.recycle();
        return true;
    }

    private static boolean readableKtx2(RandomAccessFile input) throws IOException {
        if (input.length() < 104) return false;
        byte[] bytes = new byte[104];
        input.readFully(bytes);
        for (int i = 0; i < KTX2.length; i++) if (bytes[i] != KTX2[i]) return false;
        ByteBuffer header = ByteBuffer.wrap(bytes).order(ByteOrder.LITTLE_ENDIAN);
        int format = header.getInt(12), scheme = header.getInt(44);
        if (!validSize(header.getInt(20), header.getInt(24))
                || Integer.compareUnsigned(header.getInt(28), 1) > 0 || Integer.compareUnsigned(header.getInt(32), 1) > 0
                || header.getInt(36) != 1) return false;
        long offset = header.getLong(80), size = header.getLong(88);
        if (offset < 104 || size <= 0 || offset > input.length() - size) return false;
        return format == 0 || (scheme == 0 || scheme == 2) && (format == 37 || format == 43 || format == 145 || format == 146);
    }

    private static boolean validSize(int width, int height) {
        return width > 0 && height > 0 && width <= 16384 && height <= 16384;
    }
}
