package com.mh4u.port;

import android.content.Context;
import android.content.SharedPreferences;
import android.os.SystemClock;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.MotionEvent;

import org.libsdl.app.SDLActivity;
import org.libsdl.app.SDLControllerManager;

import java.io.BufferedReader;
import java.io.File;
import java.io.FileReader;
import java.io.IOException;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collections;
import java.util.HashMap;
import java.util.Map;

import static android.view.KeyEvent.*;
import static android.view.MotionEvent.AXIS_BRAKE;
import static android.view.MotionEvent.AXIS_GAS;
import static android.view.MotionEvent.AXIS_HAT_X;
import static android.view.MotionEvent.AXIS_HAT_Y;
import static android.view.MotionEvent.AXIS_LTRIGGER;
import static android.view.MotionEvent.AXIS_RTRIGGER;
import static android.view.MotionEvent.AXIS_RX;
import static android.view.MotionEvent.AXIS_RY;
import static android.view.MotionEvent.AXIS_RZ;
import static android.view.MotionEvent.AXIS_X;
import static android.view.MotionEvent.AXIS_Y;
import static android.view.MotionEvent.AXIS_Z;

/** GameActivity and the configuration dialog call this on the main thread.
 * A map stores the Android source index of each game destination, then two percentages.
 * The original native controller settings remain the sole authority when disabled. */
public final class PadBridge {
    private PadBridge() {}
    private static final String DEFAULT = "默认方案", PRESET = "profile/";
    private static final int[] CODES = {
        KEYCODE_BUTTON_A, KEYCODE_BUTTON_B, KEYCODE_BUTTON_X, KEYCODE_BUTTON_Y,
        KEYCODE_BUTTON_L1, KEYCODE_BUTTON_R1, KEYCODE_BUTTON_L2, KEYCODE_BUTTON_R2,
        KEYCODE_BUTTON_SELECT, KEYCODE_BUTTON_START, KEYCODE_BUTTON_THUMBL, KEYCODE_BUTTON_THUMBR,
        KEYCODE_DPAD_UP, KEYCODE_DPAD_DOWN, KEYCODE_DPAD_LEFT, KEYCODE_DPAD_RIGHT
    };
    private static final int[] DEFAULTS = {0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,10,10};
    private static final Map<Integer, Pad> pads = new HashMap<>();
    private static int[] map;
    private static String descriptor;
    private static boolean initialized;
    private static final Host host = new Host();

    private static SharedPreferences store(Context c) {
        return c.getSharedPreferences("mh4g_pad_v1", Context.MODE_PRIVATE);
    }
    static boolean valid(int[] m) {
        if (m == null || m.length != 18 || m[16] < 0 || m[16] > 50 || m[17] < 0 || m[17] > 50) return false;
        int mask = 0;
        for (int i = 0; i < 16; i++) {
            if (m[i] < 0 || m[i] > 15) return false;
            mask |= 1 << m[i];
        }
        return mask == 65535;
    }
    static String encode(int[] m) {
        StringBuilder b = new StringBuilder(18);
        for (int v : m) b.append((char)('A' + v));
        return b.toString();
    }
    static int[] decode(Object value) {
        if (!(value instanceof String) || ((String)value).length() != 18) return null;
        int[] m = new int[18];
        for (int i = 0; i < m.length; i++) m[i] = ((String)value).charAt(i) - 'A';
        return valid(m) ? m : null;
    }
    private static void init(Context c) {
        if (initialized) return;
        Map<String, ?> p = store(c).getAll();
        descriptor = p.get("device") instanceof String ? (String)p.get("device") : "";
        map = Boolean.TRUE.equals(p.get("enabled")) ? decode(p.get("map")) : null;
        initialized = true;
    }
    public static boolean enabled(Context c) { init(c); return map != null; }
    public static String selected(Context c) { init(c); return descriptor; }
    public static String active(Context c) {
        Object s = store(c).getAll().get("active");
        return s instanceof String ? (String)s : DEFAULT;
    }
    public static int[] read(Context c) {
        int[] m = decode(store(c).getAll().get("map"));
        if (m != null) return m;
        host.refresh(c, true);
        m = DEFAULTS.clone();
        m[16] = m[17] = host.dead;
        return m;
    }
    public static String[] names(Context c) {
        ArrayList<String> names = new ArrayList<>();
        for (Map.Entry<String, ?> entry : store(c).getAll().entrySet()) {
            String k = entry.getKey();
            if (k.startsWith(PRESET) && decode(entry.getValue()) != null)
                names.add(k.substring(PRESET.length()));
        }
        Collections.sort(names);
        names.add(0, DEFAULT);
        return names.toArray(new String[0]);
    }

    // A saved preset and its activation must survive as one transaction. Roll back the
    // in-memory SharedPreferences mirror as well when Android fails the synchronous write.
    private static boolean commit(Context c, SharedPreferences.Editor change) {
        SharedPreferences prefs = store(c);
        Map<String, ?> before = prefs.getAll();
        if (!change.commit()) {
            SharedPreferences.Editor restore = prefs.edit().clear();
            for (Map.Entry<String, ?> old : before.entrySet()) {
                Object v = old.getValue();
                if (v instanceof String) restore.putString(old.getKey(), (String)v);
                if (v instanceof Boolean) restore.putBoolean(old.getKey(), (Boolean)v);
            }
            restore.commit();
            return false;
        }
        release();
        initialized = false;
        init(c);
        return true;
    }
    public static boolean select(Context c, String device) {
        return device != null && commit(c, store(c).edit().putString("device", device));
    }
    public static boolean disable(Context c) {
        return commit(c, store(c).edit().putBoolean("enabled", false));
    }
    private static boolean install(Context c, String name, int[] m, boolean save) {
        if (!valid(m)) return false;
        String s = encode(m);
        SharedPreferences.Editor change = store(c).edit().putBoolean("enabled", true)
                .putString("map", s).putString("active", name);
        if (save) change.putString(PRESET + name, s);
        return commit(c, change);
    }
    public static boolean apply(Context c, int[] m) {
        return install(c, active(c), m, false);
    }
    public static boolean save(Context c, String name, int[] m) {
        if (name == null) return false;
        for (int i = 0; i < name.length(); i++) if (Character.isISOControl(name.charAt(i))) return false;
        name = name.trim();
        if (name.isEmpty() || name.length() > 16 || DEFAULT.equals(name)) return false;
        for (int i = 0; i < name.length(); i++) {
            int ch = name.codePointAt(i);
            if ((ch >= 0xd800 && ch <= 0xdfff) || ch == 0xfffe || ch == 0xffff) return false;
            if (ch > 65535) i++;
        }
        return install(c, name, m, true);
    }
    public static int[] preset(Context c, String name) {
        if (DEFAULT.equals(name)) return DEFAULTS.clone();
        return name == null ? null : decode(store(c).getAll().get(PRESET + name));
    }
    public static boolean load(Context c, String name) {
        return install(c, name, preset(c,name), false);
    }
    public static boolean reset(Context c) { return install(c, DEFAULT, DEFAULTS, false); }

    // Mirrors app_native/app_settings.cpp (last value, case insensitive) and controls.cpp.
    static final class Host {
        boolean label;
        int dead = 10;
        long nextCheck, modified = -1;
        File file;
        void refresh(Context c, boolean force) {
            long now = SystemClock.uptimeMillis();
            if (!force && now < nextCheck) return;
            nextCheck = now + 1000;
            if (file == null) file = new File(AppHome.home(c), "mh4u-app.ini");
            long time = file.lastModified();
            if (!force && modified == time) return;
            if (!file.exists()) { dead = 10; label = false; modified = 0; return; }
            try (BufferedReader in = new BufferedReader(new FileReader(file))) {
                parse(in);
                modified = time;
            } catch (IOException ignored) { modified = -1; }
        }
        void parse(BufferedReader in) throws IOException {
            boolean controls = false, byLabel = false;
            int zone = 10;
            for (String line; (line = in.readLine()) != null;) {
                line = line.trim();
                if (line.startsWith("[") && line.endsWith("]")) {
                    controls = "Controls".equalsIgnoreCase(line.substring(1, line.length()-1).trim());
                    continue;
                }
                int eq = line.indexOf('=');
                if (!controls || eq < 1) continue;
                String key = line.substring(0, eq).trim(), value = line.substring(eq+1).trim();
                if ("FaceButtons".equalsIgnoreCase(key)) byLabel = "label".equalsIgnoreCase(value);
                if ("Deadzone".equalsIgnoreCase(key)) {
                    int end = value.startsWith("+") || value.startsWith("-") ? 1 : 0;
                    while (end < value.length() && Character.isDigit(value.charAt(end))) end++;
                    try { zone = Math.max(0, Math.min(30, Integer.parseInt(value.substring(0,end)))); }
                    catch (NumberFormatException ignored) { zone = 10; }
                }
            }
            label = byLabel;
            dead = zone;
        }
    }

    private static boolean gamepad(InputDevice d) {
        if (d == null || d.getId() < 0) return false;
        int src = d.getSources();
        return (src & InputDevice.SOURCE_CLASS_JOYSTICK) != 0 ||
               (src & InputDevice.SOURCE_GAMEPAD) == InputDevice.SOURCE_GAMEPAD ||
               ((src & InputDevice.SOURCE_DPAD) != InputDevice.SOURCE_DPAD &&
                SDLControllerManager.isDeviceSDLJoystick(d.getId()));
    }
    private static int index(KeyEvent e) {
        if ((e.getFlags() & FLAG_FALLBACK) != 0 || !gamepad(e.getDevice())) return -1;
        int code = e.getKeyCode();
        for (int i = 0; i < CODES.length; i++) if (CODES[i] == code) return i;
        return -1;
    }
    public static int key(KeyEvent e) {
        return e.getAction() == ACTION_DOWN && e.getRepeatCount() == 0 ? index(e) : -1;
    }
    private static boolean move(MotionEvent e) {
        return e.isFromSource(InputDevice.SOURCE_CLASS_JOYSTICK) &&
               e.getActionMasked() == MotionEvent.ACTION_MOVE && e.getDevice() != null;
    }
    public static int motion(MotionEvent e) {
        if (!move(e)) return -1;
        Axes a = new Axes(e.getDevice());
        for (int i = 6; i <= 7; i++) if (a.trigger(e,i) >= .55f) return i;
        for (int i = 12; i <= 15; i++) if (hat(e,i)) return i;
        return -1;
    }
    public static float[] sticks(MotionEvent e) {
        float[] xy = new float[4];
        if (move(e)) new Axes(e.getDevice()).sticks(e,xy);
        return xy;
    }
    private static boolean hat(MotionEvent e, int i) {
        float v = e.getAxisValue(i < 14 ? AXIS_HAT_Y : AXIS_HAT_X);
        return (i & 1) == 0 ? v < -.5f : v > .5f;
    }

    // Match SDLJoystickHandler.RangeComparator: when both pairs exist RX/RY
    // precedes Z/RZ. Some controllers expose both trigger and brake/gas aliases.
    private static final class Axes {
        final InputDevice.MotionRange[] xy = new InputDevice.MotionRange[4];
        final InputDevice.MotionRange[][] triggers = new InputDevice.MotionRange[2][3];
        final boolean hasHat;
        private static InputDevice.MotionRange range(InputDevice d, int id) {
            InputDevice.MotionRange r = d.getMotionRange(id);
            return r != null && r.getRange() > 0 && (r.getSource() & InputDevice.SOURCE_CLASS_JOYSTICK) != 0 ? r : null;
        }
        Axes(InputDevice d) {
            xy[0] = range(d,AXIS_X); xy[1] = range(d,AXIS_Y);
            xy[2] = range(d,AXIS_RX); xy[3] = range(d,AXIS_RY);
            if (xy[2] == null || xy[3] == null) {
                xy[2] = range(d,AXIS_Z); xy[3] = range(d,AXIS_RZ);
            } else {
                triggers[0][2] = range(d,AXIS_Z); triggers[1][2] = range(d,AXIS_RZ);
            }
            triggers[0][0] = range(d,AXIS_LTRIGGER); triggers[1][0] = range(d,AXIS_RTRIGGER);
            triggers[0][1] = range(d,AXIS_BRAKE); triggers[1][1] = range(d,AXIS_GAS);
            hasHat = range(d,AXIS_HAT_X) != null && range(d,AXIS_HAT_Y) != null;
        }
        void sticks(MotionEvent e, float[] out) {
            for (int i = 0; i < 4; i++) {
                InputDevice.MotionRange r = xy[i];
                out[i] = r == null ? 0 : 2 * (e.getAxisValue(r.getAxis()) - r.getMin()) / r.getRange() - 1;
            }
        }
        boolean analog(int i) {
            if (i >= 12) return hasHat;
            if (i != 6 && i != 7) return false;
            for (InputDevice.MotionRange r : triggers[i-6]) if (r != null) return true;
            return false;
        }
        float trigger(MotionEvent e, int i) {
            float amount = 0;
            for (InputDevice.MotionRange r : triggers[i-6])
                if (r != null) amount = Math.max(amount, (e.getAxisValue(r.getAxis()) - r.getMin()) / r.getRange());
            return Math.min(1, amount);
        }
    }
    // A radial dead zone, compensating the legacy host's second radial transform.
    static float gain(float x, float y, int wanted, int legacy) {
        double radius = Math.hypot(x, y);
        if (radius <= wanted * .01 || !Double.isFinite(radius)) return 0;
        double finalRadius = Math.min(1, (radius * 100 - wanted) / (100 - wanted));
        return (float)((legacy + (100 - legacy) * finalRadius) / (100 * radius));
    }

    private static final class Pad {
        final int id;
        final String device;
        final Axes axes;
        final boolean[] held = new boolean[16];
        final float[] analog = new float[16], stick = new float[4];
        final MotionEvent.PointerCoords[] coords = {new MotionEvent.PointerCoords()};
        final MotionEvent.PointerProperties[] props = {new MotionEvent.PointerProperties()};
        int sent;
        Pad(InputDevice d) {
            id = d.getId(); device = d.getDescriptor(); axes = new Axes(d);
            props[0].id = 0;
        }
        float value(int dest) { int src = map[dest]; return held[src] ? 1f : analog[src]; }

        void update(MotionEvent e) {
            axes.sticks(e,stick);
            analog[6] = axes.trigger(e,6); analog[7] = axes.trigger(e,7);
            for (int i = 12; i <= 15; i++) analog[i] = hat(e,i) ? 1f : 0f;
            e.getPointerCoords(0, coords[0]);
            e.getPointerProperties(0, props[0]);
        }
        void neutral() {
            Arrays.fill(held,false); Arrays.fill(analog,0); Arrays.fill(stick,0);
            coords[0].clear();
            emit(true);
        }
        // Key + axis reports of the same physical trigger are merged before mapping.
        // Diff by delivered key so a layout switch while held releases the original key.
        void emit(boolean moved) {
            int buttons = 0;
            for (int dest = 0; dest < 16; dest++) {
                if (axes.analog(dest)) continue;
                int out = dest < 4 && !host.label ? dest ^ 1 : dest;
                if (value(dest) >= ((sent & (1 << out)) == 0 ? .55f : .40f)) buttons |= 1 << out;
            }
            long now = SystemClock.uptimeMillis();
            send(sent & ~buttons, ACTION_UP, now);
            send(buttons & ~sent, ACTION_DOWN, now);
            sent = buttons;
            if (!moved) return;
            MotionEvent.PointerCoords p = coords[0];
            for (int i = 0; i < 2; i++) {
                int dest = i * 2;
                if (axes.xy[dest] == null || axes.xy[dest+1] == null) continue;
                int src = map[10] == 11 && map[11] == 10 && axes.xy[2] != null && axes.xy[3] != null ? 2-dest : dest;
                float x = stick[src], y = stick[src+1];
                float k = gain(x, y, map[16+i], host.dead);
                setAxis(p,axes.xy[dest],(1+x*k)*.5f);
                setAxis(p,axes.xy[dest+1],(1+y*k)*.5f);
            }
            for (int i = 6; i <= 7; i++)
                for (InputDevice.MotionRange r : axes.triggers[i-6]) if (r != null) setAxis(p,r,value(i));
            if (axes.hasHat) {
                p.setAxisValue(AXIS_HAT_X, Math.round(value(15))-Math.round(value(14)));
                p.setAxisValue(AXIS_HAT_Y, Math.round(value(13))-Math.round(value(12)));
            }
            MotionEvent event = MotionEvent.obtain(now,now,MotionEvent.ACTION_MOVE,1,props,coords,0,0,
                    1f,1f,id,0,InputDevice.SOURCE_JOYSTICK,0);
            try { SDLControllerManager.handleJoystickMotionEvent(event); }
            finally { event.recycle(); }
        }
        void setAxis(MotionEvent.PointerCoords p, InputDevice.MotionRange r, float normalized) {
            p.setAxisValue(r.getAxis(),r.getMin() + normalized * r.getRange());
        }
        void send(int changed, int action, long now) {
            for (int i = 0; changed != 0; i++, changed >>>= 1) {
                if ((changed & 1) == 0) continue;
                KeyEvent e = new KeyEvent(now,now,action,CODES[i],0,0,id,0,0,InputDevice.SOURCE_GAMEPAD);
                SDLActivity.handleKeyEvent(null,CODES[i],e,null);
            }
        }
    }
    private static Pad device(Context c, InputDevice d) {
        if (d == null || !enabled(c) || (!descriptor.isEmpty() && !descriptor.equals(d.getDescriptor()))) return null;
        host.refresh(c,false);
        Pad p = pads.get(d.getId());
        if (p == null || !p.device.equals(d.getDescriptor())) {
            p = new Pad(d);
            pads.put(d.getId(),p);
        }
        return p;
    }
    public static void release() {
        for (Pad p : pads.values()) {
            InputDevice d = InputDevice.getDevice(p.id);
            if (!SDLActivity.mBrokenLibraries && d != null && p.device.equals(d.getDescriptor())) p.neutral();
        }
        pads.clear();
        host.nextCheck = 0;
    }
    public static boolean dispatch(Context c, KeyEvent e) {
        if (SDLActivity.mBrokenLibraries || !enabled(c) || (e.getAction() != ACTION_DOWN && e.getAction() != ACTION_UP)) return false;
        int src = index(e);
        if (src < 0) return false;
        Pad p = device(c,e.getDevice());
        if (p == null) return false;
        p.held[src] = e.getAction() == ACTION_DOWN;
        boolean moved = false;
        for (int i = 0; i < 16; i++) if (map[i] == src) { moved = p.axes.analog(i); break; }
        p.emit(moved);
        return true;
    }
    public static boolean dispatch(Context c, MotionEvent e) {
        if (SDLActivity.mBrokenLibraries || !move(e)) return false;
        Pad p = device(c,e.getDevice());
        if (p == null) return false;
        p.update(e);
        p.emit(true);
        return true;
    }
}
