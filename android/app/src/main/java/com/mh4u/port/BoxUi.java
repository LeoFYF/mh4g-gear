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
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.*;

final class BoxUi implements Runnable {
    private static native boolean init(String data,byte[] index,boolean active);
    private static native int state();
    private static native void send(int id,int action);
    static boolean preference(Activity a){
        return a.getSharedPreferences("mh4g_mods",0).getBoolean("EquipmentTransmog",true);
    }
    static void settings(Activity a){
        boolean on=preference(a);
        new android.app.AlertDialog.Builder(a).setTitle("装备幻化（内置）")
            .setMessage((on?"关闭后恢复原外观，保留登记记录。":"开启后恢复已登记的外观。")+"蓝箱仍可更换装备。保存后请完全退出并重启游戏。")
            .setNegativeButton("取消",null).setPositiveButton(on?"关闭并保存":"开启并保存",(d,w)->{
                boolean ok=a.getSharedPreferences("mh4g_mods",0).edit().putBoolean("EquipmentTransmog",!on).commit();
                Toast.makeText(a,ok?"已保存，重启游戏生效":"保存失败",Toast.LENGTH_LONG).show();
                if(ok)Log.i("GearBox","saved transmog "+!on);
            }).show();
    }
    static void attach(Activity a){
        try{System.loadLibrary("wardrobe");}
        catch(LinkageError e){Log.w("GearBox","Module unavailable",e);return;}
        new Thread(()->{
            try{
                boolean active=preference(a);
                byte[] data=null;
                if(active){
                File game=new File(a.getFilesDir(),"game");
                String base=null;
                for(String line:Files.readAllLines(new File(game,"source.txt").toPath()))
                    if(line.startsWith("base="))base=line.substring(5);
                if(base==null)throw new IOException("Missing base");
                data=BoxIndex.build(new File(base),new File(game,"code.bin"));
                }
                if(!init(a.getFilesDir().getAbsolutePath(),data,active))throw new IOException("Index rejected");
                BoxUi ui=new BoxUi(a,data);
                ui.h.post(ui);
            }catch(Exception|LinkageError e){Log.w("GearBox","Unavailable",e);}
        },"LocalEquipment").start();
    }
    final Handler h=new Handler(Looper.getMainLooper());
    final Activity a;
    LinearLayout bar;
    int last=-1;
    BoxUi(Activity a,byte[] data){this.a=a;}
    void add(String t,int id,int action){
        Button b=new Button(a);b.setText(t);b.setTextSize(14);b.setTextColor(Look.GOLD);
        b.setBackground(Look.plate(a,Look.WINE,6));
        if(action==-1)b.setOnClickListener(v->settings(a));
        if(action>0)b.setOnClickListener(v->send(id,action));
        bar.addView(b,-2,Look.dp(a,40));
    }
    public void run(){
        if(a.isFinishing()||a.isDestroyed())return;
        int id=state();
        if(id!=last){
            last=id;
            if(bar==null){bar=new LinearLayout(a);a.addContentView(bar,new FrameLayout.LayoutParams(-2,-2,Gravity.TOP|Gravity.CENTER_HORIZONTAL));}
            bar.removeAllViews();
            if(id==20)add("装备幻化",id,2);
            if(id==20||id==21)add("幻化设置",id,-1);
            if(id==10){add("试穿",id,2);add("返回",id,3);}
            if(id==30){add("登记幻化套装",id,4);add("解除幻化套装",id,5);}
            if(id==40||id==41){add(id==40?"确认":"选是",id,1);add(id==41?"取消":"选否",id,2);}
        }
        h.postDelayed(this,80);
    }
}
