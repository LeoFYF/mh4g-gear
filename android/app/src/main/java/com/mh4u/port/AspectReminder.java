package com.mh4u.port;

import android.app.Activity;
import android.app.Dialog;
import android.graphics.Color;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.os.FileObserver;
import android.os.Handler;
import android.os.HandlerThread;
import android.os.Looper;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.ViewGroup;
import android.view.Window;
import android.view.WindowManager;
import android.widget.LinearLayout;
import android.widget.TextView;
import android.widget.Toast;

import java.io.BufferedReader;
import java.io.File;
import java.io.FileReader;
import java.io.IOException;

/** Observe the saved game option, independently of the experimental touch layout. */
public final class AspectReminder {
    private static AspectReminder active;
    private final Activity game;
    private final Handler main = new Handler(Looper.getMainLooper());
    private final HandlerThread thread = new HandlerThread("AspectReminder");
    private final Handler worker;
    private final File ini;
    private FileObserver observer;
    private String previous;
    private long modified = -1, size = -1;
    private Dialog dialog;

    public static void start(Activity a) {
        stop();
        try { active = new AspectReminder(a); }
        catch (RuntimeException e) { android.util.Log.w("AspectReminder","Cannot watch options",e); }
    }
    public static void stop() {
        AspectReminder r = active;
        active = null;
        if (r == null) return;
        if (r.observer != null) r.observer.stopWatching();
        r.worker.removeCallbacksAndMessages(null);
        r.thread.quit();
        if (r.dialog != null) r.dialog.dismiss();
    }
    @SuppressWarnings("deprecation")
    private AspectReminder(Activity a) {
        game = a;
        ini = new File(AppHome.home(a),"user/mh4u.ini");
        thread.start();
        worker = new Handler(thread.getLooper());
        worker.post(this::poll);
        try {
            observer = new FileObserver(ini.getParent(), FileObserver.CLOSE_WRITE | FileObserver.MOVED_TO) {
                @Override public void onEvent(int event, String path) {
                    if ("mh4u.ini".equals(path)) worker.postDelayed(AspectReminder.this::read,130);
                }
            };
            observer.startWatching();
        } catch (RuntimeException ignored) { /* External storage may not report file events. */ }
    }
    private void poll() {
        if (ini.lastModified()!=modified || ini.length()!=size) read();
        worker.postDelayed(this::poll,1000);
    }
    private void read() {
        String value = null;
        long m = ini.lastModified(), n = ini.length();
        try (BufferedReader br = new BufferedReader(new FileReader(ini))) {
            for (String line; (line=br.readLine())!=null;) {
                int hash=line.indexOf('#');
                if (hash>=0) line=line.substring(0,hash);
                int at=line.indexOf('=');
                if (at<0 || !"widescreen".equalsIgnoreCase(line.substring(0,at).trim())) continue;
                String v=line.substring(at+1).trim();
                if ("match".equalsIgnoreCase(v)) value="适配手机屏幕";
                else if ("16:9".equals(v)) value=v;
                else if ("0".equals(v)||"off".equalsIgnoreCase(v)) value="关闭";
            }
        } catch (IOException | SecurityException ignored) { return; }
        if (m!=ini.lastModified() || n!=ini.length()) return;
        modified=m; size=n;
        if (value==null || value.equals(previous)) return;
        boolean changed=previous!=null;
        previous=value;
        final String saved=value;
        if (changed) main.post(() -> {
            if (active==this && !game.isFinishing() && !game.isDestroyed()) show(saved);
        });
    }
    private int dp(float n) {return Math.round(n*game.getResources().getDisplayMetrics().density);}
    private GradientDrawable box(int fill,int stroke) {
        GradientDrawable bg=new GradientDrawable();
        bg.setCornerRadius(dp(4)); bg.setColor(fill);
        if(stroke!=0) bg.setStroke(Math.max(1,dp(1)),stroke);
        return bg;
    }
    private TextView text(String msg,int color,float sp,boolean bold) {
        TextView v=new TextView(game);
        v.setText(msg);v.setTextColor(color);v.setTextSize(TypedValue.COMPLEX_UNIT_SP,sp);
        if(bold)v.setTypeface(Typeface.DEFAULT_BOLD);
        return v;
    }
    private TextView button(String msg,boolean action) {
        TextView v=text(msg,action?0xff301810:0xfffff1d5,14,true);
        v.setGravity(Gravity.CENTER);v.setFocusable(true);
        v.setMinWidth(dp(88));v.setMinHeight(dp(44));v.setPadding(dp(14),0,dp(14),0);
        v.setBackground(box(action?0xffebb854:0xff412624,action?0xffffe399:0xffc8a164));
        return v;
    }
    private void show(String saved) {
        if(dialog!=null)dialog.dismiss();
        Dialog d=new Dialog(game,android.R.style.Theme_Material_Dialog_NoActionBar);
        Window w=d.getWindow();
        if(w==null)return;
        LinearLayout body=new LinearLayout(game);
        body.setOrientation(LinearLayout.VERTICAL);body.setPadding(dp(1),dp(1),dp(1),dp(1));
        body.setBackground(box(0xff301917,0xffd7af61));
        TextView title=text("◆  重启后生效",0xffffe6a6,17,true);
        title.setBackgroundColor(0xff632318);title.setPadding(dp(16),dp(10),dp(16),dp(10));
        body.addView(title,-1,-2);
        TextView msg=text("画幅已保存为 "+saved+"，需要重启游戏才能生效。",0xfffff3d9,14,false);
        msg.setPadding(dp(16),dp(13),dp(16),dp(5));body.addView(msg,-1,-2);
        TextView detail=text("立即重启会中断当前游戏，未保存的进度将丢失。",0xffdfc4a7,13,false);
        detail.setPadding(dp(16),0,dp(16),dp(14));body.addView(detail,-1,-2);
        LinearLayout actions=new LinearLayout(game);actions.setGravity(Gravity.RIGHT);
        actions.setPadding(dp(12),0,dp(14),dp(12));
        TextView cancel=button("取消",false),restart=button("立即重启",true);
        cancel.setOnClickListener(v->d.dismiss());
        restart.setOnClickListener(v->{
            if(active!=this || !d.isShowing())return;
            d.dismiss();
            try { GameActivity.restartApp(); }
            catch(RuntimeException err){
                Toast.makeText(game,"请完全退出游戏后重新打开",Toast.LENGTH_LONG).show();
                return;
            }
            // Same restart contract as the native save-and-restart command.
            Runtime.getRuntime().exit(0);
        });
        actions.addView(cancel);
        LinearLayout.LayoutParams lp=new LinearLayout.LayoutParams(-2,-2);
        lp.leftMargin=dp(10);actions.addView(restart,lp);
        body.addView(actions,-1,-2);
        d.setContentView(body);d.setCanceledOnTouchOutside(false);
        w.setBackgroundDrawableResource(android.R.color.transparent);
        w.setDimAmount(.53f);
        w.getDecorView().setSystemUiVisibility(game.getWindow().getDecorView().getSystemUiVisibility());
        w.setLayout(Math.min(dp(406),game.getWindow().getDecorView().getWidth()-dp(22)),ViewGroup.LayoutParams.WRAP_CONTENT);
        try { d.show();dialog=d; }
        catch(WindowManager.BadTokenException ignored) { return; }
    }
}
