package com.mh4u.port;

import android.app.Activity;
import android.os.Handler;
import android.os.Looper;
import android.view.*;
import android.widget.*;
import android.util.Log;
import java.io.*;

final class BoxUi implements Runnable {
    private static native boolean init(String data,boolean active);
    private static native int state();
    static void attach(Activity a){
        try{System.loadLibrary("wardrobe");}
        catch(LinkageError e){Log.w("GearBox","Module unavailable",e);return;}
        GearGX.launch(a);
        new Thread(()->{
            try{
                BoxMod mod=null;
                try(java.io.InputStream menu=a.getAssets().open("wardrobe.menu")){
                    mod=BoxMod.load(AppHome.home(a),menu);
                }
                catch(IOException|SecurityException bad){
                    Log.w("GearBox","Invalid external menu, using built-in actions",bad);
                    try(java.io.InputStream menu=a.getAssets().open("wardrobe.menu")){
                        mod=new BoxMod(menu);
                    }
                }
                boolean active=mod!=null;
                if(!init(a.getFilesDir().getAbsolutePath(),active))throw new IOException("Index rejected");
                if(mod==null)return;
                BoxUi ui=new BoxUi(a);
                ui.h.post(ui);
            }catch(Exception|LinkageError e){Log.w("GearBox","Unavailable",e);}
        },"LocalEquipment").start();
    }
    final Handler h=new Handler(Looper.getMainLooper());
    final Activity a;
    TextView hint;
    void showHint(boolean visible){
        if(visible&&hint==null){
            hint=new TextView(a);
            hint.setText("绿色 T 当前外观　黄色 E 实际装备\n试穿后到第六项「装备的自定义套装」选择「登记幻化套装」");
            hint.setTextColor(0xffffde82);
            hint.setGravity(Gravity.CENTER);
            hint.setBackgroundColor(0xdf160e09);
            hint.setPadding(Look.dp(a,6),Look.dp(a,3),Look.dp(a,6),Look.dp(a,3));
            hint.setMaxLines(2);
            hint.setClickable(false);
            hint.setLongClickable(false);
            hint.setFocusable(false);
            hint.setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_YES);
            int max=Look.dp(a,15);
            hint.setAutoSizeTextTypeUniformWithConfiguration(Math.max(1,max/3),max,1,android.util.TypedValue.COMPLEX_UNIT_PX);
            View decor=a.getWindow().getDecorView();
            FrameLayout.LayoutParams p=new FrameLayout.LayoutParams((int)(decor.getWidth()*.49f),Look.dp(a,48),Gravity.BOTTOM|Gravity.LEFT);
            p.leftMargin=Look.dp(a,4);
            p.bottomMargin=Look.dp(a,3);
            a.addContentView(hint,p);
        }
        if(hint!=null)hint.setVisibility(visible?View.VISIBLE:View.GONE);
    }
    int last=-1;
    BoxUi(Activity a){this.a=a;}
    // The menu manifest still validates compatibility. Only the passive T/E
    // legend belongs to Android. Native game input owns all chest actions.
    public void run(){
        if(a.isFinishing()||a.isDestroyed())return;
        int id=state();
        if(id!=last){
            last=id;
            showHint(id==10);
        }
        h.postDelayed(this,80);
    }
}
