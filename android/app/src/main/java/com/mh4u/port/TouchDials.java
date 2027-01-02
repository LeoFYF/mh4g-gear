package com.mh4u.port;

import android.app.Activity;
import android.content.*;
import android.graphics.*;
import android.os.SystemClock;
import android.view.*;
import android.widget.*;
import java.io.*;
import java.util.Arrays;
import org.libsdl.app.SDLActivity;

/** Touch-only, per-install experiment. Original layout files are never written. */
public final class TouchDials extends FrameLayout implements Runnable {
    private static native void mode(boolean enabled,boolean running);
    private static native void press(int mask);
    private static native void pick(int packed,int serial);
    private static native int sample(int[] dest);
    private static TouchDials current;
    private static int serial;
    private final GesturePad pad;
    private final Wheel wheel;
    private boolean enabled,running,active,focused;
    private final int[] snapshot=new int[50];
    private static SharedPreferences pref(Context c){return c.getSharedPreferences("touch_experiments",0);}
    public static void start(Activity a){
        try {
            System.loadLibrary("wardrobe");
            if(current!=null&&current.getContext()!=a)stop();
            if(current==null){
                FrameLayout root=(FrameLayout)a.findViewById(android.R.id.content);
                if(root==null)return;
                current=new TouchDials(a);
                root.setMotionEventSplittingEnabled(true);
                root.addView(current,new FrameLayout.LayoutParams(-1,-1));
            }
            current.resume();
        } catch(LinkageError|RuntimeException err){android.util.Log.w("TouchDials","not available",err);}
    }
    public static void stop(){
        TouchDials t=current;current=null;
        if(t==null)return;
        t.running=false;t.removeCallbacks(t);t.clear();
        mode(t.enabled,false);
        if(t.getParent() instanceof ViewGroup)((ViewGroup)t.getParent()).removeView(t);
    }
    public static void toggle(){
        Activity a=SDLActivity.getContext();
        if(a==null)return;
        a.runOnUiThread(()->{
            if(current==null||current.getContext()!=a)start(a);
            if(current==null)return;
            boolean on=!current.enabled;
            pref(a).edit().putBoolean("dials",on).apply();
            current.resume();
            Toast.makeText(a,on?"双键罗盘已开启":"已恢复原触屏布局",Toast.LENGTH_SHORT).show();
        });
    }
    private TouchDials(Context c){
        super(c);setWillNotDraw(false);setMotionEventSplittingEnabled(true);
        pad=new GesturePad(c,TouchDials::press);
        wheel=new Wheel(c);
        addView(pad,new FrameLayout.LayoutParams(-1,-1));
        addView(wheel,new FrameLayout.LayoutParams(-1,-1));
        setVisibility(INVISIBLE);
    }
    // The SDL surface can mark the whole activity buffer transparent. Draw in
    // an attached, non-focusable application panel. All touches still route
    // through the activity, including fingers outside the three circles.
    private PopupWindow window;
    private View layer;
    private void showDials(boolean show){
        if(active==show)return;
        if(!show){
            active=false;
            if(window!=null)window.dismiss();
            window=null;layer=null;
            setVisibility(INVISIBLE);
            return;
        }
        if(!isAttachedToWindow()||getWidth()<=0||getHeight()<=0)return;
        layer=new View(getContext()){
            @Override protected void onDraw(Canvas canvas){
                if(!active)return;
                int[] origin=new int[2],frame=new int[2];
                TouchDials.this.getLocationOnScreen(origin);
                getLocationOnScreen(frame);
                canvas.save();canvas.translate(origin[0]-frame[0],origin[1]-frame[1]);
                if(wheel.finger<0)pad.draw(canvas);
                wheel.draw(canvas);
                canvas.restore();
            }
        };
        window=new PopupWindow(layer,-1,-1,false);
        window.setBackgroundDrawable(new android.graphics.drawable.ColorDrawable(Color.TRANSPARENT));
        window.setTouchable(false);window.setClippingEnabled(false);
        window.setAnimationStyle(0);
        try{
            window.showAtLocation(this,Gravity.TOP|Gravity.START,0,0);
            active=true;setVisibility(VISIBLE);layer.invalidate();
        }catch(WindowManager.BadTokenException lost){
            window=null;layer=null;
            mode(enabled,false);
            focused=false;
        }
    }
    @Override protected void dispatchDraw(Canvas c){} // only the attached panel paints
    @Override public boolean dispatchTouchEvent(MotionEvent e){
        boolean handled=super.dispatchTouchEvent(e);
        if(handled&&layer!=null)layer.postInvalidateOnAnimation();
        return handled;
    }
    private void clear(){pad.release();wheel.reset();showDials(false);}
    private void resume(){
        removeCallbacks(this);clear();
        running=true;enabled=pref(getContext()).getBoolean("dials",false);
        focused=hasWindowFocus();mode(enabled,enabled&&focused);
        if(enabled)post(this);
    }
    @Override public void onWindowFocusChanged(boolean focus){
        super.onWindowFocusChanged(focus);
        if(!running||!enabled)return;
        if(!focus)clear();
        focused=focus;mode(true,focus);
    }
    @Override public void run(){
        if(!running||!enabled)return;
        if(focused!=hasWindowFocus()){focused=hasWindowFocus();mode(true,focused);}
        if(focused){
            int rc=sample(snapshot);
            if(rc==0&&active)clear();
            if(rc==1){
                if(!active)showDials(true);
                if(!Arrays.equals(wheel.items,snapshot)){
                    wheel.receive(snapshot);
                    if(layer!=null)layer.postInvalidateOnAnimation();
                }
            }
        }else if(active)clear();
        postDelayed(this,active?32:88);
    }

    static final class Dial {
        int page,sector=-1,turns;
        double last,total;
        boolean tracking;
        void cancel(){total=0;tracking=false;sector=-1;turns=0;}
        // Screen Y grows down. Unwrap at the left seam, cancel backtracking.
        void move(double angle,int pages){
            if(tracking){
                double d=angle-last;
                if(d>Math.PI)d-=Math.PI*2;
                if(d< -Math.PI)d+=Math.PI*2;
                if(Math.abs(d)<Math.PI*.68)total+=d;
                if(Math.abs(total)>=Math.PI*2-1e-6){
                    int step=total>0?1:-1;
                    total-=step*Math.PI*2;
                    page=(page+pages+step)%pages;turns++;
                }
            }
            tracking=true;last=angle;
            sector=((int)Math.floor((angle+Math.PI/2)*4/Math.PI+.5)+8)%8;
        }
    }
    static final class Wheel extends View {
        final Paint p=new Paint(Paint.ANTI_ALIAS_FLAG);
        final String[] names=new String[1937];
        int[] items=new int[50];
        int finger=-1;
        float x,y,r;
        final Dial dial=new Dial();
        Wheel(Context c){
            super(c);p.setTextAlign(Paint.Align.CENTER);p.setTypeface(Typeface.DEFAULT_BOLD);
            setContentDescription("八格道具罗盘。顺时针一圈翻到下一页，逆时针返回，滑回中心取消。");
        }
        void load(){
            if(names[0]!=null)return;
            names[0]="";
            try(BufferedReader b=new BufferedReader(new InputStreamReader(getContext().getAssets().open("dial-items.tsv"),"UTF-8"))){
                String line;
                while((line=b.readLine())!=null){
                    int n=line.indexOf('\t');if(n<1)continue;
                    int id=Integer.parseInt(line.substring(0,n));
                    if(id>0&&id<names.length)names[id]=line.substring(n+1).trim();
                }
            }catch(Exception unavailable){android.util.Log.w("TouchDials","item names unavailable");}
        }
        int pages(){return Math.max(1,(items[0]+7)/8);}
        void receive(int[] list){
            if(Arrays.equals(items,list))return;
            if(finger>=0 && (list[3]!=1||list[0]!=items[0]||!Arrays.equals(Arrays.copyOfRange(items,4,50),Arrays.copyOfRange(list,4,50))))reset();
            System.arraycopy(list,0,items,0,50);
            if(items[0]>0)load();
            if(dial.page>=pages())dial.page=0;
            invalidate();
        }
        void reset(){finger=-1;dial.cancel();invalidate();}
        @Override protected void onSizeChanged(int w,int h,int oldw,int oldh){
            reset();r=Math.min(h*.165f,w*.111f);x=w*.815f;y=h*.758f;
        }
        int item(int at){return at>=0 && at<8&&dial.page*8+at<items[0]?items[4+dial.page*8+at]:0;}
        @Override public boolean onTouchEvent(MotionEvent e){
            int a=e.getActionMasked(),at=e.getActionIndex();
            if(a==MotionEvent.ACTION_CANCEL){reset();return true;}
            if(a==MotionEvent.ACTION_DOWN){
                if(items[0]<=0||items[3]!=1||Math.hypot(e.getX()-x,e.getY()-y)>r*.40)return false;
                finger=e.getPointerId(0);dial.cancel();invalidate();return true;
            }
            if(finger<0)return false;
            int i=e.findPointerIndex(finger);
            if(i<0){reset();return false;}
            float dx=e.getX(i)-x,dy=e.getY(i)-y;
            double dist=Math.hypot(dx,dy)/r;
            if(dist<.36||dist>2.15)dial.cancel();
            else{
                int old=dial.turns;
                dial.move(Math.atan2(dy,dx),pages());
                if(dial.turns!=old&&pages()>1)performHapticFeedback(HapticFeedbackConstants.CLOCK_TICK);
            }
            if((a==MotionEvent.ACTION_UP||a==MotionEvent.ACTION_POINTER_UP)&&e.getPointerId(at)==finger){
                int packed=item(dial.sector);reset();
                if(packed>0){if(serial==Integer.MAX_VALUE)serial=0;pick(packed,++serial);}
            }
            invalidate();return true;
        }
        void circle(Canvas c,float cx,float cy,float rad,boolean lit){
            p.setStyle(Paint.Style.FILL);p.setColor(lit?0xf295510c:0xcd21170d);c.drawCircle(cx,cy,rad,p);
            p.setStyle(Paint.Style.STROKE);p.setStrokeWidth(Math.max(1,r*.019f));p.setColor(lit?0xffffed95:0xffbe9754);c.drawCircle(cx,cy,rad,p);
            p.setStyle(Paint.Style.FILL);
        }
        void text(Canvas c,String name,float cx,float cy,float size,float width){
            p.setColor(0xffffeab5);p.setTextSize(size);float len=p.measureText(name);
            if(len>width)p.setTextSize(size*width/len);
            c.drawText(name,cx,cy-(p.ascent()+p.descent())/2,p);
        }
        @Override public void onDraw(Canvas c){
            if(items[3]!=1||items[0]<1||r<=0)return;
            boolean open=finger>=0;
            if(open){
                for(int i=0;i<8;i++){
                    double a=i*Math.PI/4;
                    float cx=x+r*(float)Math.sin(a),cy=y-r*(float)Math.cos(a);
                    int entry=item(i),id=entry&65535,count=(entry>>16)&255;
                    circle(c,cx,cy,r*.355f,i==dial.sector&&id>0);
                    if(id>0){
                        String name=id<names.length?names[id]:null;
                        if(name==null||name.isEmpty())name="#"+id;
                        int split=name.length()>4?(name.length()+1)/2:0;
                        if(split>0)text(c,name.substring(0,split),cx,cy-r*.146f,r*.146f,r*.535f);
                        text(c,name.substring(split),cx,cy+(split==0?-.06f:.008f)*r,r*.16f,r*.615f);
                        text(c,count==255?"∞":"×"+count,cx,cy+r*.17f,r*.133f,r*.45f);
                    }
                }
            }
            circle(c,x,y,r*(open?.325f:.355f),open);
            text(c,open?(dial.page+1)+"/"+pages():"道具",x,y,r*.195f,r*.54f);
        }
    }
}
