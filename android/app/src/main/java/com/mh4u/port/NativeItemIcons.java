package com.mh4u.port;

import android.content.Context;
import android.graphics.Bitmap;
import android.os.Handler;
import android.os.Looper;
import android.util.Log;

import java.io.BufferedReader;
import java.io.File;
import java.io.FileInputStream;
import java.io.IOException;
import java.io.InputStreamReader;
import java.io.RandomAccessFile;
import java.nio.charset.StandardCharsets;
import java.util.HashMap;
import java.util.zip.DataFormatException;
import java.util.zip.Inflater;

/** Reads one icon atlas from the player's configured dump. No extracted images on disk. */
final class NativeItemIcons {
    private static final int[] SWIZZLE = {0, 1, 4, 5, 16, 17, 20, 21};
    private static final int TEX_SIZE = 20 + 256 * 512;
    private volatile Bitmap[] icons;

    NativeItemIcons(Context context, final Runnable onReady) {
        final Context app = context.getApplicationContext();
        new Thread(new Runnable() {
            @Override public void run() {
                try {
                    icons = load(app);
                } catch (Exception e) {
                    // Leave text controls usable even if the game's files disappeared.
                    Log.w("NativeItemIcons", "Icon atlas unavailable: " + e.getClass().getSimpleName());
                    return;
                }
                if (onReady != null) new Handler(Looper.getMainLooper()).post(onReady);
            }
        }, "MH4G-item-icons").start();
    }

    Bitmap get(int id) {
        Bitmap[] ready = icons;
        return ready != null && id > 0 && id < ready.length ? ready[id] : null;
    }

    private static Bitmap[] load(Context app) throws IOException {
        File source = new File(app.getFilesDir(), "game/source.txt");
        require(source.isFile() && source.length() <= 16384);
        String base = "", update = "";
        try (BufferedReader in = new BufferedReader(new InputStreamReader(
                new FileInputStream(source), StandardCharsets.UTF_8))) {
            for (String line; (line = in.readLine()) != null;) {
                if (line.startsWith("update=")) update = line.substring(7);
                if (line.startsWith("base=")) base = line.substring(5);
            }
        }
        byte[] tex = atlas(update, true);
        if (tex == null) tex = atlas(base, false);
        require(tex != null);
        Bitmap[] result = new Bitmap[1936];
        HashMap<Integer, Bitmap> cache = new HashMap<>();
        try (BufferedReader in = new BufferedReader(new InputStreamReader(
                app.getAssets().open("dial-icons.tsv"), StandardCharsets.UTF_8))) {
            for (String line; (line = in.readLine()) != null;) {
                String[] fields = line.split("\t");
                if (fields.length != 3 || fields[2].length() != 6) continue;
                try {
                    int id = Integer.parseInt(fields[0]), cell = Integer.parseInt(fields[1]);
                    int tint = Integer.parseInt(fields[2], 16);
                    if (id <= 0 || id >= result.length || cell < 0 || cell >= 120 || tint < 0) continue;
                    int key = (cell << 24) | tint;
                    if (!cache.containsKey(key)) cache.put(key, draw(tex, cell, tint));
                    result[id] = cache.get(key);
                } catch (NumberFormatException ignored) {
                    // An invalid row should not hide all the other items.
                }
            }
        }
        return result;
    }

    private static Bitmap draw(byte[] tex, int cell, int tint) {
        int[] pixels = new int[24 * 24];
        int left = cell % 10 * 24, top = 208 + cell / 10 * 24, visible = 0;
        for (int i = 0; i < pixels.length; i++) {
            int x = left + i % 24, y = top + i / 24;
            int at = 20 + ((y >> 3) * 32 + (x >> 3)) * 64 + SWIZZLE[x & 7] + 2 * SWIZZLE[y & 7];
            int packed = tex[at] & 255;
            int a = (packed & 15) * 17, l = packed >>> 4;
            if (a != 0) visible++;
            int r = ((tint >>> 16) * l + 7) / 15;
            int g = (((tint >>> 8) & 255) * l + 7) / 15;
            int b = ((tint & 255) * l + 7) / 15;
            pixels[i] = (a << 24) | (r << 16) | (g << 8) | b;
        }
        return visible == 0 || visible == pixels.length ? null :
                Bitmap.createBitmap(pixels, 24, 24, Bitmap.Config.ARGB_8888);
    }

    private static void require(boolean ok) throws IOException {
        if (!ok) throw new IOException("Unexpected game data");
    }

    private static int u16(byte[] b, int i) {
        return (b[i] & 255) | ((b[i + 1] & 255) << 8);
    }

    private static int i32(byte[] b, int i) {
        return u16(b, i) | (u16(b, i + 2) << 16);
    }

    private static long i64(byte[] b, int i) {
        return (i32(b, i) & 0xffffffffL) | ((long) i32(b, i + 4) << 32);
    }

    /** All offsets are relative to a checked parent region. */
    private static final class Region {
        final RandomAccessFile file;
        final long pos, size;

        Region(RandomAccessFile file, long pos, long size) {
            this.file = file;
            this.pos = pos;
            this.size = size;
        }

        Region sub(long off, long length) throws IOException {
            require(off >= 0 && length >= 0 && off <= size - length);
            return new Region(file, pos + off, length);
        }

        byte[] read(long off, int length) throws IOException {
            file.seek(sub(off, length).pos);
            byte[] data = new byte[length];
            file.readFully(data);
            return data;
        }

        int find(int offset, int parent, int headerSize, String name) throws IOException {
            int bytes = name.length() * 2;
            for (int n = 0; offset != -1 && n < 4096; n++) {
                byte[] h = read(offset, headerSize);
                require(i32(h, 0) == parent);
                if (i32(h, headerSize - 4) == bytes &&
                        name.equals(new String(read((long) offset + headerSize, bytes),
                                StandardCharsets.UTF_16LE))) return offset;
                offset = i32(h, 4);
            }
            throw new IOException("RomFS entry absent");
        }
    }

    private static byte[] atlas(String path, boolean update) {
        File game = new File(path);
        if (!game.isAbsolute() || !game.isFile()) return null;
        try (RandomAccessFile file = new RandomAccessFile(game, "r")) {
            Region image = new Region(file, 0, file.length());
            byte[] head = image.read(0, 20);
            // Bound the CIA metadata read in Dump.find before allocating it.
            if (i32(head, 0) == 0x2020) require(i32(head, 16) > 0 && i32(head, 16) <= 1048576);
            Dump.Ncch n = new Dump(false).find(file);
            require(n.noCrypto && n.programId == (update ? 0x0004000E0011D700L : 0x000400000011D700L));
            if (update) require(n.cia && n.ciaTitleId == n.programId && n.ciaVersion == 4096);
            require(n.romfsOffset > 0);
            Region rom = image.sub(n.base, image.size - n.base).sub(n.romfsOffset, n.romfsSize);
            byte[] ivfc = rom.read(0, 0x60);
            require(i32(ivfc, 0) == 0x43465649 && i32(ivfc, 4) == 0x10000);
            int shift = i32(ivfc, 0x4c);
            require(shift >= 5 && shift <= 31);
            long block = 1L << shift;
            long start = (0x60 + (i32(ivfc, 8) & 0xffffffffL) + block - 1) & -block;
            Region level = rom.sub(start, i64(ivfc, 0x44));
            byte[] fs = level.read(0, 0x28);
            require(i32(fs, 0) == 0x28);
            Region dirs = level.sub(i32(fs, 12), i32(fs, 16));
            Region files = level.sub(i32(fs, 28), i32(fs, 32));
            int dir = dirs.find(i32(dirs.read(8, 4), 0), 0, 24, "data");
            int entry = files.find(i32(dirs.read(dir + 12L, 4), 0), dir, 32, "core_common.arc");
            byte[] h = files.read(entry, 32);
            int data = i32(fs, 36);
            return extract(level.sub(data, level.size - data).sub(i64(h, 8), i64(h, 16)));
        } catch (IOException | Dump.Problem | RuntimeException invalid) {
            return null;
        }
    }

    private static byte[] extract(Region arc) throws IOException {
        byte[] head = arc.read(0, 12);
        int count = u16(head, 6);
        require(i32(head, 0) == 0x00435241 && u16(head, 4) == 19 && count > 0 && count <= 4096);
        byte[] entries = arc.read(12, count * 80);
        String name = "lyt\\common\\texture\\cmn_icon_GSM_NOMIP";
        for (int i = 0; i < entries.length; i += 80) {
            if (i32(entries, i + 64) != 0x241f5deb || entries[i + name.length()] != 0 ||
                    !name.equals(new String(entries, i, name.length(), StandardCharsets.US_ASCII))) continue;
            int packed = i32(entries, i + 68);
            require(packed > 0 && packed <= 2 * TEX_SIZE &&
                    (i32(entries, i + 72) & 0x1fffffff) == TEX_SIZE);
            byte[] tex = new byte[TEX_SIZE];
            Inflater inflater = new Inflater();
            try {
                inflater.setInput(arc.read(i32(entries, i + 76), packed));
                int done = 0;
                while (done < tex.length && !inflater.finished()) {
                    int length = inflater.inflate(tex, done, tex.length - done);
                    require(length > 0);
                    done += length;
                }
                require(done == TEX_SIZE && inflater.finished());
            } catch (DataFormatException invalid) {
                throw new IOException(invalid);
            } finally {
                inflater.end();
            }
            int info = i32(tex, 8);
            require(i32(tex, 0) == 0x584554 && ((info >>> 6) & 8191) == 256 &&
                    (info >>> 19) == 512 && (info & 63) == 1 && tex[13] == 16);
            return tex;
        }
        throw new IOException("Item texture absent");
    }
}
