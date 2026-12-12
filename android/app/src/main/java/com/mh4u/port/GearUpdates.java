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
import android.os.Handler;
import android.os.Looper;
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
    private static boolean automaticCheck;
    private static Release automaticRelease;
    private static Activity resumedGame;

    private static final class Release {
        final String tag, apk, source;

        Release(String tag, String apk, String source) {
            this.tag = tag;
            this.apk = apk;
            this.source = source;
        }
    }

    private GearUpdates() {}

    private static SharedPreferences prefs(Context c) {
        // Keep Gear's prompt history separate from the upstream updater.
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

    // The launcher and activity lifecycle callbacks call this class on the main thread.
    static void check(Context context) {
        Context app = context.getApplicationContext();
        if (automaticCheck || !Notices.updatesOn(app)) return;
        automaticCheck = true;
        automaticRelease = null;
        Handler main = new Handler(Looper.getMainLooper());
        String source = updateSource(app);
        new Thread(() -> {
            Release found = null;
            try {
                found = latestRelease(source);
                Log.i("MH4G", "Gear update check: latest v" + releaseCode(found.tag));
            } catch (IOException | JSONException e) {
                Log.i("MH4G", "Gear update check: " + e.getClass().getSimpleName());
            } finally {
                Release result = found;
                main.post(() -> {
                    automaticCheck = false;
                    automaticRelease = result;
                    if (resumedGame != null) showAutomaticUpdate(resumedGame, null);
                });
            }
        }, "gear-update-check").start();
    }

    static void resumeGame(Activity activity) {
        resumedGame = activity;
        showAutomaticUpdate(activity, null);
    }

    static void pauseGame(Activity activity) {
        if (resumedGame == activity) resumedGame = null;
    }

    static void checkNow(Activity activity) {
        checkNow(activity, updateSource(activity));
    }

    private static void checkNow(Activity activity, String source) {
        if (manualCheck) return;
        manualCheck = true;
        Toast.makeText(activity, "正在检测更新…", Toast.LENGTH_SHORT).show();
        new Thread(() -> {
            Release found = null;
            try {
                found = latestRelease(source);
            } catch (IOException | JSONException e) {
                Log.i("MH4G", "Manual update check: " + e.getClass().getSimpleName());
            }
            Release release = found;
            activity.runOnUiThread(() -> {
                manualCheck = false;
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
                    markShown(activity, release);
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
                if (apk.equals(RELEASES + "/download/" + tag + "/" + filename)) return new Release(tag, apk, source);
            } else {
                URI mirror = https(source), download = https(apk);
                if (mirror.getHost().equalsIgnoreCase(download.getHost()) && port(mirror) == port(download)
                        && download.getPath().endsWith("/" + filename)) return new Release(tag, apk, source);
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
        if (!showAutomaticUpdate(a, next)) next.run();
    }

    private static void markShown(Activity a, Release release) {
        prefs(a).edit().putLong("shown_at", System.currentTimeMillis()).putString("shown_tag", release.tag).apply();
    }

    private static boolean showAutomaticUpdate(Activity a, Runnable next) {
        Release release = automaticRelease;
        if (release == null || manualCheck || a.isFinishing() || a.isDestroyed() || !Notices.updatesOn(a)
                || !release.source.equals(updateSource(a))) return false;
        long mine = installed(a);
        if (!isNewer(release.tag, mine)) return false;

        SharedPreferences p = prefs(a);
        long now = System.currentTimeMillis();
        long shown = p.getLong("shown_at", 0L);
        if (release.tag.equals(p.getString("shown_tag", "")) && shown <= now && now - shown < DAY) return false;

        markShown(a, release);
        Look.notice(a, "MH4G Gear 有新版本",
                "v" + releaseCode(release.tag) + " 已发布，当前版本为 v" + mine + "。",
                new Look.Choice("下载 APK", true, () -> openDownload(a, release, next)),
                new Look.Choice("稍后", false, next));
        return true;
    }
}
