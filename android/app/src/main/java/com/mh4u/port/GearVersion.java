package com.mh4u.port;

import android.app.Activity;
import android.app.Dialog;
import android.view.KeyEvent;
import android.content.Context;
import android.content.SharedPreferences;
import android.content.pm.PackageInfo;
import android.content.pm.PackageManager;
import android.util.Log;

import org.json.JSONException;
import org.json.JSONObject;

import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.nio.charset.StandardCharsets;
import java.util.Collections;
import java.util.Iterator;
import java.util.NavigableMap;
import java.util.TreeMap;

final class GearVersion {
    private static final String NOTES = "gear-release-notes.json";
    private static final String ACKNOWLEDGED = "acknowledged_version";
    private static NavigableMap<Long, String> history;

    private GearVersion() {}

    private static PackageInfo packageInfo(Context context) {
        try {
            return context.getPackageManager().getPackageInfo(context.getPackageName(), 0);
        } catch (PackageManager.NameNotFoundException e) {
            return null;
        }
    }

    static long installed(Context context) {
        PackageInfo info = packageInfo(context);
        return info == null ? 0 : info.getLongVersionCode();
    }

    private static NavigableMap<Long, String> notes(Context context) {
        if (history != null) return history;
        NavigableMap<Long, String> versions = new TreeMap<>(Collections.reverseOrder());
        try (InputStream in = context.getAssets().open(NOTES)) {
            ByteArrayOutputStream data = new ByteArrayOutputStream();
            byte[] buffer = new byte[4096];
            for (int read; (read = in.read(buffer)) != -1;) data.write(buffer, 0, read);
            JSONObject json = new JSONObject(new String(data.toByteArray(), StandardCharsets.UTF_8));
            for (Iterator<String> it = json.keys(); it.hasNext();) {
                String key = it.next();
                versions.put(Long.parseLong(key), json.getString(key));
            }
        } catch (IOException | JSONException | NumberFormatException e) {
            Log.w("MH4G", "Cannot read bundled release notes", e);
        }
        history = versions;
        return history;
    }

    static boolean showAfterUpdate(Activity activity, Runnable next) {
        PackageInfo info = packageInfo(activity);
        if (info == null || activity.isFinishing() || activity.isDestroyed()) return false;
        long version = info.getLongVersionCode();
        SharedPreferences prefs = activity.getSharedPreferences("mh4g_release_notes", Context.MODE_PRIVATE);
        long seen = prefs.getLong(ACKNOWLEDGED, 0);
        if (version <= seen) return false;
        // Existing installs from before this feature have no acknowledged version yet.
        if (seen == 0 && info.firstInstallTime == info.lastUpdateTime) {
            prefs.edit().putLong(ACKNOWLEDGED, version).apply();
            return false;
        }
        String body = notes(activity).get(version);
        Dialog notice = Look.notice(activity, "MH4G Gear v" + version + " 更新内容", body == null ? "此版本暂无更新说明。" : body,
                new Look.Choice("我知道了", true, () -> {
                    prefs.edit().putLong(ACKNOWLEDGED, version).apply();
                    next.run();
                }));
        // Look.notice normally treats Back/B/Escape as its last choice.
        // The update acknowledgement must come from the button itself.
        notice.setCancelable(false);
        notice.setCanceledOnTouchOutside(false);
        notice.setOnKeyListener((dialog, key, event) ->
                key == KeyEvent.KEYCODE_BACK || key == KeyEvent.KEYCODE_BUTTON_B ||
                key == KeyEvent.KEYCODE_ESCAPE);
        return true;
    }

    static void showFromGame(boolean showHistory) {
        Activity game = org.libsdl.app.SDLActivity.getContext();
        if (game == null) return;
        game.runOnUiThread(() -> {
            if (game.isFinishing() || game.isDestroyed()) return;
            if (showHistory) {
                StringBuilder contents = new StringBuilder();
                notes(game).forEach((version, changes) -> {
                    if (contents.length() != 0) contents.append("\n\n");
                    contents.append('v').append(version).append('\n').append(changes);
                });
                Look.notice(game, "版本更新记录", contents.length() == 0 ? "暂无更新记录。" : contents,
                        new Look.Choice("关闭", true, null));
            } else {
                long version = installed(game);
                Look.notice(game, "当前版本", version > 0 ? "MH4G Gear v" + version : "无法读取版本号。",
                        new Look.Choice("关闭", true, null));
            }
        });
    }
}
