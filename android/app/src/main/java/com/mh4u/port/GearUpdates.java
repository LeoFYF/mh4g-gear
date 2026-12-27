// AI水印：AI_GEN_WATERMARK::GNL#GPT6#cdo_mkt#20261203#WRITE#以 MH4G Gear 发布版本触发更新提醒
package com.mh4u.port;

import android.app.Activity;
import android.app.Dialog;
import android.content.ActivityNotFoundException;
import android.content.ClipData;
import android.content.ClipboardManager;
import android.content.Context;
import android.content.Intent;
import android.content.SharedPreferences;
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
import java.lang.ref.WeakReference;
import java.net.HttpURLConnection;
import java.net.URI;
import java.net.URISyntaxException;
import java.net.URL;
import java.nio.charset.StandardCharsets;
import java.util.WeakHashMap;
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

    static final class Release {
        final String tag, apk, source;

        final long code;
        final String notes;

        Release(String tag, String apk, String source) {
            this(tag, apk, source, releaseCode(tag), "");
        }

        Release(String tag, String apk, String source, long code, String notes) {
            this.code = code;
            this.notes = notes;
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

    private static String updateSource(Context c) {
        return interfaceValue(c, "UpdateSource", API);
    }

    static boolean updatesOn(Context c) {
        String value = interfaceValue(c, "Updates", "on");
        // Keep "never" for older installations, alongside the native off values.
        return !("off".equalsIgnoreCase(value) || "0".equals(value) || "false".equalsIgnoreCase(value)
                || "no".equalsIgnoreCase(value) || "hidden".equalsIgnoreCase(value) || "never".equalsIgnoreCase(value));
    }

    // Read the last matching entry, including across repeated sections, as app_settings.cpp does.
    private static String interfaceValue(Context c, String key, String fallback) {
        String section = "";
        String found = fallback;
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
                        && line.substring(0, equals).trim().equalsIgnoreCase(key)) {
                    String value = line.substring(equals + 1).trim();
                    found = value.isEmpty() ? fallback : value;
                }
            }
        } catch (IOException ignored) {
        }
        return found;
    }

    // The launcher and activity lifecycle callbacks call this class on the main thread.
    static void check(Context context) {
        Context app = context.getApplicationContext();
        if (automaticCheck || !updatesOn(app)) return;
        automaticCheck = true;
        automaticRelease = null;
        Handler main = new Handler(Looper.getMainLooper());
        String source = updateSource(app);
        new Thread(() -> {
            Release found = null;
            try {
                found = latestRelease(source);
                Log.i("MH4G", "Gear update check: latest v" + releaseCode(found.tag));
            } catch (IOException | JSONException | SecurityException e) {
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
        paused.remove(activity);
        resumedGame = activity;
        showAutomaticUpdate(activity, null);
    }

    static void pauseGame(Activity activity) {
        paused.put(activity, Boolean.TRUE);
        if (resumedGame == activity) resumedGame = null;
    }

    // These callbacks run on the UI thread. A completed request can still own a visible dialog.
    private static final WeakHashMap<Activity, Boolean> paused = new WeakHashMap<>();
    private static final WeakHashMap<Activity, WeakReference<Dialog>> dialogs = new WeakHashMap<>();

    private static boolean showingUpdate(Activity activity) {
        WeakReference<Dialog> ref = dialogs.get(activity);
        Dialog dialog = ref == null ? null : ref.get();
        return dialog != null && dialog.isShowing();
    }

    private static void notice(Activity activity, String title, CharSequence body, Look.Choice... choices) {
        dialogs.put(activity, new WeakReference<>(Look.notice(activity, title, body, choices)));
    }

    static void checkNow(Activity activity) {
        checkNow(activity, updateSource(activity));
    }

    private static void checkNow(Activity activity, String source) {
        if (manualCheck || showingUpdate(activity)) return;
        manualCheck = true;
        Toast.makeText(activity, "正在检测更新…", Toast.LENGTH_SHORT).show();
        new Thread(() -> {
            Release found = null;
            try {
                found = latestRelease(source);
            } catch (IOException | JSONException | SecurityException e) {
                Log.i("MH4G", "Manual update check: " + e.getClass().getSimpleName());
            }
            Release release = found;
            activity.runOnUiThread(() -> {
                manualCheck = false;
                if (activity.isFinishing() || activity.isDestroyed() || paused.containsKey(activity)) return;
                long mine = GearVersion.installed(activity);
                if (release == null && !API.equals(source)) {
                    notice(activity, "国内更新源不可用", "请检查网络和更新源配置。也可以尝试从 GitHub 检查。",
                            new Look.Choice("从 GitHub 检查", true, () -> checkNow(activity, API)),
                            new Look.Choice("关闭", false, null));
                } else if (release == null || mine == 0) {
                    notice(activity, "检测更新失败", "请检查网络后重试。",
                            new Look.Choice("关闭", true, null));
                } else if (!isNewer(release.tag, mine)) {
                    notice(activity, "暂无正式更新", "当前 v" + mine + "，正式版 v" + releaseCode(release.tag) + "。如需从灰度返回，请等待更高的正式版覆盖安装，勿卸载。",
                            new Look.Choice("关闭", true, null));
                } else {
                    markShown(activity, release);
                    notice(activity, "发现新版本", "v" + releaseCode(release.tag) + " 已发布，当前版本为 v" + mine + "。",
                            new Look.Choice("下载 APK", true, () -> openDownload(activity, release, null)),
                            new Look.Choice("关闭", false, null));
                }
            });
        }, "gear-manual-update").start();
    }

    private static final Pattern GRAY = Pattern.compile("v1\\.0\\.2-mh4g-(gray|restore-gray|restore-stable)\\.([1-9][0-9]{0,9})");

    static Release bestGray(JSONArray page, Release best, String channel, long mine) {
        for (int i = 0; i < page.length(); i++) {
            JSONObject item = page.optJSONObject(i);
            if (item == null || !Boolean.FALSE.equals(item.opt("draft"))
                    || !Boolean.TRUE.equals(item.opt("prerelease"))) continue;
            String tag = item.optString("tag_name");
            Matcher match = GRAY.matcher(tag);
            if (!match.matches() || !channel.equals(match.group(1))) continue;
            long code = Long.parseLong(match.group(2));
            if (code > 2100000000L || (best != null && code <= best.code)) continue;
            String file = "MH4G-Gear-" + channel + "-arm64-v" + code + ".apk";
            String url = RELEASES + "/download/" + tag + "/" + file;
            JSONArray assets = item.optJSONArray("assets");
            if (assets == null) continue;
            for (int k = 0; k < assets.length(); k++) {
                JSONObject asset = assets.optJSONObject(k);
                if (asset == null || !file.equals(asset.optString("name"))
                        || !"uploaded".equals(asset.optString("state"))
                        || !url.equals(asset.optString("browser_download_url"))) continue;
                String body = item.optString("body", "").split("## 下载", 2)[0].trim();
                if (!channel.equals("gray")) {
                    Matcher target = Pattern.compile("^恢复内容 v([1-9][0-9]{0,9})\\s").matcher(body);
                    if (!target.find() || Long.parseLong(target.group(1)) >= mine || code <= mine) continue;
                }
                best = new Release(tag, url, API, code,
                        body.isEmpty() ? "未提供灰度说明" : body.substring(0, Math.min(240, body.length())));
                break;
            }
        }
        return best;
    }

    static Release newerStable(JSONArray page, Release best, long mine) {
        for (int i = 0; i < page.length(); i++) {
            JSONObject item = page.optJSONObject(i);
            if (item == null || !Boolean.FALSE.equals(item.opt("draft"))
                    || !Boolean.FALSE.equals(item.opt("prerelease"))) continue;
            try {
                Release r = releaseFrom(item, API);
                if (r.code > mine && r.code <= 2100000000L && (best == null || r.code > best.code))
                    best = new Release(r.tag, r.apk, API, r.code, "升级至正式版 v" + r.code);
            } catch (IOException ignored) {
                // Ignore releases without a matching public Android asset.
            }
        }
        return best;
    }

    private static void restore(Activity game, long mine, Release stable, Release previous) {
        java.util.ArrayList<Look.Choice> options = new java.util.ArrayList<>();
        for (Release r : new Release[]{stable, previous}) {
            if (r == null) continue;
            String label = (r == stable ? "正式版内容" : "旧灰度内容") + " · 安装 v" + r.code;
            options.add(new Look.Choice(label, false, () ->
                    notice(game, label, r.notes + "\n可能不兼容新版配置或 MOD。先备份存档、配置、MOD 和外置库。仅确认同签名覆盖安装，失败请停止，勿卸载或清数据。",
                            new Look.Choice("下载恢复包", true, () -> openDownload(game, r, null)),
                            new Look.Choice("取消", false, null))));
        }
        String info = options.isEmpty() ? "暂无适用恢复包，请等待更高版本的正式版或恢复包。"
                : "程序内容可回退，安装版本码继续增加。请核对内容版本。";
        options.add(new Look.Choice("关闭", false, null));
        notice(game, "回退版本", "当前 v" + mine + "。" + info + "不能直接降级，勿卸载。", options.toArray(new Look.Choice[0]));
    }

    static void grayFromGame() {
        Activity game = org.libsdl.app.SDLActivity.getContext();
        if (game == null) return;
        game.runOnUiThread(() -> {
            if (manualCheck || showingUpdate(game)) return;
            manualCheck = true;
            Toast.makeText(game, "正在检测 GitHub 灰度更新…", Toast.LENGTH_SHORT).show();
            new Thread(() -> {
                Release best = null, stable = null, previous = null, official = null;
                long installed = GearVersion.installed(game);
                boolean complete = false;
                try {
                    for (int n = 1; n <= 20; n++) {
                        JSONArray page = new JSONArray(fetch(API.replace("/latest", "?per_page=20&page=" + n)));
                        official = newerStable(page, official, installed);
                        best = bestGray(page, best, "gray", installed);
                        stable = bestGray(page, stable, "restore-stable", installed);
                        previous = bestGray(page, previous, "restore-gray", installed);
                        if (page.length() < 20) { complete = true; break; }
                    }
                } catch (IOException | JSONException | SecurityException e) {
                    Log.i("MH4G", "Gray check: " + e.getClass().getSimpleName());
                }
                Release result = best, back = official != null ? official : stable, prior = previous;
                boolean ok = complete;
                game.runOnUiThread(() -> {
                    manualCheck = false;
                    if (game.isFinishing() || game.isDestroyed() || paused.containsKey(game)) return;
                    long mine = GearVersion.installed(game);
                    String tip = "\n测试版可能不稳定，请先备份存档和配置。回正式版请等更高版本并覆盖安装，勿卸载。";
                    Look.Choice close = new Look.Choice("关闭", false, null);
                    Look.Choice rollback = new Look.Choice("回退版本", false,
                            () -> restore(game, mine, back, prior));
                    if (!ok || mine == 0 || mine != installed)
                        notice(game, "检测灰度更新失败", "无法获取完整版本信息，请稍后重试。", close);
                    else if (result == null)
                        notice(game, "暂无适用灰度版", "当前版本 v" + mine + tip, rollback, close);
                    else if (result.code <= mine)
                        notice(game, "没有更新的灰度版", "当前 v" + mine + "，最新灰度 v" + result.code + "\n" + result.notes + tip, rollback, close);
                    else
                        notice(game, "发现灰度版 v" + result.code, "当前 v" + mine + "\n" + result.notes + tip,
                                new Look.Choice("下载灰度 APK", true, () -> openDownload(game, result, null)), rollback, close);
                });
            }, "gear-gray-update").start();
        });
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
            notice(activity, "无法打开下载", "可以复制 APK 链接，在浏览器中打开。",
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
        if (releaseCode(tag) == 0 || releaseCode(tag) > 2100000000L
                || manifest.optBoolean("draft") || manifest.optBoolean("prerelease")
                || API.equals(source) && (!Boolean.FALSE.equals(manifest.opt("draft"))
                                        || !Boolean.FALSE.equals(manifest.opt("prerelease"))))
            throw new IOException("No supported stable release");
        String filename = "MH4G-Gear-v" + releaseCode(tag) + ".apk";
        JSONArray assets = manifest.optJSONArray("assets");
        if (assets != null) for (int i = 0; i < assets.length(); i++) {
            JSONObject asset = assets.optJSONObject(i);
            if (asset == null || !filename.equals(asset.optString("name"))) continue;
            String apk = asset.optString("browser_download_url");
            if (API.equals(source)) {
                if ("uploaded".equals(asset.optString("state"))
                        && apk.equals(RELEASES + "/download/" + tag + "/" + filename))
                    return new Release(tag, apk, source);
            } else {
                // A mirror may omit state. When supplied it must describe a completed upload.
                if (asset.opt("state") != null && !"uploaded".equals(asset.opt("state"))) continue;
                URI mirror = https(source), download = https(apk);
                if (mirror.getHost().equalsIgnoreCase(download.getHost()) && port(mirror) == port(download)
                        && download.getPath().endsWith("/" + filename)) return new Release(tag, apk, source);
            }
        }
        throw new IOException("Missing versioned APK in update manifest");
    }

    private static Release latestRelease(String source) throws IOException, JSONException {
        return releaseFrom(new JSONObject(fetch(source)), source);
    }

    private static String fetch(String source) throws IOException {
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
            return new String(body.toByteArray(), StandardCharsets.UTF_8);
        } finally {
            http.disconnect();
        }
    }

    static void beforeGame(Activity a, Runnable next) {
        Runnable check = () -> {
            if (!showAutomaticUpdate(a, next)) next.run();
        };
        if (!GearVersion.showAfterUpdate(a, check)) check.run();
    }

    private static void markShown(Activity a, Release release) {
        prefs(a).edit().putLong("shown_at", System.currentTimeMillis()).putString("shown_tag", release.tag).apply();
    }

    private static boolean showAutomaticUpdate(Activity a, Runnable next) {
        Release release = automaticRelease;
        if (release == null || manualCheck || showingUpdate(a) || a.isFinishing() || a.isDestroyed() || !updatesOn(a)
                || !release.source.equals(updateSource(a))) return false;
        long mine = GearVersion.installed(a);
        if (!isNewer(release.tag, mine)) return false;

        SharedPreferences p = prefs(a);
        long now = System.currentTimeMillis();
        long shown = p.getLong("shown_at", 0L);
        if (release.tag.equals(p.getString("shown_tag", "")) && shown <= now && now - shown < DAY) return false;

        markShown(a, release);
        notice(a, "MH4G Gear 有新版本",
                "v" + releaseCode(release.tag) + " 已发布，当前版本为 v" + mine + "。",
                new Look.Choice("下载 APK", true, () -> openDownload(a, release, next)),
                new Look.Choice("稍后", false, next));
        return true;
    }
}
