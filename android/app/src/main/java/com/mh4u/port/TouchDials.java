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
    private static native void tick();
    private static native void pick(int packed,int serial);
    private static native int sample(int[] dest);
    private static TouchDials current;
    private static int serial;
    private final GesturePad pad;
    private final Wheel wheel;
    private boolean enabled,running,active,focused;
    private final int[] snapshot=new int[58];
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
                root.addView(current,new FrameLayout.LayoutParams(-1,-1,Gravity.RIGHT|Gravity.TOP));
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
    public static void edit(){
        Activity a=SDLActivity.getContext();
        if(a!=null)a.runOnUiThread(()->{if(!a.isFinishing()&&!a.isDestroyed())DialEditor.show(a);});
    }
    private int attackMask;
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
        pad=new GesturePad(c,new GesturePad.Sink(){
            public void button(int m){attackMask=m;press(m);}
            public void tick(){TouchDials.tick();}
        });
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
                pad.getLocationOnScreen(origin);
                getLocationOnScreen(frame);
                canvas.save();canvas.translate(origin[0]-frame[0],origin[1]-frame[1]);
                if(!wheel.open)pad.draw(canvas);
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
    // Android gives a second finger to an existing target before asking it
    // to hit-test again. Keep the default left half outside our actual bounds.
    // Children stay in screen coordinates, including during cross-screen drags.
    private int inset;
    @Override protected void onMeasure(int wSpec,int hSpec) {
        super.onMeasure(wSpec,hSpec);
        int w=getMeasuredWidth(),h=getMeasuredHeight();
        inset=Math.min(w/2,pad.firstPadPixel(w,h));
        if(wheel.items[3]==1 && wheel.r>0 && wheel.getWidth()==w)
            inset=Math.max(0,Math.min(inset,(int)Math.min(wheel.bar.left,wheel.x-wheel.r*1.17f)));
        setMeasuredDimension(w-inset,h);
    }
    @Override protected void onLayout(boolean changed,int l,int t,int r,int b){
        pad.layout(-inset,0,r-l,b-t);
        wheel.layout(-inset,0,r-l,b-t);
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
        double last=Double.NaN;
        boolean armed=true;
        void cancel(){sector=-1;last=Double.NaN;armed=true;}
        void move(double a,int pages){
            // Angle from twelve o'clock, positive to the right. Only a crossing
            // near the top can turn the page; do not count motion at six o'clock.
            if(!Double.isNaN(last)&&Math.abs(a-last)>Math.PI/2)last=Double.NaN;
            if(armed&&pages>1&&!Double.isNaN(last)&&
               ((last<0&&a>=0)||(last>0&&a<=0))&&Math.max(Math.abs(last),Math.abs(a))<=Math.PI/2){
                page=(page+pages+(a>last?1:-1))%pages;
                turns++;armed=false;
            }
            if(Math.abs(a)>Math.PI/18)armed=true;
            last=a;
            sector=((int)Math.floor(a*4/Math.PI+.5)+8)%8;
        }
    }
    final class Wheel extends View {
        final Paint p=new Paint(Paint.ANTI_ALIAS_FLAG);
        final Paint image=new Paint();
        final RectF ring=new RectF(),dst=new RectF();
        final String[] names=new String[1937];
        final int[] items=new int[58];
        final Dial dial=new Dial();
        NativeItemIcons icons;
        int finger=-1;
        float x,y,r,bx,by,bw,bh,downX,downY;
        final RectF bar=new RectF();
        final Path marker=new Path();
        boolean open,fromBar,dragging,consume;
        Wheel(Context c){
            super(c);p.setTextAlign(Paint.Align.CENTER);p.setTypeface(Typeface.DEFAULT_BOLD);
            setContentDescription("点击道具栏打开八格罗盘，从左向右滑过顶部翻到下一页，反向返回，滑回中心取消。");
        }
        void load(){
            if(names[0]!=null)return;
            names[0]="";
            icons=new NativeItemIcons(getContext(),()->{if(layer!=null)layer.invalidate();});
            try(BufferedReader b=new BufferedReader(new InputStreamReader(getContext().getAssets().open("dial-items.tsv"),"UTF-8"))){
                String line;
                while((line=b.readLine())!=null){
                    int n=line.indexOf('\t');if(n<1)continue;
                    int id=Integer.parseInt(line.substring(0,n));
                    if(id>0&&id<names.length)names[id]=line.substring(n+1).trim();
                }
            }catch(Exception unavailable){android.util.Log.w("TouchDials","item names unavailable");}
        }
        int pages(){return Math.max(1,(items[0]+6)/7);}
        void receive(int[] list){
            if(Arrays.equals(items,list))return;
            if(open){
                boolean changed=list[3]!=1||list[0]!=items[0];
                for(int i=4;i<58&&!changed;i++)changed=list[i]!=items[i];
                if(changed)reset();
            }
            boolean reposition=items[3]!=list[3];
            for(int i=50;i<58;i++)reposition|=items[i]!=list[i];
            System.arraycopy(list,0,items,0,58);
            if(reposition)requestLayout();
            if(items[0]>0)load();
            if(dial.page>=pages())dial.page=0;
            place(getWidth(),getHeight());invalidate();
        }
        void reset(){finger=-1;open=fromBar=dragging=false;dial.cancel();invalidate();}
        @Override protected void onSizeChanged(int w,int h,int oldw,int oldh){
            reset();place(w,h);
        }
        void place(int w,int h){
            float left=items[54]*.000001f*w,top=items[55]*.000001f*h;
            float sw=items[56]*.000001f*w,sh=items[57]*.000001f*h;
            if(sw<=0||sh<=0){sw=w;sh=h;left=top=0;}
            float x1=items[50]*.000001f,x2=items[52]*.000001f;
            float y1=items[51]*.000001f,y2=items[53]*.000001f;
            if(x2<=x1||y2<=y1){x1=.6825f;x2=.945f;y1=193/240f;y2=239/240f;}
            bx=left+sw*(x1+(x2-x1)*56/105);
            by=top+sh*(y1+(y2-y1)*15/46);
            bw=Math.max(h*.055f,sw*(x2-x1)*.21f);
            bh=Math.max(h*.052f,sh*(y2-y1)*.42f);
            float padY=(y2-y1)*sh*.15f;
            bar.set(left+x1*sw-padY,top+y1*sh-padY,left+x2*sw+padY,top+y2*sh+padY);
            r=Math.min(h*.24445f,w*.245f);
            x=Math.max(r*1.08f,Math.min(w-r*1.08f,bx+r*.48f));
            y=Math.max(r*1.1f,Math.min(h-r*1.08f,by-r*.72f));
            ring.set(x-r,y-r,x+r,y+r);
        }
        int item(int at){
            int slot=dial.page*7+at-1;
            return at>0 && at<8 && slot<items[0] ? items[4+slot] : 0;
        }
        void track(float px,float py){
            if(fromBar&&!dragging&&Math.hypot(px-downX,py-downY)<r*.10)return;
            dragging=true;
            double dx=px-x,dy=py-y,d=Math.hypot(dx,dy)/r;
            if(d<.24){dial.cancel();return;}
            int before=dial.turns,old=dial.sector;
            dial.move(Math.atan2(dx,-dy),pages());
            if(dial.turns!=before || (old!=dial.sector && item(dial.sector)>0))tick();
        }
        @Override public boolean onTouchEvent(MotionEvent e){
            int a=e.getActionMasked(),at=e.getActionIndex();
            if(a==MotionEvent.ACTION_CANCEL){reset();consume=false;return true;}
            if(a==MotionEvent.ACTION_DOWN){
                consume=false;
                if(items[3]!=1||r<=0)return false;
                downX=e.getX();downY=e.getY();fromBar=!open;
                if(fromBar){
                    if(pad.hit(downX,downY))return false;
                    if(Math.abs(downX-bx)>bw||Math.abs(downY-by)>bh){
                        consume=bar.contains(downX,downY);return consume;
                    }
                    if(items[0]<1||attackMask!=0){consume=true;return true;}
                }else if(Math.hypot(downX-x,downY-y)>r*1.35){
                    if(downX<getWidth()/2f)return false;
                    reset();return true;
                }
                if(fromBar)tick();
                open=true;finger=e.getPointerId(0);dial.cancel();dragging=false;
                if(!fromBar)track(downX,downY);
                invalidate();return true;
            }
            if(consume)return true;
            if(finger<0)return open;
            int i=e.findPointerIndex(finger);
            if(i<0){reset();return true;}
            for(int n=0;n<e.getHistorySize();n++)track(e.getHistoricalX(i,n),e.getHistoricalY(i,n));
            // Do not re-aim an already highlighted item on a noisy lift.
            boolean lift=(a==MotionEvent.ACTION_UP||a==MotionEvent.ACTION_POINTER_UP)&&e.getPointerId(at)==finger;
            if(!lift || !dragging || Math.hypot(e.getX(i)-x,e.getY(i)-y)<r*.24)
                track(e.getX(i),e.getY(i));
            if((a==MotionEvent.ACTION_UP||a==MotionEvent.ACTION_POINTER_UP)&&e.getPointerId(at)==finger){
                finger=-1;
                if(fromBar&&!dragging){fromBar=false;return true;}
                int packed=item(dial.sector);reset();
                if(packed>0){if(serial==Integer.MAX_VALUE)serial=0;pick(packed,++serial);}
            }
            invalidate();return true;
        }
        void text(Canvas c,String t,float cx,float cy,float size,float width,int col){
            p.setStyle(Paint.Style.FILL);p.setTextSize(size);
            float len=p.measureText(t);if(len>width)p.setTextSize(size*width/len);
            float b=cy-(p.ascent()+p.descent())*.5f;
            p.setColor(0xd0180e05);c.drawText(t,cx+r*.006f,b+r*.01f,p);
            p.setColor(col);c.drawText(t,cx,b,p);
        }
        @Override public void onDraw(Canvas c){
            if(!open||items[3]!=1||items[0]<1||r<=0)return;
            final int gold=0xffdfb770,cream=0xfffff1cd;
            p.setStyle(Paint.Style.FILL);p.setColor(0xd224190f);c.drawCircle(x,y,r,p);
            for(int i=0;i<8;i++){
                p.setColor(i==dial.sector&&item(i)!=0?0xd5b87f2f:(i%2==0?0x0dfff5e1:0x10d19c52));
                c.drawArc(ring,-112.5f+45*i,45,true,p);
                double a=(i+.5)*Math.PI/4;
                p.setColor(0xaed4af6c);p.setStrokeWidth(.008f*r);
                c.drawLine(x,y,x+r*(float)Math.sin(a),y-r*(float)Math.cos(a),p);
            }
            p.setColor(0xff30251a);c.drawCircle(x,y,r*.265f,p);
            p.setColor(gold);p.setStyle(Paint.Style.STROKE);p.setStrokeWidth(.013f*r);
            c.drawCircle(x,y,r,p);p.setStrokeWidth(.006f*r);c.drawCircle(x,y,r*.975f,p);c.drawCircle(x,y,r*.265f,p);
            p.setStyle(Paint.Style.FILL);
            marker.reset();marker.moveTo(x,y-r);marker.lineTo(x-.045f*r,y-r*1.08f);
            marker.lineTo(x+.045f*r,y-r*1.08f);marker.close();c.drawPath(marker,p);
            for(int i=0;i<8;i++){
                int entry=item(i),id=entry&65535,count=entry>>>16&255;
                if(id<=0)continue;
                double a=i*Math.PI/4;
                float cx=x+.687f*r*(float)Math.sin(a),cy=y-.687f*r*(float)Math.cos(a);
                Bitmap bmp=icons==null?null:icons.get(id);
                if(bmp!=null){
                    dst.set(cx-.246f*r,cy-.075f*r,cx-.096f*r,cy+.075f*r);
                    c.drawBitmap(bmp,null,dst,image);
                    cx+=.073f*r;
                }
                String name=id<names.length?names[id]:null;
                if(name==null||name.isEmpty())name="#"+id;
                int split=name.length()>4?(name.length()+1)/2:0;
                if(split>0)text(c,name.substring(0,split),cx,cy-.094f*r,.079f*r,.30f*r,cream);
                text(c,name.substring(split),cx,cy+(split>0?0:-.045f*r),.093f*r,.308f*r,cream);
                text(c,count==255?"∞":"×"+count,cx,cy+(split>0?.098f:.074f)*r,.084f*r,.28f*r,gold);
            }
            text(c,(dial.page+1)+" / "+pages(),x,y-.045f*r,.133f*r,.39f*r,cream);
            text(c,"取消",x,y+.11f*r,.084f*r,.32f*r,gold);
        }
    }
}
