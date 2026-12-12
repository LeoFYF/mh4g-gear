package com.mh4u.port;

import android.app.Activity;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.os.BatteryManager;
import android.os.Build;
import android.os.Handler;
import android.os.HandlerThread;
import android.os.PowerManager;
import android.os.Process;
import android.util.Log;
import android.view.Display;

import java.util.Locale;

/** Device-level battery readings alongside the game's existing per-minute performance log. */
final class GearPowerLog implements Runnable {
    private static final long FIRST_SAMPLE_MS = 5_000;
    private static final long SAMPLE_INTERVAL_MS = 30_000;
    private static final String UNAVAILABLE = "n/a";

    // Only the Activity lifecycle on the UI thread changes the active sampler.
    private static GearPowerLog active;
    private final Activity game;
    private final Context app;
    private final Display display;
    private final BatteryManager battery;
    private final PowerManager power;
    private final IntentFilter batteryFilter = new IntentFilter(Intent.ACTION_BATTERY_CHANGED);
    private final HandlerThread worker = new HandlerThread("gear-power-log", Process.THREAD_PRIORITY_BACKGROUND);
    private final Handler handler;
    private volatile boolean running = true;

    private GearPowerLog(Activity game) {
        this.game = game;
        app = game.getApplicationContext();
        display = Build.VERSION.SDK_INT >= 30 ? game.getDisplay() : game.getWindowManager().getDefaultDisplay();
        battery = app.getSystemService(BatteryManager.class);
        power = app.getSystemService(PowerManager.class);
        worker.start();
        handler = new Handler(worker.getLooper());
        handler.postDelayed(this, FIRST_SAMPLE_MS);
    }

    static void start(Activity game) {
        if (game.isFinishing() || game.isDestroyed() || (active != null && active.game == game)) return;
        if (active != null) stop(active.game);
        try {
            active = new GearPowerLog(game);
        } catch (RuntimeException e) {
            Log.w("MH4G", "Could not start the power log", e);
        }
    }

    static void stop(Activity game) {
        if (active == null || active.game != game) return;
        active.running = false;
        active.handler.removeCallbacks(active);
        active.worker.quitSafely();
        active = null;
    }

    @Override public void run() {
        if (!running) return;
        try {
            String line = sample();
            if (running) Diag.event(line);
        } catch (RuntimeException e) {
            if (running) Log.w("MH4G", "Could not read the device power sample", e);
        }
        if (running) handler.postDelayed(this, SAMPLE_INTERVAL_MS);
    }

    private String sample() {
        Intent state = app.registerReceiver(null, batteryFilter);
        int plugged = state == null ? -1 : state.getIntExtra(BatteryManager.EXTRA_PLUGGED, -1);
        int millivolts = state == null ? -1 : state.getIntExtra(BatteryManager.EXTRA_VOLTAGE, -1);
        int temp = state == null ? Integer.MIN_VALUE : state.getIntExtra(BatteryManager.EXTRA_TEMPERATURE, Integer.MIN_VALUE);
        long current = property(BatteryManager.BATTERY_PROPERTY_CURRENT_NOW);
        long average = property(BatteryManager.BATTERY_PROPERTY_CURRENT_AVERAGE);
        long charge = property(BatteryManager.BATTERY_PROPERTY_CHARGE_COUNTER);
        float hz = display == null ? 0 : display.getRefreshRate();
        Display.Mode mode = display == null ? null : display.getMode();
        String supply = plugged < 0 ? UNAVAILABLE : plugged == 0 ? "battery" : "plugged";
        String thermal = Build.VERSION.SDK_INT >= 29 && power != null
                ? Integer.toString(power.getCurrentThermalStatus()) : UNAVAILABLE;
        // Current is in microamps and voltage is in millivolts. This estimates whole-device discharge.
        String discharge = plugged == 0 && current < 0 && current != Long.MIN_VALUE && millivolts > 0
                ? units(-current * (double) millivolts / 1_000_000_000, "W") : UNAVAILABLE;
        return "[power] supply=" + supply
                + ", display=" + (hz > 0 ? units(hz, "Hz") : UNAVAILABLE)
                + ", display_mode=" + (mode != null ? units(mode.getRefreshRate(), "Hz") : UNAVAILABLE)
                + ", thermal_status=" + thermal
                + ", battery_temp=" + (temp != Integer.MIN_VALUE ? units(temp / 10.0, "C") : UNAVAILABLE)
                + ", voltage=" + (millivolts > 0 ? millivolts + " mV" : UNAVAILABLE)
                + ", current=" + currentText(current)
                + ", average_current=" + currentText(average)
                + ", remaining_charge=" + (charge >= 0 ? units(charge / 1000.0, "mAh") : UNAVAILABLE)
                + ", estimated_discharge=" + discharge;
    }

    private long property(int id) {
        if (battery == null) return Long.MIN_VALUE;
        try {
            return battery.getLongProperty(id);
        } catch (RuntimeException ignored) {
            return Long.MIN_VALUE;
        }
    }

    private static String currentText(long microamps) {
        return microamps != Long.MIN_VALUE ? units(microamps / 1000.0, "mA") : UNAVAILABLE;
    }

    private static String units(double value, String suffix) {
        return String.format(Locale.ROOT, "%.1f %s", value, suffix);
    }
}
