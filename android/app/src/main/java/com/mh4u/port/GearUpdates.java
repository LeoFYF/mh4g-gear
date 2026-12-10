// AI水印：AI_GEN_WATERMARK::GNL#GPT6#cdo_mkt#20261203#WRITE#以 MH4G Gear 发布版本触发更新提醒
package com.mh4u.port;

import android.app.Activity;
import android.content.ActivityNotFoundException;
import android.content.ClipData;
import android.content.ClipboardManager;
import android.content.Context;
import android.content.Intent;
import android.content.SharedPreferences;
import android.content.pm.PackageManager;
import android.net.Uri;
import android.util.Log;
import android.widget.Toast;

import org.json.JSONArray;
import org.json.JSONException;
import org.json.JSONObject;

import java.io.BufferedReader;
import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileReader;
import java.io.IOException;
import java.io.InputStream;
import java.net.HttpURLConnection;
import java.net.URI;
import java.net.URISyntaxException;
import java.net.URL;
import java.nio.charset.StandardCharsets;
import java.util.regex.Matcher;
import java.util.regex.Pattern;

final class GearUpdates {
    private static final String RELEASES = "https://github.com/LeoFYF/mh4g-gear/releases";
    private static final String API = "https://api.github.com/repos/LeoFYF/mh4g-gear/releases/latest";
    private static final long DAY = 24L * 60 * 60 * 1000;
    private static final int MAX_RESPONSE = 256 << 10;
    private static final Pattern TAG = Pattern.compile("v[0-9]+\\.[0-9]+\\.[0-9]+-mh4g\\.([1-9][0-9]{0,9})");
    private static boolean manualCheck;

    private static final class Release {
        final String tag, apk;

        Release(String tag, String apk) {
            this.tag = tag;
            this.apk = apk;
        }
    }

    private GearUpdates() {}

    private static SharedPreferences prefs(Context c) {
        // Start with an empty cache when upgrading from the upstream check.
        return c.getSharedPreferences("mh4g_release_updates", Context.MODE_PRIVATE);
    }

    static long releaseCode(String tag) {
        Matcher match = TAG.matcher(tag);
        return match.matches() ? Long.parseLong(match.group(1)) : 0;
    }

    static boolean isNewer(String tag, long installed) {
        return installed > 0 && releaseCode(tag) > installed;
    }

    private static long installed(Context c) {
        try {
            return c.getPackageManager().getPackageInfo(c.getPackageName(), 0).getLongVersionCode();
        } catch (PackageManager.NameNotFoundException e) {
            return 0;
        }
    }

    private static String updateSource(Context c) {
        String section = "";
        String source = API;
        try (BufferedReader reader = new BufferedReader(new FileReader(new File(AppHome.home(c), "mh4u-app.ini")))) {
            for (String line; (line = reader.readLine()) != null;) {
                line = line.trim();
                if (line.isEmpty() || line.startsWith("#") || line.startsWith(";")) continue;
                if (line.startsWith("[") && line.endsWith("]")) {
                    section = line.substring(1, line.length() - 1).trim();
                    continue;
                }
                int equals = line.indexOf('=');
                if (equals > 0 && section.equalsIgnoreCase("Interface")
                        && line.substring(0, equals).trim().equalsIgnoreCase("UpdateSource")) {
                    String value = line.substring(equals + 1).trim();
                    source = value.isEmpty() ? API : value;
                }
            }
        } catch (IOException ignored) {
        }
        return source;
    }

    static synchronized void check(Context context) {
        Context app = context.getApplicationContext();
        if (manualCheck || !Notices.updatesOn(app)) return;
        SharedPreferences p = prefs(app);
        String source = updateSource(app);
        long now = System.currentTimeMillis();
        long last = p.getLong("checked_at", 0L);
        if (source.equals(p.getString("checked_source", "")) && last <= now && now - last < DAY) return;
        p.edit().putString("checked_source", source).putLong("checked_at", now).apply();
        new Thread(() -> {
            try {
                remember(app, source, latestRelease(source));
            } catch (Exception e) {
                Log.i("MH4G", "Gear update check: " + e.getClass().getSimpleName());
            }
        }, "gear-update-check").start();
    }

    static void checkNow(Activity activity) {
        checkNow(activity, updateSource(activity));
    }

    private static synchronized void checkNow(Activity activity, String source) {
        if (manualCheck) return;
        manualCheck = true;
        Toast.makeText(activity, "正在检测更新…", Toast.LENGTH_SHORT).show();
        Context app = activity.getApplicationContext();
        new Thread(() -> {
            Release found = null;
            try {
                found = latestRelease(source);
                remember(app, source, found);
            } catch (IOException | JSONException e) {
                Log.i("MH4G", "Manual update check: " + e.getClass().getSimpleName());
            } finally {
                synchronized (GearUpdates.class) {
                    manualCheck = false;
                }
            }
            Release release = found;
            activity.runOnUiThread(() -> {
                if (activity.isFinishing() || activity.isDestroyed()) return;
                long mine = installed(activity);
                if (release == null && !API.equals(source)) {
                    Look.notice(activity, "国内更新源不可用", "请检查网络和更新源配置。也可以尝试从 GitHub 检查。",
                            new Look.Choice("从 GitHub 检查", true, () -> checkNow(activity, API)),
                            new Look.Choice("关闭", false, null));
                } else if (release == null || mine == 0) {
                    Look.notice(activity, "检测更新失败", "请检查网络后重试。",
                            new Look.Choice("关闭", true, null));
                } else if (!isNewer(release.tag, mine)) {
                    Look.notice(activity, "已是最新版本", "当前版本为 v" + mine + "。",
                            new Look.Choice("关闭", true, null));
                } else {
                    Look.notice(activity, "发现新版本", "v" + releaseCode(release.tag) + " 已发布，当前版本为 v" + mine + "。",
                            new Look.Choice("下载 APK", true, () -> openDownload(activity, release, null)),
                            new Look.Choice("关闭", false, null));
                }
            });
        }, "gear-manual-update").start();
    }

    static void checkFromGame() {
        Activity game = org.libsdl.app.SDLActivity.getContext();
        if (game != null) game.runOnUiThread(() -> checkNow(game));
    }

    private static void remember(Context c, String source, Release release) {
        if (!source.equals(updateSource(c))) return;
        prefs(c).edit().putString("latest", release.tag).putString("latest_apk", release.apk)
                .putString("release_source", source).putString("checked_source", source)
                .putLong("checked_at", System.currentTimeMillis()).apply();
    }

    private static void openDownload(Activity activity, Release release, Runnable next) {
        try {
            activity.startActivity(new Intent(Intent.ACTION_VIEW, Uri.parse(release.apk)));
            if (next != null) activity.finish();
        } catch (ActivityNotFoundException | SecurityException e) {
            Look.notice(activity, "无法打开下载", "可以复制 APK 链接，在浏览器中打开。",
                    new Look.Choice("复制链接", true, () -> {
                        ClipboardManager clipboard = activity.getSystemService(ClipboardManager.class);
                        if (clipboard != null) clipboard.setPrimaryClip(ClipData.newPlainText("MH4G Gear APK", release.apk));
                        if (next != null) next.run();
                    }),
                    new Look.Choice(next == null ? "关闭" : "继续游戏", false, next));
        }
    }

    private static URI https(String value) throws IOException {
        try {
            URI uri = new URI(value);
            if ("https".equalsIgnoreCase(uri.getScheme()) && uri.getHost() != null
                    && uri.getRawUserInfo() == null && uri.getRawFragment() == null) return uri;
        } catch (URISyntaxException ignored) {
        }
        throw new IOException("Invalid HTTPS update URL");
    }

    private static int port(URI uri) { return uri.getPort() == -1 ? 443 : uri.getPort(); }

    private static Release releaseFrom(JSONObject manifest, String source) throws IOException {
        String tag = manifest.optString("tag_name");
        if (releaseCode(tag) == 0 || manifest.optBoolean("draft") || manifest.optBoolean("prerelease"))
            throw new IOException("No supported stable release");
        String filename = "MH4G-Gear-v" + releaseCode(tag) + ".apk";
        JSONArray assets = manifest.optJSONArray("assets");
        if (assets != null) for (int i = 0; i < assets.length(); i++) {
            JSONObject asset = assets.optJSONObject(i);
            if (asset == null || !filename.equals(asset.optString("name"))) continue;
            String apk = asset.optString("browser_download_url");
            if (API.equals(source)) {
                if (apk.equals(RELEASES + "/download/" + tag + "/" + filename)) return new Release(tag, apk);
            } else {
                URI mirror = https(source), download = https(apk);
                if (mirror.getHost().equalsIgnoreCase(download.getHost()) && port(mirror) == port(download)
                        && download.getPath().endsWith("/" + filename)) return new Release(tag, apk);
            }
        }
        throw new IOException("Missing versioned APK in update manifest");
    }

    private static Release latestRelease(String source) throws IOException, JSONException {
        HttpURLConnection http = (HttpURLConnection) https(source).toURL().openConnection();
        try {
            http.setInstanceFollowRedirects(false);
            http.setUseCaches(false);
            http.setConnectTimeout(8000);
            http.setReadTimeout(8000);
            http.setRequestProperty("Accept", "application/json");
            http.setRequestProperty("User-Agent", "MH4G-Gear");
            if (http.getResponseCode() != HttpURLConnection.HTTP_OK) throw new IOException("Update source unavailable");
            ByteArrayOutputStream body = new ByteArrayOutputStream();
            try (InputStream in = http.getInputStream()) {
                byte[] buffer = new byte[8192];
                for (int read; (read = in.read(buffer)) != -1; ) {
                    if (body.size() + read > MAX_RESPONSE) throw new IOException("Release response is too large");
                    body.write(buffer, 0, read);
                }
            }
            return releaseFrom(new JSONObject(new String(body.toByteArray(), StandardCharsets.UTF_8)), source);
        } finally {
            http.disconnect();
        }
    }

    static void beforeGame(Activity a, Runnable next) {
        SharedPreferences p = prefs(a);
        String tag = p.getString("latest", "");
        String apk = p.getString("latest_apk", "");
        long mine = installed(a);
        long now = System.currentTimeMillis();
        long shown = p.getLong("shown_at", 0L);
        boolean alreadyShown = tag.equals(p.getString("shown_tag", "")) && shown <= now && now - shown < DAY;
        if (!Notices.updatesOn(a) || !updateSource(a).equals(p.getString("release_source", ""))
                || apk.isEmpty() || !isNewer(tag, mine) || alreadyShown) {
            next.run();
            return;
        }

        p.edit().putLong("shown_at", now).putString("shown_tag", tag).apply();
        Look.notice(a, "MH4G Gear 有新版本",
                "v" + releaseCode(tag) + " 已发布，当前版本为 v" + mine + "。",
                new Look.Choice("下载 APK", true, () -> openDownload(a, new Release(tag, apk), next)),
                new Look.Choice("稍后", false, next));
    }
}
