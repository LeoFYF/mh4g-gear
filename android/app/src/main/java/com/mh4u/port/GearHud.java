package com.mh4u.port;

import android.app.Activity;
import android.content.Context;
import android.content.SharedPreferences;
import android.system.ErrnoException;
import android.system.Os;
import android.util.Log;

final class GearHud {
    private static final String HIDE_SETTINGS = "hide_settings_button";

    private GearHud() {}

    private static SharedPreferences prefs(Context c) {
        return c.getSharedPreferences("mh4g_hud", Context.MODE_PRIVATE);
    }

    static void configure(Context c) {
        try {
            Os.setenv("MH4G_HIDE_SETTINGS", prefs(c).getBoolean(HIDE_SETTINGS, false) ? "1" : "0", true);
        } catch (ErrnoException e) {
            Log.w("MH4G", "Could not apply the settings button preference", e);
        }
    }

    static void settingsButtonFromGame() {
        Activity game = org.libsdl.app.SDLActivity.getContext();
        if (game != null) game.runOnUiThread(() -> {
            if (game.isFinishing() || game.isDestroyed()) return;
            boolean hidden = prefs(game).getBoolean(HIDE_SETTINGS, false);
            Look.notice(game, "游戏内设置键",
                    hidden ? "设置键已隐藏。"
                            : "隐藏后，可用 Android 返回键或手柄的 START + SELECT 打开设置。",
                    new Look.Choice(hidden ? "显示设置键" : "隐藏设置键", true, () -> {
                        prefs(game).edit().putBoolean(HIDE_SETTINGS, !hidden).apply();
                        configure(game);
                    }),
                    new Look.Choice("取消", false, null));
        });
    }
}
