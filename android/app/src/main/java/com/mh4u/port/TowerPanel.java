package com.mh4u.port;

import android.app.*;
import android.content.*;
import android.graphics.*;
import android.graphics.drawable.*;
import android.text.TextUtils;
import android.util.TypedValue;
import android.view.*;
import android.widget.*;

final class TowerPanel {
    static final int GOLD=0xffffd375, INK=0xffffeed7, MUTED=0xffdbc8ac, EDGE=0xff936d39, DARK=0xff231613;
    static final int MATCH=-1, WRAP=-2;
    static int px(Context a,float x){return Math.max(1,Math.round(a.getResources().getDisplayMetrics().density*x));}
    static Drawable frame(){
        int[] colors={0xffcf9f45,0xff211510,0xff725233,0xff311b18};
        Drawable[] layers=new Drawable[4];
        for(int i=0;i<4;i++) layers[i]=new ColorDrawable(colors[i]);
        LayerDrawable bg=new LayerDrawable(layers);
        for(int i=1;i<4;i++)bg.setLayerInset(i,i*2,i*2,i*2,i*2);
        return bg;
    }
    static Drawable fill(int first,int last,int rim){
        GradientDrawable gd=new GradientDrawable(GradientDrawable.Orientation.LEFT_RIGHT,new int[]{first,last});
        if (rim!=0)gd.setStroke(2,rim);
        return gd;
    }
    static Drawable pill(boolean gold){
        StateListDrawable bg=new StateListDrawable();
        bg.addState(new int[]{android.R.attr.state_pressed},fill(0xffd7a037,0xff935916,0xffffdc88));
        bg.addState(new int[]{android.R.attr.state_focused},fill(0xffb17a24,0xff774214,0xffffdb8b));
        bg.addState(new int[]{},gold?fill(0xff875514,0xffb1781d,0xfffbd387):fill(0xff261815,0xff241713,0xff8d6738));
        return bg;
    }
    static LinearLayout line(Context c,boolean column){
        LinearLayout v=new LinearLayout(c);
        v.setOrientation(column?LinearLayout.VERTICAL:LinearLayout.HORIZONTAL);
        v.setGravity(Gravity.CENTER_VERTICAL);
        return v;
    }
    static TextView label(Context c,String s,int color,int size){
        TextView t=new TextView(c);
        t.setText(s); t.setTextSize(TypedValue.COMPLEX_UNIT_PX,size);
        t.setTextColor(color);t.setShadowLayer(1,1,1,0x99120803);t.setGravity(Gravity.CENTER_VERTICAL);
        t.setIncludeFontPadding(false);
        return t;
    }
    static TextView button(Context c,String s,int size,boolean lit,Runnable onClick){
        TextView t=label(c,s,INK,size);t.setGravity(Gravity.CENTER);t.setFocusable(true);
        t.setBackground(pill(lit)); t.setOnClickListener(v->onClick.run()); t.setMinHeight(px(c,34));
        t.setPadding(px(c,6),px(c,3),px(c,6),px(c,3));return t;
    }
    static Dialog dialog(Activity a){
        Dialog d=new Dialog(a,android.R.style.Theme_Material_NoActionBar_Fullscreen);
        d.requestWindowFeature(Window.FEATURE_NO_TITLE);
        Window win=d.getWindow();win.setBackgroundDrawable(new ColorDrawable(Color.TRANSPARENT));
        win.addFlags(WindowManager.LayoutParams.FLAG_DIM_BEHIND);win.setDimAmount(.56f);
        win.getDecorView().setSystemUiVisibility(a.getWindow().getDecorView().getSystemUiVisibility());
        d.setCanceledOnTouchOutside(false);
        d.setOnKeyListener((x,key,e)->{
            if(key!=KeyEvent.KEYCODE_BUTTON_B)return false;
            if(e.getAction()==KeyEvent.ACTION_UP)d.cancel();
            return true;
        });return d;
    }
    static int width(Activity a){int n=a.getWindow().getDecorView().getWidth();return n>0?n:a.getResources().getDisplayMetrics().widthPixels;}
    static int height(Activity a){int n=a.getWindow().getDecorView().getHeight();return n>0?n:a.getResources().getDisplayMetrics().heightPixels;}
    static Dialog show(Activity a,String title,String path,String text,String left,Runnable l,String right,Runnable r){
        return show(a,title,path,text,left,l,right,r,false);
    }
    static Dialog show(Activity a,String title,String path,String text,String left,Runnable l,String right,Runnable r,boolean leftGold){
        Dialog d=dialog(a);
        int w=width(a),h=height(a),unit=Math.max(px(a,12),Math.min(px(a,18),h/36));
        int wide=Math.min(w-px(a,26),Math.max((int)(w*(left==null?.62f:.68f)),unit*38));
        LinearLayout root=line(a,true);root.setPadding(7,7,7,7);root.setBackground(frame());
        LinearLayout bar=line(a,false);bar.setBackground(fill(0xff5d3024,0xff40201b,0));bar.setPadding(unit,0,unit/2,0);
        View icon=new View(a){
            final Paint p=new Paint(Paint.ANTI_ALIAS_FLAG);
            protected void onDraw(Canvas c){
                p.setColor(GOLD);p.setStyle(Paint.Style.STROKE);p.setStrokeWidth(getWidth()*.075f);
                float k=getWidth()/32f;
                Path f=new Path();f.moveTo(k*2,k*6);f.lineTo(k*12,k*6);f.lineTo(k*16,k*10);f.lineTo(k*30,k*10);
                f.lineTo(k*30,k*26);f.lineTo(k*2,k*26);f.close();c.drawPath(f,p);c.drawLine(k*2,k*14,k*30,k*14,p);
            }
        };
        bar.addView(icon,unit*3/2,unit*3/2);
        TextView t=label(a,"  "+title,INK,unit*5/4);t.setTypeface(Typeface.DEFAULT_BOLD);
        bar.addView(t,new LinearLayout.LayoutParams(0,MATCH,1));
        TextView x=button(a,"×",unit*3/2,false,d::dismiss);x.setContentDescription("关闭");
        int side=Math.max(px(a,36),unit*2);bar.addView(x,side,side);root.addView(bar,MATCH,side+unit);
        View rule=new View(a);rule.setBackgroundColor(0xff9e572c);root.addView(rule,MATCH,2);
        LinearLayout content=line(a,true);content.setPadding(unit,unit*3/4,unit,unit/2);
        if(!TextUtils.isEmpty(path)){
            LinearLayout box=line(a,true);box.setPadding(unit,unit/2,unit,unit/2);
            LayerDrawable panel=new LayerDrawable(new Drawable[]{new ColorDrawable(GOLD),new ColorDrawable(0xff201411)});
            panel.setLayerInset(1,Math.max(3,unit/5),0,0,0);box.setBackground(panel);
            box.addView(label(a,title.equals("原版配信任务")?"当前副存档":"当前目录",INK,unit),MATCH,WRAP);
            TextView pathLine=label(a,path,MUTED,unit*9/10);pathLine.setPadding(0,unit/4,0,0);
            pathLine.setTextIsSelectable(true);box.addView(pathLine,MATCH,WRAP);content.addView(box,MATCH,WRAP);
        }
        if(!TextUtils.isEmpty(text)){
            TextView note=label(a,text,INK,unit);note.setPadding(0,path==null?0:unit*2/3,0,unit/4);
            content.addView(note,MATCH,WRAP);
        }
        LinearLayout buttons=line(a,false);buttons.setGravity(Gravity.CENTER);buttons.setPadding(unit,unit/3,unit,unit);
        for(int i=0;i<2;i++){
            String name=i==0?left:right;Runnable fn=i==0?l:r;if(name==null)continue;
            String caption=name.equals("打开目录")?"使用外部文件管理器":name.equals("更改目录")?"使用内置文件管理器":"";
            TextView b=button(a,name,unit*11/10,leftGold==(i==0),()->{d.dismiss();if(fn!=null)fn.run();});
            if(!caption.isEmpty()){
                android.text.SpannableString msg=new android.text.SpannableString(name+"\n"+caption);
                msg.setSpan(new android.text.style.RelativeSizeSpan(.75f),name.length()+1,msg.length(),33);
                b.setText(msg);
            }
            int bh=Math.max(px(a,42),caption.isEmpty()?unit*3:unit*4);
            LinearLayout.LayoutParams lp=new LinearLayout.LayoutParams(left==null||right==null?wide*2/5:0,bh,left==null||right==null?0:1);
            if(i>0&&left!=null)lp.leftMargin=unit*3/4;buttons.addView(b,lp);
        }
        ScrollView scroll=new ScrollView(a);scroll.addView(content,MATCH,WRAP);
        content.measure(View.MeasureSpec.makeMeasureSpec(wide-14,View.MeasureSpec.EXACTLY),View.MeasureSpec.makeMeasureSpec(0,View.MeasureSpec.UNSPECIFIED));
        buttons.measure(View.MeasureSpec.makeMeasureSpec(wide-14,View.MeasureSpec.EXACTLY),View.MeasureSpec.makeMeasureSpec(0,View.MeasureSpec.UNSPECIFIED));
        int max=Math.max(unit*2,h-side-unit-buttons.getMeasuredHeight()-px(a,26)-16);
        root.addView(scroll,MATCH,Math.min(content.getMeasuredHeight(),max));root.addView(buttons,MATCH,WRAP);
        d.setContentView(root);d.show();d.getWindow().setLayout(wide,WRAP);return d;
    }
}
