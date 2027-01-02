package com.mh4u.port;

import android.content.Context;
import android.content.SharedPreferences;
import android.graphics.Path;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Typeface;
import android.view.MotionEvent;
import android.view.View;

/** Full-window touch overlay. The parent dispatches in local pixels and owns non-pad touches. */
public final class GesturePad extends View {
    public interface Sink {
        /** Complete state of these two pads only. Other input sources are merged by the host. */
        void button(int mask);
        default void tick() {}
    }

    private static final int A=1,B=2,R=256,L=512,X=1024,Y=2048,ZL=65536,ZR=131072;
    static final String[] LABEL={"X","A","B","Y","R","L","ZR","ZL","X+A","R+X","R+A","R+B","R+Y","R+X+A","不绑定"};
    static final int[] BITS={X,A,B,Y,R,L,ZR,ZL,X|A,R|X,R|A,R|B,R|Y,R|X|A,0};
    // Both pads have exactly four sectors, clockwise from north.
    static final class Profile {
        final int[][] binding={{X,A,B,Y},{R|X,R|A,R|B,R|X|A}};
        final float[] px={1165f/1560,1400f/1560},py={475f/720,403f/720};
        static String name(int bits){
            for(int i=0;i<BITS.length;i++)if(BITS[i]==bits)return LABEL[i];
            return "不绑定";
        }
        void positions(Profile src){
            System.arraycopy(src.px,0,px,0,2);System.arraycopy(src.py,0,py,0,2);
        }
        private SharedPreferences prefs(Context c){return c.getSharedPreferences("touch_experiments",0);}
        void load(Context c){
            SharedPreferences p=prefs(c);
            Profile def=new Profile();
            for(int n=0;n<2;n++){
                float x=p.getFloat("dial_x_"+n,def.px[n]),y=p.getFloat("dial_y_"+n,def.py[n]);
                px[n]=x>0&&x<1?x:def.px[n];py[n]=y>0&&y<1?y:def.py[n];
                for(int i=0;i<4;i++){
                    int v=p.getInt("dial_button_"+n+"_"+i,def.binding[n][i]);
                    binding[n][i]=def.binding[n][i];
                    for(int bit:BITS)if(bit==v)binding[n][i]=bit;
                }
            }
        }
        void save(Context c){
            SharedPreferences.Editor e=prefs(c).edit();
            for(int n=0;n<2;n++){
                e.putFloat("dial_x_"+n,px[n]).putFloat("dial_y_"+n,py[n]);
                for(int i=0;i<4;i++)e.putInt("dial_button_"+n+"_"+i,binding[n][i]);
            }
            e.apply();
            GesturePad view=current.get();
            if(view!=null && view.getContext().getApplicationContext()==c.getApplicationContext()){
                view.release();
                view.profile.load(c);
                view.layoutPads(view.getWidth(),view.getHeight());view.requestLayout();
                view.invalidate();
            }
        }
    }
    static final class Key {
        final int index;
        int id=-1, sector=-1;
        float x,y,r,downX,downY;
        final int[] map;
        Key(int index,Profile p) { this.index=index; map=p.binding[index]; }
        int direction(double degrees) {
            if(sector>=0){
                double delta=(degrees-sector*90+540)%360-180;
                if(Math.abs(delta)<50)return sector;
            }
            return (int)Math.floor((degrees+45)/90)&3;
        }
        boolean hit(float px,float py) {
            float dx=px-x,dy=py-y;
            return r>0 && dx*dx+dy*dy<=r*r;
        }
        boolean down(int pointer,float px,float py) {
            if(id!=-1 || !hit(px,py)) return false;
            downX=px; downY=py; sector=-1; id=pointer;
            return true;
        }
        int mask() {
            if(id<0) return 0;
            return sector<0 ? (index==1?R:0) : map[sector];
        }
        void clear() { id=sector=-1; }
        boolean charging() { return sector>=0 && (mask() & (X|A))!=0; }
        void move(float px,float py) {
            // A committed charge belongs to this pointer until UP or CANCEL.
            if(charging())return;
            float dx=px-x,dy=py-y, rr=r*r, d=dx*dx+dy*dy;
            if(d<.11f*rr) {
                sector=-1;
                downX=x; downY=y;
                return;
            }
            if(sector<0) {
                // A rim touchdown, normal tremor or a slide back towards centre is not an attack.
                float mx=px-downX,my=py-downY;
                if(d<.17f*rr || mx*mx+my*my<.04f*rr || mx*dx+my*dy<=0) return;
            }
            double degrees=Math.toDegrees(Math.atan2(dx,-dy));
            if(degrees<0) degrees+=360;
            sector=direction(degrees);
        }
    }

    private static java.lang.ref.WeakReference<GesturePad> current=new java.lang.ref.WeakReference<>(null);
    private final Profile profile;
    private final Key[] keys;
    private final Sink sink;
    private final Paint paint=new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint.FontMetrics metrics=new Paint.FontMetrics();
    private final Path path=new Path();
    private final boolean editing;
    private int sent;
    private float unit;
    public GesturePad(Context context,Sink sink) { this(context,sink,null); }
    GesturePad(Context context,Sink sink,Profile draft) {
        super(context);
        this.sink=sink;
        editing=draft!=null;
        profile=editing?draft:new Profile();
        keys=new Key[]{new Key(0,profile),new Key(1,profile)};
        if(!editing){profile.load(context);current=new java.lang.ref.WeakReference<>(this);}
        paint.setTextAlign(Paint.Align.CENTER);
        paint.setTypeface(Typeface.DEFAULT_BOLD);
        setFocusable(false);
        setContentDescription(editing?"拖动攻击键和 R 键调整位置":"攻击键滑动出招，按住 R 滑动切换组合。");
    }
    private static float clamp(float v,float max,float edge){
        return Math.max(edge,Math.min(max-edge,v));
    }
    int firstPadPixel(int w,int h) {
        float unit=Math.min(w/1280f,h/720f);
        float first=Math.min(profile.px[0],profile.px[1])*w;
        return Math.max(0,(int)(first-75*unit));
    }
    private void layoutPads(int w,int h) {
        unit=Math.min(w/1280f,h/720f);
        for(Key k:keys){
            k.r=74*unit;
            k.x=clamp(w*profile.px[k.index],w,132*unit);
            k.y=clamp(h*profile.py[k.index],h,132*unit);
        }
        if(!free(keys[0],keys[0].x,keys[0].y) || !free(keys[1],keys[1].x,keys[1].y)){
            Profile def=new Profile();
            for(Key k:keys){k.x=w*def.px[k.index]; k.y=h*def.py[k.index];}
        }
    }
    private boolean free(Key k,float x,float y) {
        Key other=keys[1-k.index];
        return Math.hypot(other.x-x,other.y-y)>=152*unit;
    }
    private void reposition(Key k,float x,float y){
        int w=getWidth(),h=getHeight();
        float nx=clamp(x+k.x-k.downX,w,132*unit),ny=clamp(y+k.y-k.downY,h,132*unit);
        if(!free(k,nx,ny))return;
        k.downX+=nx-k.x;k.downY+=ny-k.y;k.x=nx;k.y=ny;
        profile.px[k.index]=nx/w;profile.py[k.index]=ny/h;
        invalidate();
    }

    /** Intended for the parent's DOWN / POINTER_DOWN routing only. */
    public boolean hit(float x,float y) {
        return isEnabled() && isShown() && (keys[0].hit(x,y) || keys[1].hit(x,y));
    }

    private void changed() {
        int bits=keys[0].mask()|keys[1].mask();
        if(!editing && bits!=sent) {
            sent=bits;
            sink.button(bits);
        }
        invalidate();
    }

    public void release() {
        if(keys==null || (keys[0].id<0 && keys[1].id<0 && sent==0)) return;
        for(Key k:keys) k.clear();
        changed();
    }

    @Override public boolean onTouchEvent(MotionEvent e) {
        int a=e.getActionMasked();
        boolean active=keys[0].id>=0 || keys[1].id>=0;
        if(!isEnabled() || !isShown() || a==MotionEvent.ACTION_CANCEL || a==MotionEvent.ACTION_OUTSIDE) {
            release();
            return active;
        }
        if(a==MotionEvent.ACTION_DOWN || a==MotionEvent.ACTION_POINTER_DOWN) {
            if(a==MotionEvent.ACTION_DOWN) release();
            int n=e.getActionIndex(),id=e.getPointerId(n);
            for(Key k:keys) if(k.down(id,e.getX(n),e.getY(n))) {
                if(!editing) sink.tick();
                changed();
                return true;
            }
            return false;
        }
        if(!active) return false;
        if(a==MotionEvent.ACTION_MOVE) {
            boolean dirty=false;
            for(Key k:keys) if(k.id>=0) {
                int n=e.findPointerIndex(k.id);
                if(n<0 || !k.charging() && !(e.getX(n)>=0 && e.getX(n)<getWidth() && e.getY(n)>=0 && e.getY(n)<getHeight())) {
                    k.clear(); dirty=true;
                } else {
                    if(editing){reposition(k,e.getX(n),e.getY(n));continue;}
                    int old=k.sector;
                    k.move(e.getX(n),e.getY(n));
                    if(old!=k.sector && k.sector>=0 && k.mask()!=0) sink.tick();
                    dirty|=old!=k.sector;
                }
            }
            if(dirty) changed();
            return true;
        }
        if(a==MotionEvent.ACTION_UP) { release(); return true; }
        if(a==MotionEvent.ACTION_POINTER_UP) {
            int id=e.getPointerId(e.getActionIndex());
            for(Key k:keys) if(k.id==id) { k.clear(); changed(); return true; }
        }
        return false;
    }

    @Override protected void onSizeChanged(int w,int h,int oldW,int oldH) {
        super.onSizeChanged(w,h,oldW,oldH);
        release();
        layoutPads(w,h);
    }
    @Override public void onWindowFocusChanged(boolean focused) {
        super.onWindowFocusChanged(focused);
        if(!focused) release();
        else if(!editing && keys!=null){
            profile.load(getContext());layoutPads(getWidth(),getHeight());requestLayout();invalidate();
        }
    }
    @Override protected void onVisibilityChanged(View v,int visibility) {
        super.onVisibilityChanged(v,visibility);
        if(visibility!=VISIBLE) release();
        else if(v==getParent() && keys!=null && !editing){profile.load(getContext());layoutPads(getWidth(),getHeight());}
    }
    @Override protected void onWindowVisibilityChanged(int visibility) {
        super.onWindowVisibilityChanged(visibility);
        if(visibility!=VISIBLE) release();
    }
    @Override public void setEnabled(boolean enabled) {
        if(!enabled) release();
        super.setEnabled(enabled);
    }
    @Override protected void onDetachedFromWindow() {
        release();
        super.onDetachedFromWindow();
    }


    private static final int GOLD=0xffcaa363,INK=0xfffff1cd,LINE=0x99dabe78;
    private void style(int color,float stroke) {
        paint.setColor(color);
        paint.setStrokeWidth(Math.max(1,stroke*unit));
        paint.setStyle(stroke==0?Paint.Style.FILL:Paint.Style.STROKE);
    }
    private void circle(Canvas c,float r,int fill,int edge,float stroke) {
        if(fill!=0){style(fill,0);c.drawCircle(0,0,r,paint);}
        if(edge!=0){style(edge,stroke);c.drawCircle(0,0,r,paint);}
    }
    private void label(Canvas c,String text,float x,float y,float size,float width,int color) {
        paint.setTextSize(size*unit);
        float length=paint.measureText(text);
        if(length>width*unit)paint.setTextSize(paint.getTextSize()*width*unit/length);
        paint.getFontMetrics(metrics);
        y-=(metrics.ascent+metrics.descent)*.5f;
        style(0xbd171009,2.5f);c.drawText(text,x,y,paint);
        style(color,0);c.drawText(text,x,y,paint);
    }
    private void diamond(Canvas c,float y,float size) {
        float s=size*unit;
        path.rewind();path.moveTo(0,y-s);path.lineTo(s*.85f,y);path.lineTo(0,y+s);path.lineTo(-s*.85f,y);path.close();
        style(GOLD,0);c.drawPath(path,paint);
    }
    private void drawKey(Canvas c,Key k) {
        boolean big=!editing && k.id>=0,guard=k.index==1;
        float r=unit*(big?126:guard?50:66),hole=unit*(big?33:10);
        c.save();c.translate(k.x,k.y);
        circle(c,r+3*unit,0x771a130d,0xbb312515,4);
        circle(c,r,0xb5231910,GOLD,2.7f);
        if(guard && !big){
            circle(c,r-5*unit,0,LINE,1);
            label(c,"R",0,0,38,80,INK);
        }else{

            for(int i=0;i<4;i++){
                int mask=k.map[i];
                boolean selected=big && i==k.sector;
                float a=i*90-135;
                float b=a+90;
                float outer=r-unit*5;
                path.rewind();
                path.arcTo(-outer,-outer,outer,outer,a,b-a,true);
                path.arcTo(-hole,-hole,hole,hole,b,a-b,false);
                path.close();
                style(selected?0xcec48632:(i&2)==0?0x0efff3c3:0x15c49443,0);c.drawPath(path,paint);
                style(selected?0xffffe59c:LINE,1.5f);c.drawPath(path,paint);
                c.save();c.rotate(a+90);diamond(c,-r,5);c.restore();
                double mid=Math.toRadians((a+b)/2);
                float distance=r*.61f;
                String text=mask==0?"–":Profile.name(mask);
                float size=big?(guard?23:33):22;
                float maxWidth=big?94:44;
                label(c,text,(float)Math.cos(mid)*distance,(float)Math.sin(mid)*distance,size,maxWidth,selected?0xfffff9a1:INK);
            }
            circle(c,hole,0xc92d241b,LINE,1.7f);
            if(guard)label(c,"R",0,0,30,52,INK);
            else diamond(c,0,7);
        }
        if(editing)circle(c,r+12*unit,0,k.id>=0?0xffffdd78:0xabfff0a1,2);
        c.restore();
    }
    @Override protected void onDraw(Canvas c){
        super.onDraw(c);
        if(unit<=0)return;
        int first=keys[0].id>=0?1:0;
        drawKey(c,keys[first]);drawKey(c,keys[1-first]);
    }
}
