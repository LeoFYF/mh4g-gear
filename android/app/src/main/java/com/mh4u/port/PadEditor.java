package com.mh4u.port;

import android.app.Activity;
import android.app.Dialog;
import android.content.Context;
import android.graphics.*;
import android.hardware.input.InputManager;
import android.text.InputFilter;
import android.view.*;
import android.widget.*;
import java.util.*;
import static com.mh4u.port.TowerPanel.*;

/** Native controller setup overlay. No simulated controller or injected events in the app. */
public final class PadEditor extends View implements InputManager.InputDeviceListener {
    static final String[] SOURCE="A B X Y LB RB LT RT SELECT START LS RS ↑ ↓ ← →".split(" ");
    static final String[] DEST={"A","B","X","Y","L","R","ZL","ZR","SELECT","START","左摇杆","右摇杆","十字键 上","十字键 下","十字键 左","十字键 右"};
    static final int[] ORDER={10,11,12,13,14,15,4,6,0,1,2,3,5,7,9,8};
    static final int[][] POS={{531,214},{576,174},{486,174},{531,132},{197,66},{523,66},{207,21},{513,21},{307,166},{414,166},{184,175},{446,268},{270,234},{270,296},{239,265},{301,265}};
    static final int[] SEQ={0,1,2,3,4,5,6,7,8,9,12,13,14,15,10,11};
    static final int RIM=0xffd8b981, CAP=0xff222225;
    private final Activity a;
    private final Dialog dialog;
    private final Paint p=new Paint(Paint.ANTI_ALIAS_FLAG);
    private final InputManager manager;
    private final Path shell=new Path();
    private int[] map;
    private int target=-1,sequence=-1,drag=-1,sourceStick=-1,listenDevice=-1;
    private boolean changed;
    private String hint="",deviceText;
    private float scale=1,ox,oy;
    private double angle=Double.NaN,turn,arc;
    private long next;
    private int lastAxis=-1;
    private final float[] live=new float[4];
    public static void show(){
        Activity a=org.libsdl.app.SDLActivity.getContext();
        if(a!=null)a.runOnUiThread(()->open(a));
    }
    public static void open(Activity a){
        if(a.isFinishing()||a.isDestroyed())return;
        PadBridge.release();
        new PadEditor(a).start();
    }
    private PadEditor(Activity context){
        super(context);a=context;manager=(InputManager)a.getSystemService(Context.INPUT_SERVICE);
        map=PadBridge.read(a);dialog=dialog(a);
        shell.moveTo(245,82);shell.lineTo(475,82);shell.quadTo(557,90,585,124);
        shell.cubicTo(638,203,717,432,687,493);shell.cubicTo(669,537,627,558,598,519);
        shell.lineTo(528,413);shell.quadTo(513,389,464,388);shell.lineTo(256,388);
        shell.quadTo(207,389,192,413);shell.lineTo(122,519);shell.cubicTo(93,558,51,537,33,493);
        shell.cubicTo(3,432,82,203,135,124);shell.quadTo(163,90,245,82);shell.close();
        setFocusableInTouchMode(true);
        setContentDescription("映射手柄按键，点选图中按键或两侧列表，底部可调左右摇杆死区");
    }
    private void start(){
        dialog.setOnKeyListener((d,k,e)->{
            if(k==KeyEvent.KEYCODE_BACK){if(e.getAction()==KeyEvent.ACTION_UP)exit();return true;}
            int n=PadBridge.key(e);
            if(n>=0&&accept(e.getDevice())){
                if(target>=0)input(n,e.getDeviceId());
                else if(n==1)exit();
                else if(n==9)apply();
                else{hint="检测到 "+SOURCE[n]+"　·　点选要设置的按键";invalidate();}
                return true;
            }
            return e.isFromSource(InputDevice.SOURCE_GAMEPAD);
        });
        dialog.setOnDismissListener(d->{manager.unregisterInputDeviceListener(this);PadBridge.release();});
        dialog.setContentView(this);dialog.show();
        dialog.getWindow().setLayout(MATCH,MATCH);
        manager.registerInputDeviceListener(this,null);devices();requestFocus();
    }
    private boolean accept(InputDevice d){
        String s=PadBridge.selected(a);
        return d!=null&&(s==null||s.isEmpty()||s.equals(d.getDescriptor()));
    }
    private List<InputDevice> pads(){
        List<InputDevice> ds=new ArrayList<>();
        for(int id:InputDevice.getDeviceIds()){
            InputDevice d=InputDevice.getDevice(id);
            if(d!=null&&!d.isVirtual()&&(d.supportsSource(InputDevice.SOURCE_GAMEPAD)||d.supportsSource(InputDevice.SOURCE_JOYSTICK)))ds.add(d);
        }
        return ds;
    }
    private void devices(){
        List<InputDevice> ds=pads();deviceText="未连接手柄  ▾";
        for(int i=0;i<ds.size();i++)if(accept(ds.get(i))){deviceText="手柄 "+(i+1)+"　已连接  ▾";break;}
        invalidate();
    }
    public void onInputDeviceAdded(int id){devices();}
    public void onInputDeviceChanged(int id){devices();}
    public void onInputDeviceRemoved(int id){
        if(id==listenDevice||pads().isEmpty()){cancel("手柄已断开，请重新连接");Arrays.fill(live,0);}
        devices();
    }
    private void say(String s){hint=s;invalidate();}
    private void exit(){
        if(target>=0){cancel("已取消映射");return;}
        if(!changed){dialog.dismiss();return;}
        TowerPanel.show(a,"保存更改",null,"是否保存当前手柄映射和摇杆死区？","放弃更改",dialog::dismiss,"保存",()->{if(apply())dialog.dismiss();});
    }
    private boolean apply(){
        boolean ok=PadBridge.apply(a,map);
        if(ok)changed=false;
        say(ok?"手柄设置已保存":"未能保存，请重试");return ok;
    }
    private void cancel(String msg){
        target=sequence=sourceStick=listenDevice=-1;turn=arc=0;angle=Double.NaN;say(msg);
    }
    private void listen(int n,int step){
        cancel("");target=n;sequence=step;next=android.os.SystemClock.uptimeMillis()+130;
        hint=pads().isEmpty()?"等待连接手柄　·　点右上方取消映射":"请操作对应的手柄按键";invalidate();
    }
    private void input(int src,int id){
        if(target<0||android.os.SystemClock.uptimeMillis()<next||listenDevice>=0&&listenDevice!=id)return;
        if(stick(target)){
            if(turn<4*Math.PI||src!=10+sourceStick){say("请先沿外圈转两圈，再按下同一个摇杆");return;}
        }else if(stick(src)){say("摇杆请在左侧单独校准");return;}
        int dest=target,step=sequence,other=0;
        while(other<16&&map[other]!=src)other++;
        if(other==16)return;
        int swap=other;
        Runnable set=()->{
            map[swap]=map[dest];map[dest]=src;changed=true;
            if(step>=0&&step+1<SEQ.length)listen(SEQ[step+1],step+1);
            else cancel(step<0?DEST[dest]+"　→　"+SOURCE[src]+"　·　点击保存生效":"映射完成　·　点击保存生效");
        };
        if(dest!=other&&step<0){
            cancel("尚未交换");
            TowerPanel.show(a,"交换按键",null,SOURCE[src]+" 已用于「"+DEST[other]+"」。是否交换这两个按键？","返回",null,"交换",set);
        }else set.run();
    }
    static boolean stick(int n){return n==10||n==11;}
    public boolean onGenericMotionEvent(MotionEvent e){
        if(!e.isFromSource(InputDevice.SOURCE_CLASS_JOYSTICK)||!accept(e.getDevice()))return super.onGenericMotionEvent(e);
        float[] xy=PadBridge.sticks(e);System.arraycopy(xy,0,live,0,4);
        int n=PadBridge.motion(e);
        if(stick(target)&&turn<4*Math.PI&&(listenDevice<0||listenDevice==e.getDeviceId())){
            for(int i=0;i<2;i++){
                if(sourceStick>=0&&sourceStick!=i)continue;
                float x=xy[i*2],y=xy[i*2+1];
                if(Math.hypot(x,y)<.58){if(sourceStick==i){angle=Double.NaN;arc=0;turn=Math.floor(turn/(2*Math.PI))*2*Math.PI;}continue;}
                sourceStick=i;listenDevice=e.getDeviceId();double now=Math.atan2(y,x);
                if(!Double.isNaN(angle)){
                    double delta=Math.atan2(Math.sin(now-angle),Math.cos(now-angle));
                    // Count winding, not path length. Rocking back and forth cannot qualify.
                    double circle=2*Math.PI, complete=Math.floor(turn/circle)*circle;
                    arc=Math.abs(delta)<1.45?arc+delta:0;
                    if(Math.abs(arc)>=circle-.035){complete+=circle;arc=0;}
                    turn=complete+Math.abs(arc);
                }
                angle=now;
            }
            hint=turn>=4*Math.PI?"现在按下 "+SOURCE[10+sourceStick]:"沿外圈连续转动两整圈";
        }else if(n>=0&&n!=lastAxis&&target>=0)input(n,e.getDeviceId());
        lastAxis=n;invalidate();return true;
    }
    private void choose(String title,List<String> labels,java.util.function.IntConsumer action){
        Dialog d=dialog(a);LinearLayout box=line(a,true);box.setBackground(frame());int u=px(a,11);
        box.setPadding(u,u,u,u);LinearLayout top=line(a,false);
        top.addView(label(a,"  "+title,GOLD,px(a,18)),new LinearLayout.LayoutParams(0,MATCH,1));
        top.addView(button(a,"×",u*2,false,d::dismiss),u*4,u*4);box.addView(top,MATCH,WRAP);
        LinearLayout col=line(a,true);
        for(int i=0;i<labels.size();i++){
            final int idx=i;TextView item=button(a,labels.get(i),px(a,15),false,()->{d.dismiss();action.accept(idx);});
            col.addView(item,MATCH,Math.max(px(a,44),height(a)/10));
        }
        ScrollView v=new ScrollView(a);v.addView(col,MATCH,WRAP);
        box.addView(v,MATCH,Math.min(height(a)*2/3,labels.size()*Math.max(px(a,44),height(a)/10)));
        d.setContentView(box);d.show();d.getWindow().setLayout(Math.min(width(a)-px(a,28),Math.max(width(a)/2,px(a,310))),WRAP);
    }
    private void profiles(){
        String[] names=PadBridge.names(a);List<String> items=new ArrayList<>(Arrays.asList(names));
        items.add("停用映射，使用原有设置");
        choose("手柄方案",items,i->{
            Runnable commit=()->{
                boolean ok=i==names.length?PadBridge.disable(a):PadBridge.load(a,names[i]);
                if(ok){map=PadBridge.read(a);changed=false;}
                say(!ok?"切换失败":i==names.length?"已停用自定义映射":"已切换到 "+names[i]);
            };
            if(changed)TowerPanel.show(a,"切换方案",null,"未保存的更改将丢失。","返回",null,"继续",commit);else commit.run();
        });
    }
    private void name(){
        Dialog d=dialog(a);LinearLayout body=line(a,true);int u=px(a,15);
        body.setPadding(u,u,u,u);body.setBackground(frame());
        body.addView(label(a,"保存手柄方案",GOLD,u*5/4));
        EditText et=new EditText(a);et.setTextColor(INK);et.setSingleLine(true);
        et.setBackground(fill(0xff241611,0xff1d110f,0xffa87d40));
        et.setHighlightColor(0xff986522);et.setPadding(u,u/2,u,u/2);et.setMinHeight(px(a,44));
        et.setFilters(new InputFilter[]{new InputFilter.LengthFilter(16)});
        et.setText("方案 "+PadBridge.names(a).length);et.selectAll();body.addView(et,MATCH,WRAP);
        LinearLayout buttons=line(a,false);
        buttons.addView(button(a,"取消",u,false,d::dismiss),new LinearLayout.LayoutParams(0,WRAP,1));
        buttons.addView(button(a,"保存方案",u,true,()->{
            String s=et.getText().toString().trim();
            Runnable write=()->{if(PadBridge.save(a,s,map)){d.dismiss();changed=false;say("已保存并启用 "+s);}else et.setError("请输入有效的新方案名");};
            if(Arrays.asList(PadBridge.names(a)).contains(s)&&!s.equals("默认方案"))
                TowerPanel.show(a,"覆盖方案",null,"要覆盖「"+s+"」吗？","返回",null,"覆盖",write);
            else write.run();
        }),new LinearLayout.LayoutParams(0,WRAP,1));
        body.addView(buttons,MATCH,WRAP);d.setContentView(body);d.show();d.getWindow().setLayout(Math.min(width(a)-u*2,Math.max(width(a)/2,u*21)),WRAP);
    }
    private void pickDevice(){
        List<InputDevice> devices=pads();List<String> labels=new ArrayList<>();labels.add("所有已连接手柄");
        for(InputDevice d:devices)labels.add(d.getName());
        choose("选择设备",labels,i->{if(!PadBridge.select(a,i==0?"":devices.get(i-1).getDescriptor()))say("未能保存设备");devices();});
    }
    private void box(float x,float y,float w,float h,int color,int rim,float radius){
        p.setStyle(Paint.Style.FILL);p.setColor(color);canvas.drawRoundRect(x,y,x+w,y+h,radius,radius,p);
        if(rim!=0){p.setStyle(Paint.Style.STROKE);p.setStrokeWidth(1.5f);p.setColor(rim);canvas.drawRoundRect(x,y,x+w,y+h,radius,radius,p);}
    }
    private void txt(String text,float x,float y,float size,int color,float max){
        p.setStyle(Paint.Style.FILL);p.setColor(color);p.setTextSize(size);p.setTextAlign(Paint.Align.CENTER);
        if(p.measureText(text)>max)p.setTextSize(size*max/p.measureText(text));
        canvas.drawText(text,x,y-(p.ascent()+p.descent())/2,p);
    }
    private void plaque(String text,int x,int y,int w,int h,boolean gold){
        box(x,y,w,h,gold?0xff925d1b:DARK,gold?GOLD:0xffb6924b,4);
        txt(text,x+w*.5f,y+h*.5f,18,INK,w-12);
    }
    private void circle(float x,float y,float r,int color){
        box(x-r,y-r,r*2,r*2,color,RIM,r);
    }
    private Canvas canvas;
    protected void onDraw(Canvas c){
        super.onDraw(c);
        canvas=c;scale=Math.min(getWidth()/1280f,getHeight()/720f);
        ox=(getWidth()-1280*scale)/2;oy=(getHeight()-720*scale)/2;
        c.drawColor(0xff0d0908);c.save();c.translate(ox,oy);c.scale(scale,scale);
        box(30,17,1220,686,0xff301918,EDGE,0);box(30,20,1220,78,0xff49221f,0,0);
        for(int y:new int[]{17,97,697}){box(30,y,1220,4,0xffac2119,0,0);box(30,y+4,1220,2,0xff728034,0,0);}
        for(int x:new int[]{30,1250})for(int y:new int[]{18,700})box(x-5,y-5,11,11,DARK,GOLD,0);
        plaque("〈",47,31,64,56,false);txt("设置  ◆",173,59,21,GOLD,100);txt("映射手柄按键",305,59,20,INK,160);
        plaque("保存",1020,31,122,56,changed);plaque("×",1160,31,68,56,false);
        plaque(deviceText,64,116,181,47,false);
        String current=PadBridge.active(a);
        String shown=changed?"未保存":!PadBridge.enabled(a)?"原有设置":
            Arrays.equals(map,PadBridge.preset(a,current))?current:"自定义";
        plaque(shown+"  ▾",264,116,185,47,false);
        plaque("保存方案",464,116,130,47,false);plaque("恢复默认",724,116,140,47,false);
        plaque("一键感应映射",880,116,163,47,target<0);
        plaque(target<0?"逐键映射":"取消映射",1059,116,155,47,target>=0);
        for(int side=0;side<2;side++){
            int x=side==0?64:964;
            txt(side==0?"移动与方向":"动作与系统",x+57,192,18,GOLD,150);
            box(x,211,250,2,0xffdca84e,0,0);
            for(int j=0;j<8;j++){
                int n=ORDER[side*8+j],y=216+j*44;
                box(x,y,250,43,n==target?0xff916218:0xff261412,0,0);box(x,y+43,250,1,0xff775136,0,0);
                txt(DEST[n],x+52,y+21,17,INK,98);
                String id=SOURCE[map[n]];
                if(stick(n))id=(map[n]==10?"轴 0/1 · ":"轴 2/3 · ")+id;
                txt(id,x+189,y+21,17,GOLD,108);
            }
        }
        if(stick(target)){
            box(389,187,502,352,DARK,EDGE,3);
            boolean done=turn>=4*Math.PI;
            txt(DEST[target]+"　/　1 旋转　→　2 按下",640,220,20,GOLD,470);
            txt(done?"按下刚刚转动的摇杆":"沿外圈连续转动两整圈",640,260,22,INK,470);
            circle(640,383,92,0xff492a1b);circle(640,383,51,CAP);
            p.setStyle(Paint.Style.STROKE);p.setStrokeWidth(7);p.setColor(GOLD);
            canvas.drawArc(548,291,732,475,-90,(float)Math.min(360,turn*90/Math.PI),false,p);
            txt(done?SOURCE[sourceStick+10]:(int)(turn*25/Math.PI)+"%",640,383,23,INK,98);
            txt(String.format(Locale.ROOT,"%.2f / 2 圈",Math.min(2,turn/(Math.PI*2))),640,510,18,GOLD,420);
        }else{
            c.save();c.translate(399,180);c.scale(.67f,.67f);
            p.setColor(0xff303033);p.setStyle(Paint.Style.FILL);c.drawPath(shell,p);
            p.setStyle(Paint.Style.STROKE);p.setStrokeWidth(3);p.setColor(RIM);c.drawPath(shell,p);
            c.save();c.rotate(45,270,265);box(222,217,96,96,CAP,RIM,14);c.restore();
            for(int i=0;i<16;i++){
                int x=POS[i][0],y=POS[i][1],ink=target==i?0xffb67a26:CAP;
                if(stick(i)){
                    circle(x,y,58,ink);int axis=(map[i]-10)*2;
                    if(axis>=0&&axis<4){x+=15*live[axis];y+=15*live[axis+1];}
                    circle(x,y,38,ink);
                }else if(i<4)circle(x,y,23,ink);
                else {
                    int half=i>=12?15:i<=5?53:i==8?47:41;
                    box(x-half,y-17,half*2,34,ink,RIM,9);
                }
                txt(SOURCE[i],x,y,i==8||i==9?18:21,INK,i>=8&&i<=9?74:38);
            }
            c.restore();
            if(target>=0){
                box(451,446,378,57,0xff231612,EDGE,4);
                txt("请按下「"+DEST[target]+"」对应的按键",640,474,20,GOLD,350);
            }
        }
        txt(hint.isEmpty()?"点击按键改绑　·　点击摇杆转两圈并按下":hint,640,563,16,GOLD,600);
        box(64,589,1150,1,EDGE,0,0);
        for(int i=0;i<2;i++){
            int x=64+i*612;
            txt(i==0?"左摇杆死区":"右摇杆死区",x+56,625,18,INK,110);
            box(x+135,623,335,5,0xffccb9a0,0,0);
            float v=335*map[16+i]/50f;
            box(x+135,623,v,5,GOLD,0,0);circle(x+135+v,625,10,GOLD);
            txt(map[16+i]+"%",x+510,625,19,GOLD,60);
        }
        box(49,658,1180,1,0xff603e2d,0,0);
        txt(changed?"尚未保存":PadBridge.enabled(a)?"自定义映射已启用":"沿用原有设置",174,678,16,GOLD,225);
        txt(target<0?"点击选择　　返回上一级　　保存更改":"取消映射可退出本次录入",1041,678,16,MUTED,360);
        c.restore();canvas=null;
    }
    private void adjust(float x){
        int i=16+drag;
        int v=Math.max(0,Math.min(50,Math.round((x-199-612*drag)*50/335)));
        if(map[i]!=v){map[i]=v;changed=true;invalidate();}
    }
    public boolean onTouchEvent(MotionEvent e){
        float x=(e.getX()-ox)/scale,y=(e.getY()-oy)/scale;
        switch(e.getActionMasked()){
        case MotionEvent.ACTION_DOWN:
            if(target<0&&y>=591&&y<658){
                int id=x>=640?1:0;
                if(Math.abs(x-366-612*id)<192){drag=id;adjust(x);}
            }
            return true;
        case MotionEvent.ACTION_MOVE: if(drag>=0)adjust(x);return true;
        case MotionEvent.ACTION_CANCEL:drag=-1;return true;
        case MotionEvent.ACTION_UP:
            if(drag>=0){adjust(x);drag=-1;return true;}
            performClick();
            if(y<101){if(x<130||x>1150)exit();else if(x>=1010&&target<0)apply();return true;}
            if(target>=0){if(y<176&&x>1046)cancel("已取消映射");return true;}
            if(y<176){
                if(x<252)pickDevice();
                else if(x<458)profiles();
                else if(x<600)name();
                else if(x>714&&x<873)TowerPanel.show(a,"恢复默认",null,"恢复标准按键与左右摇杆死区。已保存的方案会保留。","返回",null,"恢复默认",()->{map=PadBridge.preset(a,"默认方案");changed=true;say("点击保存生效");});
                else if(x>=873&&x<1051)autoMap();
                else if(x>=1051)listen(SEQ[0],0);
                return true;
            }
            if(y>=216&&y<568&&(x>=56&&x<=324||x>=955&&x<=1225)){
                listen(ORDER[(int)((y-216)/44)+(x>640?8:0)],-1);return true;
            }
            float sx=(x-399)/.67f,sy=(y-180)/.67f;
            int n=-1;double best=1.1;
            for(int i=0;i<16;i++){
                double dx=(sx-POS[i][0])/(stick(i)?61:i>=12?20:i<4?32:53);
                double dy=(sy-POS[i][1])/(stick(i)?61:i>=12?20:i<4?32:27);
                double v=dx*dx+dy*dy;if(v<best){n=i;best=v;}
            }
            if(n>=0)listen(n,-1);return true;
        default:return true;
        }
    }
    private void autoMap(){
        for(InputDevice d:pads())if(accept(d)){
            if(!d.supportsSource(InputDevice.SOURCE_GAMEPAD)||d.getMotionRange(MotionEvent.AXIS_X)==null){
                say("未识别到标准布局，请使用逐键映射");return;
            }
            for(int i=0;i<16;i++)map[i]=i;
            changed=true;say("已识别标准手柄布局　·　点击保存生效");return;
        }
        say("请先连接手柄，再使用一键感应映射");
    }
    public boolean performClick(){super.performClick();return true;}
}
