// AI水印：AI_GEN_WATERMARK::GNL#GPT6#cdo_mkt#20261203#WRITE#以 MH4G Gear 发布版本触发更新提醒
package com.mh4u.port;

import android.app.Activity;
import android.content.ActivityNotFoundException;
import android.content.Context;
import android.content.Intent;
import android.content.SharedPreferences;
import android.content.pm.PackageManager;
import android.net.Uri;
import android.util.Log;
import android.widget.Toast;

import org.json.JSONObject;

import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.net.HttpURLConnection;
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

    static synchronized void check(Context context) {
        Context app = context.getApplicationContext();
        if (manualCheck || !Notices.updatesOn(app)) return;
        SharedPreferences p = prefs(app);
        long now = System.currentTimeMillis();
        long last = p.getLong("checked_at", 0L);
        if (last <= now && now - last < DAY) return;
        p.edit().putLong("checked_at", now).apply();
        new Thread(() -> {
            try {
                String latest = latestTag();
                if (latest != null) p.edit().putString("latest", latest).apply();
            } catch (Exception e) {
                Log.i("MH4G", "Gear update check: " + e.getClass().getSimpleName());
            }
        }, "gear-update-check").start();
    }

    static synchronized void checkNow(Activity activity) {
        if (manualCheck) return;
        manualCheck = true;
        Toast.makeText(activity, "正在检测更新…", Toast.LENGTH_SHORT).show();
        Context app = activity.getApplicationContext();
        new Thread(() -> {
            String found = null;
            try {
                found = latestTag();
                if (found != null) prefs(app).edit().putString("latest", found)
                        .putLong("checked_at", System.currentTimeMillis()).apply();
            } catch (IOException | org.json.JSONException e) {
                Log.i("MH4G", "Manual update check: " + e.getClass().getSimpleName());
            } finally {
                synchronized (GearUpdates.class) {
                    manualCheck = false;
                }
            }
            String tag = found;
            activity.runOnUiThread(() -> {
                if (activity.isFinishing() || activity.isDestroyed()) return;
                long mine = installed(activity);
                if (tag == null || mine == 0) {
                    Look.notice(activity, "检测更新失败", "请检查网络后重试。",
                            new Look.Choice("关闭", true, null));
                } else if (!isNewer(tag, mine)) {
                    Look.notice(activity, "已是最新版本", "当前版本为 v" + mine + "。",
                            new Look.Choice("关闭", true, null));
                } else {
                    Look.notice(activity, "发现新版本", "v" + releaseCode(tag) + " 已发布，当前版本为 v" + mine + "。",
                            new Look.Choice("查看发布", true, () -> openRelease(activity, tag)),
                            new Look.Choice("关闭", false, null));
                }
            });
        }, "gear-manual-update").start();
    }

    static void checkFromGame() {
        Activity game = org.libsdl.app.SDLActivity.getContext();
        if (game != null) game.runOnUiThread(() -> checkNow(game));
    }

    private static void openRelease(Activity activity, String tag) {
        try {
            activity.startActivity(new Intent(Intent.ACTION_VIEW, Uri.parse(RELEASES + "/tag/" + tag)));
        } catch (ActivityNotFoundException e) {
            Toast.makeText(activity, "找不到可打开发布页的应用", Toast.LENGTH_SHORT).show();
        }
    }

    private static String latestTag() throws IOException, org.json.JSONException {
        HttpURLConnection http = (HttpURLConnection) new URL(API).openConnection();
        try {
            http.setInstanceFollowRedirects(false);
            http.setUseCaches(false);
            http.setConnectTimeout(8000);
            http.setReadTimeout(8000);
            http.setRequestProperty("Accept", "application/vnd.github+json");
            http.setRequestProperty("User-Agent", "MH4G-Gear");
            if (http.getResponseCode() != HttpURLConnection.HTTP_OK) return null;
            ByteArrayOutputStream body = new ByteArrayOutputStream();
            try (InputStream in = http.getInputStream()) {
                byte[] buffer = new byte[8192];
                for (int read; (read = in.read(buffer)) != -1; ) {
                    if (body.size() + read > MAX_RESPONSE) throw new IOException("Release response is too large");
                    body.write(buffer, 0, read);
                }
            }
            JSONObject release = new JSONObject(new String(body.toByteArray(), StandardCharsets.UTF_8));
            if (release.optBoolean("draft") || release.optBoolean("prerelease")) return null;
            String tag = release.optString("tag_name", "");
            return releaseCode(tag) > 0 ? tag : null;
        } finally {
            http.disconnect();
        }
    }

    static void beforeGame(Activity a, Runnable next) {
        SharedPreferences p = prefs(a);
        String tag = p.getString("latest", "");
        long mine = installed(a);
        long now = System.currentTimeMillis();
        long shown = p.getLong("shown_at", 0L);
        boolean alreadyShown = tag.equals(p.getString("shown_tag", "")) && shown <= now && now - shown < DAY;
        if (!Notices.updatesOn(a) || !isNewer(tag, mine) || alreadyShown) {
            next.run();
            return;
        }

        p.edit().putLong("shown_at", now).putString("shown_tag", tag).apply();
        Look.notice(a, "MH4G Gear 有新版本",
                "v" + releaseCode(tag) + " 已发布，当前版本为 v" + mine + "。",
                new Look.Choice("查看发布", true, () -> {
                    try {
                        a.startActivity(new Intent(Intent.ACTION_VIEW, Uri.parse(RELEASES + "/tag/" + tag)));
                        a.finish();
                    } catch (ActivityNotFoundException e) {
                        next.run();
                    }
                }),
                new Look.Choice("稍后", false, next));
    }
}
