// AI水印：AI_GEN_WATERMARK::GNL#GPT6#cdo_mkt#20261203#FIX#更新提醒使用 MH4G Gear 自己的发布源
package com.mh4u.port;

import android.app.Activity;
import android.content.Context;
import android.content.SharedPreferences;
import android.content.pm.PackageInfo;
import android.content.pm.PackageManager;
import android.content.pm.Signature;
import android.util.Log;

import java.io.BufferedReader;
import java.io.File;
import java.io.FileReader;
import java.io.IOException;
import java.security.MessageDigest;
import java.util.Locale;

/**
 * Two notices before the game starts, the same in MH4U and MHGU for Android (only REPO, OFFICIAL and the settings
 * file differ):
 *  - Unofficial build: the APK's signing certificate is not khorne-hub's (its SHA-256 is in the README's Official
 *    downloads). Once per version; Continue goes on to the game: it never stops it.
 *  - Update: at most once a day, in the background, one GET of the latest MH4G Gear release (no
 *    other data is sent); a newer tag than this version is shown at the next start, at most once a day: View opens
 *    the release page, Later goes on. Settings -> Check for updates (mh4u-app.ini [Interface] Updates = off)
 *    turns it off. Offline, or any error: nothing is said.
 */
final class Notices {
    private static final String TAG = "MH4U";
    static final String REPO = "4u-native";
    private static final String ADAPTATION_PAGE = "https://github.com/LeoFYF/mh4g-gear";
    // the release key's certificate (android/mh4u.keystore), as the README's Official downloads lists it
    private static final String OFFICIAL = "8DE88D5C5CF89397845AD893B5AAB7E7966474ECFD66DB757838C32A137CC403";

    private Notices() {}

    private static SharedPreferences prefs(Context c) { return c.getSharedPreferences("notices", Context.MODE_PRIVATE); }

    static String version(Context c) {
        try {
            return c.getPackageManager().getPackageInfo(c.getPackageName(), 0).versionName;
        } catch (PackageManager.NameNotFoundException e) {
            return "";
        }
    }

    /** The APK is signed with khorne-hub's key (any of its signers, as Android lists them). */
    @SuppressWarnings("deprecation")
    static boolean official(Context c) {
        try {
            PackageInfo info = c.getPackageManager().getPackageInfo(c.getPackageName(), PackageManager.GET_SIGNING_CERTIFICATES);
            Signature[] signers = info.signingInfo == null ? null
                    : info.signingInfo.hasMultipleSigners() ? info.signingInfo.getApkContentsSigners()
                    : info.signingInfo.getSigningCertificateHistory();
            if (signers == null) return true;  // (nothing to compare: say nothing)
            MessageDigest sha = MessageDigest.getInstance("SHA-256");
            for (Signature s : signers) {
                StringBuilder hex = new StringBuilder();
                for (byte b : sha.digest(s.toByteArray())) hex.append(String.format(Locale.ROOT, "%02X", b));
                if (hex.toString().equals(OFFICIAL)) return true;
            }
            return false;
        } catch (Exception e) {
            Log.w(TAG, "notices: the signature: " + e);
            return true;
        }
    }

    /** Settings -> Check for updates: [Interface] Updates in mh4u-app.ini (off: off; anything else on). */
    static boolean updatesOn(Context c) {
        File ini = new File(AppHome.home(c), "mh4u-app.ini");
        String section = "";
        try (BufferedReader r = new BufferedReader(new FileReader(ini))) {
            for (String line; (line = r.readLine()) != null; ) {
                String t = line.trim();
                if (t.startsWith("[") && t.endsWith("]")) { section = t.substring(1, t.length() - 1).trim(); continue; }
                int eq = t.indexOf('=');
                if (eq <= 0 || !section.equalsIgnoreCase("Interface")) continue;
                if (!t.substring(0, eq).trim().equalsIgnoreCase("Updates")) continue;
                String v = t.substring(eq + 1).trim().toLowerCase(Locale.ROOT);
                return !(v.equals("off") || v.equals("never") || v.equals("0") || v.equals("false") || v.equals("no"));
            }
        } catch (IOException ignored) {
        }
        return true;
    }

    static void checkInBackground(Context context) {
        GearUpdates.check(context);
    }

    /**
     * Before the game starts: the notices that are due, one after the other, then `then` (on this thread). With none,
     * `then` runs at once.
     */
    static void beforeGame(Activity a, Runnable then) {
        boolean es = Look.es();
        String mine = version(a);
        SharedPreferences p = prefs(a);
        if (!GameImports.isSupportedMh4g(a) && !official(a) && !mine.equals(p.getString("unofficial_seen", null))) {
            p.edit().putString("unofficial_seen", mine).apply();
            Look.notice(a, es ? "ESTA NO ES LA VERSIÓN OFICIAL" : "THIS IS NOT THE OFFICIAL VERSION",
                    es ? "Esta copia no está firmada por khorne-hub, así que no es la versión oficial: alguien la cambió o la "
                         + "volvió a firmar. Las versiones oficiales están solo en github.com/khorne-hub/" + REPO + "."
                         + "\n\nAdaptación no oficial: " + ADAPTATION_PAGE
                       : "This copy isn't signed by khorne-hub, so it isn't the official version: someone changed it or signed "
                         + "it again. The official versions are only at github.com/khorne-hub/" + REPO + "."
                         + "\n\nUnofficial MH4G Gear adaptation: " + ADAPTATION_PAGE,
                    new Look.Choice(es ? "Continuar" : "Continue", true, () -> updateThen(a, then)));
            return;
        }
        updateThen(a, then);
    }

    private static void updateThen(Activity a, Runnable then) {
        GearUpdates.beforeGame(a, then);
    }
}
