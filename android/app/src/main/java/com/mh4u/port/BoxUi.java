package com.mh4u.port;

import android.app.Activity;
import android.graphics.Color;
import android.os.Handler;
import android.os.Looper;
import android.text.*;
import android.view.*;
import android.view.inputmethod.InputMethodManager;
import android.widget.*;
import android.util.Log;
import java.io.*;
import java.util.*;

final class BoxUi implements Runnable {
    private static native boolean init(String data,boolean active);
    private static native int state();
    private static native void send(int id,int action);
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
                BoxUi ui=new BoxUi(a,mod);
                ui.h.post(ui);
            }catch(Exception|LinkageError e){Log.w("GearBox","Unavailable",e);}
        },"LocalEquipment").start();
    }
    final Handler h=new Handler(Looper.getMainLooper());
    final Activity a;
    LinearLayout bar;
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
    final BoxMod mod;
    BoxUi(Activity a,BoxMod m){this.a=a;mod=m;}
    void add(String t,int id,int action){
        Button b=new Button(a);b.setText(t);b.setTextSize(14);b.setTextColor(Look.GOLD);
        b.setBackground(Look.plate(a,Look.WINE,6));
        if(action>0)b.setOnClickListener(v->send(id,action));
        bar.addView(b,-2,Look.dp(a,40));
    }
    public void run(){
        if(a.isFinishing()||a.isDestroyed())return;
        int id=state();
        if(id!=last){
            last=id;
            showHint(id==10);
            if(bar==null){bar=new LinearLayout(a);a.addContentView(bar,new FrameLayout.LayoutParams(-2,-2,Gravity.TOP|Gravity.CENTER_HORIZONTAL));}
            bar.removeAllViews();
            // Keep the native eighth row as the only wardrobe entry on the blue chest.
            boolean chest=id==20||id==21;
            bar.setVisibility(chest?View.GONE:View.VISIBLE);
            if(!chest){
                for(Map.Entry<String,String> item:mod.menu.entrySet()){
                    String[] op=item.getKey().split("/");
                    if(id==Integer.parseInt(op[0]))add(item.getValue(),id,Integer.parseInt(op[1]));
                }
            }
        }
        h.postDelayed(this,80);
    }
}
