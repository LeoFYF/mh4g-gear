package com.mh4u.port;

import android.content.Context;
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
    }

    private static final int A=1, B=2, R=256, X=1024, Y=2048;
    private static final int[][] MASK = {{A, X|A, X, Y, B}, {R|A, R|X, R|X|A, R|B}};
    private static final int[][] ANGLE = {{0,45,90,180,270},{0,90,180,270}};
    private static final String[][] LABEL = {{"A","X+A","X","Y","B"},{"R+A","R+X","R+X+A","R+B"}};

    /** A finger belongs to the pad it started on until its own up or cancellation. */
    static final class Key {
        final int index;
        int id=-1, sector=-1;
        float x,y,r,downX,downY;
        Key(int index) { this.index=index; }
        void layout(int w,int h) {
            x=w*(index==0?.74f:.89f);
            y=h*(index==0?.67f:.60f);
            r=h*.072f;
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
            return sector<0 ? (index==1?R:0) : MASK[index][sector];
        }
        void clear() { id=sector=-1; }
        void move(float px,float py) {
            float dx=px-x,dy=py-y, rr=r*r, d=dx*dx+dy*dy;
            if(d<.16f*rr) {
                sector=-1;
                downX=x; downY=y;
                return;
            }
            if(sector<0) {
                // A rim touchdown, normal tremor or a slide back towards centre is not an attack.
                float mx=px-downX,my=py-downY;
                if(d<.49f*rr || mx*mx+my*my<.09f*rr || mx*dx+my*dy<=0) return;
            }
            double degrees=Math.toDegrees(Math.atan2(-dy,dx));
            if(degrees<0) degrees+=360;
            double best=Double.MAX_VALUE;
            int next=-1;
            for(int i=0;i<ANGLE[index].length;i++) {
                double delta=Math.abs(degrees-ANGLE[index][i]);
                // Keep the current sector for six degrees beyond its boundary.
                double score=Math.min(delta,360-delta)-(sector==i?12:0);
                if(score<best) { best=score; next=i; }
            }
            sector=next;
        }
    }

    private final Key[] keys={new Key(0),new Key(1)};
    private final Sink sink;
    private final Paint paint=new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint.FontMetrics metrics=new Paint.FontMetrics();
    private int sent;

    public GesturePad(Context context,Sink sink) {
        super(context);
        this.sink=sink;
        paint.setTextAlign(Paint.Align.CENTER);
        paint.setTypeface(Typeface.DEFAULT_BOLD);
        setFocusable(false);
        setContentDescription("攻击键向上滑 X，向右滑 A，右上滑 X 加 A，向下滑 B，向左滑 Y。按住 R 可滑动组合。");
    }

    /** Intended for the parent's DOWN / POINTER_DOWN routing only. */
    public boolean hit(float x,float y) {
        return isEnabled() && isShown() && (keys[0].hit(x,y) || keys[1].hit(x,y));
    }

    private void changed() {
        int bits=keys[0].mask()|keys[1].mask();
        if(bits!=sent) {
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
                if(n<0 || !(e.getX(n)>=0 && e.getX(n)<getWidth() && e.getY(n)>=0 && e.getY(n)<getHeight())) {
                    k.clear(); dirty=true;
                } else {
                    int old=k.sector;
                    k.move(e.getX(n),e.getY(n));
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
        for(Key k:keys) k.layout(w,h);
    }
    @Override public void onWindowFocusChanged(boolean focused) {
        super.onWindowFocusChanged(focused);
        if(!focused) release();
    }
    @Override protected void onVisibilityChanged(View v,int visibility) {
        super.onVisibilityChanged(v,visibility);
        if(visibility!=VISIBLE) release();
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

    private void disc(Canvas c,float x,float y,float radius,String label,boolean lit,boolean main) {
        paint.setStyle(Paint.Style.FILL);
        paint.setColor(lit?0xe17f4f15:0xac160f0a);
        c.drawCircle(x,y,radius,paint);
        paint.setStyle(Paint.Style.STROKE);
        paint.setStrokeWidth(Math.max(1f,radius*.053f));
        paint.setColor(lit?0xffffdc79:0xd0cca25e);
        c.drawCircle(x,y,radius*.966f,paint);
        if(main) {
            paint.setStrokeWidth(Math.max(1f,radius*.022f));
            paint.setColor(0x987b5d37);
            c.drawCircle(x,y,radius*.85f,paint);
        }
        paint.setStyle(Paint.Style.FILL);
        paint.setTextSize(radius*(main?.85f:1.05f));
        float width=paint.measureText(label);
        if(width>radius*1.69f) paint.setTextSize(paint.getTextSize()*radius*1.69f/width);
        paint.setColor(lit?0xfffff6d8:0xeef6e4be);
        paint.getFontMetrics(metrics);
        c.drawText(label,x,y-(metrics.ascent+metrics.descent)*.5f,paint);
    }

    @Override protected void onDraw(Canvas c) {
        super.onDraw(c);
        boolean both=keys[0].id>=0 && keys[1].id>=0;
        for(Key k:keys) if(k.id>=0 && k.r>0) {
            float space=Math.min((getWidth()-keys[1].x)/k.r,(keys[1].x-keys[0].x)/k.r-(both?0:1));
            float dist=Math.min(both?1.46f:1.87f,Math.max(.9f,space-.58f))*k.r;
            float small=dist*(both?.25f:.315f);
            for(int i=0;i<ANGLE[k.index].length;i++) {
                double angle=Math.toRadians(ANGLE[k.index][i]);
                float x=k.x+dist*(float)Math.cos(angle),y=k.y-dist*(float)Math.sin(angle);
                boolean lit=k.sector==i;
                paint.setStrokeWidth(k.r*(lit?.10f:.04f));
                paint.setColor(lit?0xffffd06a:0x99957747);
                c.drawLine(k.x,k.y,x,y,paint);
                disc(c,x,y,small,LABEL[k.index][i],lit,false);
            }
        }
        for(Key k:keys) if(k.r>0)
            disc(c,k.x,k.y,k.r,k.index==0?"攻":"R",k.id>=0,true);
    }
}
