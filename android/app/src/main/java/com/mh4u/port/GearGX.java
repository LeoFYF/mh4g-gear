package com.mh4u.port;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.Context;
import android.content.Intent;
import android.net.Uri;
import android.os.Handler;
import android.util.Log;
import android.widget.Toast;
import java.io.*;
import java.nio.charset.StandardCharsets;
import java.nio.file.*;
import java.security.MessageDigest;
import java.util.*;
import java.util.zip.*;

// Only the desktop subtree from the two pinned original archives is installable.
// Use the same order file as the game's MOD panel, including its "unlisted = on" rule.
final class GearGX {
    private static final String TAG="GearGX", PREFIX="GearGX-", OFF="# off: ";
    private static final String[] V={"1.0","1.23.58"};
    private static final String TITLE="000400000011D700";
    private static final String CODE="eb2b6b9c4bc10d2c9ea5b00d05e87a6a5bbad4768298b17c6d24e8f50f6283d5";
    private static final int PICK=74;
    private static final long LIMIT=80L<<20;
    private static native boolean arm(byte[] plugin,int id);
    private static native int status();
    private static volatile int running=-1;
    private static File root(Context c){return new File(SaveFolder.local(c),"load/mods");}
    private static File dir(File root,int id){return new File(root,PREFIX+V[id]);}
    private static boolean on(File root,int id)throws IOException {
        return CodeVariants.enabledMods(root).contains(dir(root,id));
    }
    private static void require(boolean ok,String msg)throws IOException {if(!ok)throw new IOException(msg);}
    private static String digest(File file,long max)throws IOException {
        MessageDigest md;
        try{md=MessageDigest.getInstance("SHA-256");}catch(Exception e){throw new IOException(e);}
        try(InputStream in=new FileInputStream(file)){
            byte[] buf=new byte[65536];
            for(int n;(n=in.read(buf))!=-1;){
                max-=n;require(max>=0,"文件过大");md.update(buf,0,n);
            }
        }
        StringBuilder out=new StringBuilder();
        for(byte b:md.digest())out.append(Integer.toHexString((b&255)+256).substring(1));
        return out.toString();
    }
    private static void copy(InputStream in,File file,long max)throws IOException {
        File parent=file.getParentFile();
        require(parent.isDirectory()||parent.mkdirs(),"无法创建临时目录");
        try(OutputStream out=new FileOutputStream(file)){
            byte[] buf=new byte[65536];
            for(int n;(n=in.read(buf))!=-1;){
                max-=n;require(max>=0,"文件过大，请使用原始 ZIP");out.write(buf,0,n);
            }
        }
    }
    private static void checkTree(File folder,String prefix,Set<String> expected)throws IOException {
        require(!Files.isSymbolicLink(folder.toPath()),"不支持链接目录");
        File[] children=folder.listFiles();
        require(children!=null,"模组目录不可读");
        for(File p:children){
            String rel=prefix+p.getName();
            require(!Files.isSymbolicLink(p.toPath()),"不支持链接文件");
            if(p.isDirectory()){
                boolean match=false;
                for(String name:expected)if(name.startsWith(rel+"/"))match=true;
                require(match,"多余目录 "+rel);checkTree(p,rel+"/",expected);
            }else require(expected.contains(rel),"混入未知文件 "+rel);
        }
    }
    private static void verify(File folder,int id)throws IOException {
        Set<String> expected=new HashSet<>();
        for(String row:GearList.FILES[id])expected.add(row.split(" ")[0]);
        checkTree(folder,"",expected);
        for(String row:GearList.FILES[id]){
            String[] parts=row.split(" ");
            File file=new File(folder,parts[0]);
            long length=Long.parseLong(parts[1]);
            require(file.isFile()&&file.length()==length&&parts[2].equals(digest(file,length)),
                    "切登居 "+V[id]+" 缺失或损坏 · "+parts[0]);
        }
    }
    // Only remove our private staging directory, or a complete verified installation
    // moved away from the live list after an explicit uninstall.
    private static void remove(File p)throws IOException {
        if(!Files.isSymbolicLink(p.toPath())&&p.isDirectory()){
            File[] files=p.listFiles();require(files!=null,"无法清理临时目录");
            for(File child:files)remove(child);
        }
        Files.deleteIfExists(p.toPath());
    }
    private static void order(File root,int id,boolean enabled)throws IOException {
        File file=new File(root,"load_order.txt");
        StringBuilder out=new StringBuilder();
        String name=dir(root,id).getName();
        boolean placed=false;
        if(file.exists())for(String line:Files.readAllLines(file.toPath(),StandardCharsets.UTF_8)){
            String v=line.trim();
            if(v.equals(name)||(v.startsWith(OFF)&&v.substring(OFF.length()).trim().equals(name))){
                if(placed)continue;
                line=(enabled?"":OFF)+name;placed=true;
            }
            out.append(line).append('\n');
        }
        if(!placed)out.append(enabled?"":OFF).append(name).append('\n');
        ImportCenter.atomicText(file,out.toString());
    }
    static synchronized String install(File root,File zip)throws IOException {
        int id=Arrays.asList(GearList.ZIP).indexOf(digest(zip,LIMIT));
        require(id>=0,"此 ZIP 未通过校验。仅支持切登居 v1.0、v1.23 的完整原包");
        File dest=dir(root,id);
        require(!dest.exists(),"该版本已安装");
        require(root.isDirectory()||root.mkdirs(),"无法创建模组目录");
        File temp=Files.createTempDirectory(root.toPath(),".gx-").toFile();
        try(ZipFile archive=new ZipFile(zip)){
            for(String row:GearList.FILES[id]){
                String[] parts=row.split(" ");
                String name=parts[0];
                String base=name.endsWith(".3gx")?"sdmc/luma/plugins/":"load/mods/";
                ZipEntry item=archive.getEntry("Azahar/"+base+TITLE+"/"+name);
                long size=Long.parseLong(parts[1]);
                require(item!=null&&item.getSize()==size,"缺少桌面文件 "+name);
                try(InputStream in=archive.getInputStream(item)){copy(in,new File(temp,name),size);}
            }
            verify(temp,id);
            order(root,id,false);
            Files.move(temp.toPath(),dest.toPath());
        }finally{if(temp.exists())remove(temp);}
        return "已导入切登居 v"+V[id]+"，默认关闭";
    }
    private static void conflicts(File root,int id)throws IOException {
        for(File mod:CodeVariants.enabledMods(root)){
            if(mod.equals(dir(root,id)))continue;
            require(!mod.equals(dir(root,1-id)),"两版使用同一段游戏内存，请先停用 v"+V[1-id]);
            require(!CodeVariants.containsCode(mod),"与代码补丁 "+mod.getName()+" 不兼容，需要原版 1.2 指令");
            for(String row:GearList.FILES[id]){
                String rel=row.split(" ")[0];
                if(!rel.startsWith("romfs/"))continue;
                File file=new File(mod,rel);
                require(!file.isFile()||digest(file,LIMIT).equals(row.split(" ")[2]),
                    mod.getName()+" 同时替换 "+rel+"，请先停用其中一个");
                for(String ext:new String[]{".ips",".bps",".stub"}){
                    File diff=new File(mod,"romfs_ext/"+rel.substring(6)+ext);
                    require(!diff.isFile(),mod.getName()+" 同时修改 "+rel);
                }
            }
        }
    }
    static synchronized String change(File root,int id,boolean enable)throws IOException {
        require(dir(root,id).isDirectory(),"该版本未安装");
        if(enable){verify(dir(root,id),id);conflicts(root,id);}
        order(root,id,enable);
        require(on(root,id)==enable,"加载顺序未保存");
        return (enable?"已启用":"已停用")+" v"+V[id]+"，完全退出后重启游戏生效";
    }
    private static synchronized String off(File root)throws IOException {
        for(int i=0;i<2;i++)if(dir(root,i).exists())order(root,i,false);
        return "已停用全部 3GX，重启生效。保留幻化、存档和其他模组";
    }
    private static synchronized String uninstall(File root,int id)throws IOException {
        require(!on(root,id)&&running!=id,"请先停用并完全退出游戏");
        File dest=dir(root,id);
        File hide=new File(root,".gx-recover-"+UUID.randomUUID());
        boolean valid=true;
        try{verify(dest,id);}catch(IOException ex){valid=false;}
        Files.move(dest.toPath(),hide.toPath());
        if(!valid)return "已移出损坏的版本，原文件保留在 "+hide.getName();
        remove(hide);return "已卸载 v"+V[id];
    }
    private static void toast(Activity a,String msg){
        Toast.makeText(a,msg,Toast.LENGTH_LONG).show();
    }
    private interface Job {String run()throws IOException;}
    private static void work(Activity a,Job job){
        new Thread(()->{
            String text;
            try{text=job.run();}catch(Exception e){text="操作失败 · "+e.getMessage();}
            String result=text;
            Log.i(TAG,result);
            a.runOnUiThread(()->{if(!a.isFinishing()&&!a.isDestroyed())show(a,result);});
        },"GearGX").start();
    }
    static void show(Activity a){show(a,"与幻化、金手指及不同文件的 MOD 可同时使用。仅限离线，切换后请完全退出再启动。");}
    private static void show(Activity a,String message){
        File root=root(a);
        List<String> rows=new ArrayList<>();
        List<Runnable> actions=new ArrayList<>();
        rows.add("导入切登居原包 ZIP");actions.add(()->pick(a));
        try{
            for(int k=1;k>=0;k--){
                final int id=k;
                if(!dir(root,id).exists())continue;
                boolean enabled=on(root,id);
                rows.add((enabled?"已启用　":"已关闭　")+"切登居 v"+V[id]+(enabled?"　· 停用":"　· 启用"));
                actions.add(()->work(a,()->change(root,id,!enabled)));
                if(!enabled){
                    rows.add("卸载 v"+V[id]);
                    actions.add(()->new AlertDialog.Builder(a).setTitle("卸载切登居 v"+V[id]+"？")
                        .setNegativeButton("取消",null).setPositiveButton("卸载",(d,w)->work(a,()->uninstall(root,id))).show());
                }
            }
        }catch(IOException e){message=e.getMessage();}
        rows.add("一键停用全部 3GX");actions.add(()->work(a,()->off(root)));
        android.widget.TextView header=new android.widget.TextView(a);
        header.setText("3GX 管理\n"+message);header.setTextSize(16);
        int p=Look.dp(a,16);header.setPadding(p,p,p,p/2);
        new AlertDialog.Builder(a).setCustomTitle(header).setItems(rows.toArray(new String[0]),(d,w)->actions.get(w).run())
                .setNegativeButton("关闭",null).show();
    }
    private static void pick(Activity a){
        FolderBrowser.openFile(a,"导入 3GX","切登居 v1.0 或 v1.23 完整 ZIP，仅读取 Azahar 分支",
            f->f.getName().toLowerCase(Locale.ROOT).endsWith(".zip"),
            f->work(a,()->install(root(a),f)),()->{
                try{a.startActivityForResult(new Intent(Intent.ACTION_OPEN_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE)
                        .setType("*/*"),PICK);}
                catch(android.content.ActivityNotFoundException e){toast(a,"未找到系统选择器，请使用本机目录");}
            });
    }
    static boolean result(Activity a,int request,int result,Intent data){
        if(request!=PICK)return false;
        if(result==Activity.RESULT_OK&&data!=null&&data.getData()!=null) {
            Uri uri=data.getData();
            work(a,()->{
                File tmp=File.createTempFile("gx-",".zip",a.getCacheDir());
                try{
                    try(InputStream in=a.getContentResolver().openInputStream(uri)){
                        require(in!=null,"读取失败");copy(in,tmp,LIMIT);
                    }
                    return install(root(a),tmp);
                }finally{tmp.delete();}
            });
        }
        return true;
    }
    private static byte[] prepared;
    private static int chosen=-1;
    static synchronized void prepare(Context c)throws IOException {
        chosen=-1;prepared=null;
        File root=root(c);
        for(int id=0;id<2;id++)if(dir(root,id).exists()&&on(root,id)){
            File mod=dir(root,id);
            verify(mod,id);conflicts(root,id);
            require(CODE.equals(digest(new File(c.getFilesDir(),"game/code.bin"),17L<<20)),"3GX 仅支持日版 1.2 匹配的中文数据");
            prepared=Files.readAllBytes(new File(mod,"MH4G.3gx").toPath());
            chosen=id;
            Log.i(TAG,"preflight "+V[id]+" assets="+(GearList.FILES[id].length-1));
            return;
        }
    }
    static void preflight(Context c)throws IOException {
        try{prepare(c);}catch(IOException|SecurityException ex){
            off(root(c));throw new IOException("已停用 3GX · "+ex.getMessage()+"。重试可继续进入游戏",ex);
        }
    }
    static synchronized void launch(Activity a){
        File root=root(a);
        if(!dir(root,0).exists()&&!dir(root,1).exists())return;
        try{
            if(chosen<0||!on(root,chosen))prepare(a);
            if(chosen<0)return;
            require(arm(prepared,chosen),"插件复核未通过");
            running=chosen;
            Handler h=new Handler(a.getMainLooper());
            h.postDelayed(new Runnable(){
                int last=0,wait;
                public void run(){
                    if(a.isFinishing()||a.isDestroyed())return;
                    int state=status();
                    if(state<0||(state==1&&++wait>60)){
                        failed(a,"游戏库未接入 3GX 或指令有冲突");return;
                    }
                    if(state!=last){
                        if(state>3)toast(a,String.format(Locale.ROOT,"3GX 冲突，已拦截金手指写入 %08X，请关闭对应条目",state));
                        if(state==3)toast(a,"切登居 v"+V[running]+" 已进入游戏");
                        last=state;
                    }
                    h.postDelayed(this,700);
                }
            },500);
        }catch(Exception|LinkageError e){failed(a,e.getMessage());}
        finally{prepared=null;chosen=-1;}
    }
    private static void failed(Activity a,String msg){
        try{off(root(a));}catch(IOException ignored){msg+="，请手动停用";}
        Log.e(TAG,"拒绝启动 "+msg);
        toast(a,"3GX 启动失败 · "+msg+"。请检查模组后重启");
        a.finish();
    }
}
