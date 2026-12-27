package com.mh4u.port;

import android.app.Activity;
import android.database.Cursor;
import android.provider.DocumentsContract;
import android.provider.OpenableColumns;
import android.widget.*;
import android.content.Context;
import android.content.Intent;
import android.net.Uri;
import android.os.Handler;
import android.util.Log;
import java.io.*;
import java.nio.charset.StandardCharsets;
import java.nio.file.*;
import java.security.MessageDigest;
import java.util.*;
import java.util.zip.*;

// For 3GX only the desktop subtree from the two pinned original archives is installable.
// Use the same order file as the game's MOD panel, including its "unlisted = on" rule.
public final class GearGX {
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
                    "3GX "+V[id]+" 缺失或损坏 · "+parts[0]);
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
        return install(root,zip,zip.getName());
    }
    private static String install(File root,File zip,String sourceLabel)throws IOException {
        int id=Arrays.asList(GearList.ZIP).indexOf(digest(zip,LIMIT));
        require(id>=0,"仅支持已适配且通过校验的原始 3GX 压缩包");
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
            File created=initialLabel(dest,id,sourceLabel);
            try{
                order(root,id,false);
                Files.move(temp.toPath(),dest.toPath());
            }catch(IOException|RuntimeException failure){
                if(created!=null)try{Files.deleteIfExists(created.toPath());}
                catch(IOException cleanup){failure.addSuppressed(cleanup);}
                throw failure;
            }
        }finally{if(temp.exists())remove(temp);}
        return "已导入 3GX v"+V[id]+"，默认关闭";
    }
    // Use only the selected ZIP's display stem, never its staging path. The
    // adapter ID and version still come exclusively from the verified digest.
    private static File initialLabel(File dest,int id,String source)throws IOException {
        if(source==null||!source.toLowerCase(Locale.ROOT).endsWith(".zip"))return null;
        String stem=source.substring(0,source.length()-4).trim();
        try{key(stem,V[id]);}catch(IOException invalidName){return null;}
        File label=new Entry(dest,false,false).labelFile();
        if(label.exists())return null; // Existing metadata is authoritative.
        Files.createDirectories(label.toPath().getParent());
        Path tmp=Files.createTempFile(label.toPath().getParent(),"name-",".part");
        try{
            Files.write(tmp,(stem+"\n"+V[id]+"\n").getBytes(StandardCharsets.UTF_8));
            Files.move(tmp,label.toPath()); // Never replace a pre-existing alias.
            return label;
        }finally{Files.deleteIfExists(tmp);}
    }
    private static void conflicts(File root,int id)throws IOException {
        for(File mod:CodeVariants.enabledMods(root)){
            if(mod.equals(dir(root,id)))continue;
            require(!mod.equals(dir(root,1-id)),"两版使用同一段游戏内存，请先停用 v"+V[1-id]);
            conflictWith(mod,id);
        }
    }
    private static void conflictWith(File mod,int id)throws IOException {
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
    static synchronized String change(File root,int id,boolean enable)throws IOException {
        require(dir(root,id).isDirectory(),"该版本未安装");
        if(enable){verify(dir(root,id),id);conflicts(root,id);}
        order(root,id,enable);
        require(on(root,id)==enable,"加载顺序未保存");
        return (enable?"已启用":"已停用")+" v"+V[id]+"，完全退出后重启游戏生效";
    }
    private static synchronized String off(File root)throws IOException {
        for(int i=0;i<2;i++)if(dir(root,i).exists())order(root,i,false);
        return "已停用 3GX，重启后生效";
    }
    private static void toast(Activity a,String msg){
        Toast.makeText(a,msg,Toast.LENGTH_LONG).show();
    }


    // The two launch adapters still own their immutable package IDs. The manager uses
    // the same folder list and load_order.txt as CodeVariants and mh4n::mods::List.
    private static final int LIST=72, ADD=73, TREE=75;
    private static final String UPDATE="0004000E0011D700";
    private static final String UNSUPPORTED="3GX 仅支持已适配、校验通过的完整原始 ZIP。其他插件和独立 .3gx 暂不支持。";
    private static final String RESTART="请先在游戏内保存进度，完全退出再启动";
    private static final String ALIAS=".gear-display-v1";
    private static final String GX_FAMILY="3GX · 已适配插件";
    private static final String BUILD_NOTE="代码改动需要匹配的游戏库。请先导出存档备份，在「游戏文件 → 游戏库」检查匹配或按已启用模组重新构建，再保存进度并完全退出重启。构建或启动失败时请先停用最近改动的代码模组，恢复匹配的库。";
    private static final String[] TOP={"data","eng","fre","ger","ita","spa","jpn"};
    private static final long MAX_ARCHIVE=2L<<30;
    private static final int MAX_FILES=32768,MAX_DEPTH=24;
    private static final java.util.regex.Pattern VERSION=java.util.regex.Pattern.compile(
            "^(.+) \\[版本 ([^\\[\\]]+)\\]$");

    static final class Entry {
        final File file;
        final String key, family;
        String name, version;
        boolean invalidLabel;
        final int adapter;
        final boolean code, synced;
        boolean enabled;
        Entry(File f,boolean fromGame,boolean on){
            file=f;key=f.getName();synced=fromGame;enabled=on;
            code=CodeVariants.containsCode(f);
            adapter=Arrays.asList(V).indexOf(key.startsWith(PREFIX)?key.substring(PREFIX.length()):"");
            java.util.regex.Matcher marker=VERSION.matcher(key);
            if(adapter>=0){
                name=key;version=V[adapter];
            }else if(marker.matches()){
                name=marker.group(1);version=marker.group(2);
            }else{
                // Existing directories have no authoritative version field.
                name=key;version="未标注";
            }
            family=adapter>=0?GX_FAMILY:name; // Stable adapter group, independent of display names.
        }
        boolean editable(){return !synced&&!title(key)&&(adapter>=0||code||hasResources(file));}
        // Ordinary labels remain in their original folder. Adapter directories must
        // contain EXACTLY the verified manifest, so key their sidecars by approved ZIP.
        File labelFile()throws IOException {
            if(adapter<0)return new File(file,ALIAS);
            File meta=new File(file.getParentFile(),ALIAS);
            require(!Files.isSymbolicLink(meta.toPath())&&(!meta.exists()||meta.isDirectory()),"模组显示信息目录无效");
            File label=new File(meta,GearList.ZIP[adapter]+".txt");
            require(!Files.isSymbolicLink(label.toPath())&&(!label.exists()||label.isFile()),"插件显示信息文件无效");
            return label;
        }
        String identity(){
            return "真实适配版本　v"+V[adapter]+"\n原包校验标识　SHA-256 "+GearList.ZIP[adapter];
        }
        void readLabel(){
            if(!editable())return;
            try{
                File label=labelFile();
                List<String> fields=lines(label.getParentFile(),label.getName());
                if(fields.isEmpty())return;
                require(fields.size()==2&&!fields.get(1).trim().isEmpty(),"显示信息损坏");
                GearGX.checkLabel(this,fields.get(0),fields.get(1));
                // Older version-only edits persisted the old generic placeholder.
                name=adapter>=0&&GX_FAMILY.equals(fields.get(0))?key:fields.get(0);
                version=fields.get(1);
            }catch(IOException|SecurityException bad){invalidLabel=true;}
        }
        boolean sameFamily(Entry b){
            return adapter>=0?b.adapter>=0:b.adapter<0&&family.equals(b.family)&&type().equals(b.type());
        }
        String type(){
            if(adapter>=0)return "3GX";
            if(code)return "代码";
            return hasResources(file)?"资源":"未识别";
        }
        String label(){return name+"　"+version;}
    }
    static boolean hasResources(File f){
        return new File(f,"romfs").isDirectory()||new File(f,"romfs_ext").isDirectory();
    }
    private static boolean title(String s){return s.matches("(?i)[a-f0-9]{16}");}
    private static boolean own(String s){return TITLE.equalsIgnoreCase(s)||UPDATE.equalsIgnoreCase(s);}
    private static String orderKey(String s){
        String t=s.trim();return t.startsWith(OFF)?t.substring(OFF.length()).trim():t.startsWith("#")?"":t;
    }
    private static List<String> lines(File root,String key)throws IOException {
        File f=new File(root,key);
        require(!Files.isSymbolicLink(f.toPath()),"不支持链接文件");
        if(!f.exists())return Collections.emptyList();
        require(f.isFile()&&f.length()<=(4L<<20),"无法读取 "+key);
        return Files.readAllLines(f.toPath(),StandardCharsets.UTF_8);
    }
    private static Set<String> synced(File root)throws IOException {
        Set<String> names=new HashSet<>();
        for(String s:lines(root,".from_game_folder")){
            String k=s.split("\t",2)[0].trim();if(!k.isEmpty())names.add(k);
        }
        return names;
    }
    private static void safeRoot(File root)throws IOException {
        require(!Files.isSymbolicLink(root.toPath())&&!Files.isSymbolicLink(root.getParentFile().toPath()),"不支持链接目录");
        require(root.isDirectory()||root.mkdirs(),"无法创建模组目录");
        lines(root,"load_order.txt");
    }
    private static File[] listFiles(File f)throws IOException {
        File[] a=f.listFiles();
        require(a!=null,"目录不可读 · "+f.getName());
        return a;
    }
    // The native list resolves first occurrence, then unlisted folders in UTF-8 order.
    static synchronized List<Entry> catalog(File root)throws IOException {
        safeRoot(root);
        Set<String> fromGame=synced(root);
        Set<File> active=new LinkedHashSet<>(CodeVariants.enabledMods(root));
        Map<String,Entry> all=new HashMap<>();
        for(File f:listFiles(root)){
            String key=f.getName();
            if(key.startsWith(".")||key.startsWith("_")||(title(key)&&!TITLE.equalsIgnoreCase(key)))continue;
            if(!f.isDirectory()||Files.isSymbolicLink(f.toPath()))continue;
            require(!key.startsWith("#")&&!key.matches("(?s).*[\\x00-\\x1F].*")&&key.equals(key.trim()),"模组目录名无效，请先重命名");
            Entry item=new Entry(f,fromGame.contains(key),active.contains(f));
            item.readLabel();
            all.put(key,item);
        }
        List<Entry> out=new ArrayList<>();
        for(String s:lines(root,"load_order.txt")){
            Entry e=all.remove(orderKey(s));
            if(e!=null)out.add(e);
        }
        for(File f:active){
            Entry e=all.remove(f.getName());
            if(e!=null)out.add(e);
        }
        require(all.isEmpty(),"模组列表在扫描中变动，请刷新");
        return out;
    }
    static Entry find(List<Entry> items,String key)throws IOException {
        for(Entry e:items)if(key.equals(e.key))return e;
        throw new IOException("模组已变更，请重新扫描");
    }
    private static void persist(File root,List<Entry> entries)throws IOException {
        Set<String> keys=new HashSet<>();
        for(Entry e:entries)keys.add(e.key);
        StringBuilder buffer=new StringBuilder();
        for(String s:lines(root,"load_order.txt"))
            if(!keys.contains(orderKey(s)))buffer.append(s).append('\n');
        for(Entry e:entries)buffer.append(e.enabled?"":OFF).append(e.key).append('\n');
        ImportCenter.atomicText(new File(root,"load_order.txt"),buffer.toString());
    }
    static synchronized void move(File root,String key,int direction)throws IOException {
        List<Entry> items=catalog(root);
        int a=items.indexOf(find(items,key)),b=a+direction;
        require(b>=0&&b<items.size()&&Math.abs(direction)==1,"已经到达边界");
        Collections.swap(items,a,b);
        persist(root,items);
    }

    private static void noPlugin(String name)throws IOException {
        require(!name.toLowerCase(Locale.ROOT).endsWith(".3gx"),UNSUPPORTED);
    }
    private static void count(int[] n,int depth)throws IOException {
        require(depth<=MAX_DEPTH&&++n[0]<=MAX_FILES,"文件数或目录深度超出限制");
    }
    // Match the LayeredFS destination, including .stub/.ips/.bps for romfs_ext.
    private static void index(File dir,String path,int depth,int[] n,Set<String> targets)throws IOException {
        for(File f:listFiles(dir)){
            count(n,depth);
            require(!Files.isSymbolicLink(f.toPath()),"模组含有链接");
            String rel=path+f.getName();
            if(f.isDirectory()){index(f,rel+"/",depth+1,n,targets);continue;}
            require(f.isFile(),"模组文件不可读取");
            noPlugin(rel);
            // Check every possible code patch, including one hidden behind a higher-priority alternative.
            boolean code=rel.equals("code.ips")||rel.equals("code.bps")||
                    rel.equals("exefs/code.ips")||rel.equals("exefs/code.bps");
            if(code||rel.startsWith("romfs_ext/")&&(rel.endsWith(".ips")||rel.endsWith(".bps")))
                validatePatch(f,rel,code);
            if(rel.startsWith("romfs/"))targets.add(rel.substring(6));
            else if(rel.startsWith("romfs_ext/")&&rel.matches(".*\\.(ips|bps|stub)$"))
                targets.add(rel.substring(10,rel.lastIndexOf('.')));
        }
    }
    private static Set<String> targets(Entry e)throws IOException {
        Set<String> set=new HashSet<>();
        if(e.adapter>=0){
            verify(e.file,e.adapter);
            for(String line:GearList.FILES[e.adapter])if(line.startsWith("romfs/"))set.add(line.split(" ")[0].substring(6));
        }else index(e.file,"",1,new int[]{0},set);
        return set;
    }
    private static File codeFile(File dir){
        for(String f:new String[]{"exefs/code.ips","exefs/code.bps","code.ips","code.bps"})
            if(new File(dir,f).isFile())return new File(dir,f);
        return null;
    }
    // The loader has the original image (including BSS) at launch. Here we can
    // verify the entire patch, its commands and any output known without that image.
    private static final class Bps {
        final CRC32 patch=new CRC32(),literal=new CRC32();
        final DataInputStream in;
        final byte[] scratch=new byte[32768];
        long remaining;
        Bps(InputStream source,long length){
            in=new DataInputStream(new CheckedInputStream(source,patch));
            remaining=length-4-12;
        }
        long number()throws IOException {
            long value=0,scale=1;
            for(int i=0;i<5;i++){
                require(remaining>0,"BPS 数值不完整");
                remaining--;
                int b=in.readUnsignedByte();
                value+=(b&127)*scale;
                require(value<=0xffffffffL,"BPS 数值溢出");
                if((b&128)!=0)return value;
                scale<<=7;
                value+=scale;
            }
            throw new IOException("BPS 数值编码无效");
        }
        long crc()throws IOException{return Integer.reverseBytes(in.readInt())&0xffffffffL;}
        void check()throws IOException {
            require(remaining>=3&&in.readInt()==0x42505331,"BPS 文件头无效或内容不完整");
            long src=number(),dst=number();
            require(src<=MAX_ARCHIVE&&dst<=MAX_ARCHIVE,"BPS 声明的文件过大");
            require(number()==0,"当前游戏库不支持含元数据的 BPS");
            long done=0,sourceOffset=0,targetOffset=0;
            boolean allLiteral=true,identity=src==dst;
            while(remaining>0){
                long op=number(),length=(op>>>2)+1;
                int type=(int)(op&3);
                require(length<=dst-done,"BPS 写入超出目标大小");
                if(type!=1)allLiteral=false;
                if(type!=0)identity=false;
                if(type==0){
                    require(done+length<=src,"BPS 源文件读取超出范围");
                }else if(type==1){
                    require(length<=remaining,"BPS 补丁数据不完整");
                    remaining-=length;
                    for(long n=length;n>0;){
                        int size=(int)Math.min(scratch.length,n);
                        in.readFully(scratch,0,size);
                        if(allLiteral)literal.update(scratch,0,size);
                        n-=size;
                    }
                }else{
                    long distance=number();
                    long delta=(distance&1)==0?distance>>>1:-(distance>>>1);
                    if(type==2){
                        sourceOffset+=delta;
                        require(sourceOffset>=0&&sourceOffset+length<=src,"BPS 源文件复制超出范围");
                        sourceOffset+=length;
                    }else{
                        targetOffset+=delta;
                        // Overlap is legal: target copies advance a byte at a time.
                        require(targetOffset>=0&&targetOffset<done,"BPS 引用了尚未输出的内容");
                        targetOffset+=length;
                    }
                }
                done+=length;
            }
            require(done==dst,"BPS 目标长度不匹配");
            long sourceCrc=crc(),targetCrc=crc(),calculated=patch.getValue(),stored=crc();
            require(calculated==stored&&in.read()==-1,"BPS 补丁 CRC-32 不匹配");
            require(src!=0||sourceCrc==0,"BPS 空源文件 CRC-32 不匹配");
            require(!identity||sourceCrc==targetCrc,"BPS 原样复制的校验值不一致");
            require(!allLiteral||literal.getValue()==targetCrc,"BPS 目标 CRC-32 不匹配");
        }
    }
    private static void validatePatch(File f,String rel,boolean code)throws IOException {
        try{
            if(rel.endsWith(".ips"))ipsRecords(f,code,null);
            else try(InputStream in=new BufferedInputStream(new FileInputStream(f))){
                new Bps(in,f.length()).check();
            }
        }catch(EOFException ex){
            throw new IOException(rel+" · 补丁数据不完整",ex);
        }catch(IOException ex){
            throw new IOException(rel+" · "+ex.getMessage(),ex);
        }
    }
    private static List<int[]> ranges(File ips)throws IOException {
        List<int[]> out=new ArrayList<>();
        ipsRecords(ips,true,out);
        out.sort((x,y)->Integer.compare(x[0],y[0]));
        return out;
    }
    private static void ipsRecords(File ips,boolean code,List<int[]> out)throws IOException {
        require(!code||ips.length()<=(16L<<20),"IPS 补丁过大");
        try(RandomAccessFile f=new RandomAccessFile(ips,"r")){
            byte[] magic=new byte[5];f.readFully(magic);
            require("PATCH".equals(new String(magic,StandardCharsets.US_ASCII)),"IPS 文件头无效");
            int count=0;
            while(f.getFilePointer()<f.length()){
                int pos=(f.readUnsignedByte()<<16)|f.readUnsignedShort();
                if(pos==0x454f46){
                    long tail=f.length()-f.getFilePointer();
                    require(tail==0||tail==3,"IPS 结尾异常");
                    return;
                }
                int length=f.readUnsignedShort();
                if(length==0){length=f.readUnsignedShort();f.readUnsignedByte();}
                else{
                    require(length<=f.length()-f.getFilePointer(),"IPS 内容不完整");
                    f.seek(f.getFilePointer()+length);
                }
                ++count;
                require(length>0&&(!code||count<=131072),"IPS 条目异常");
                if(out!=null)out.add(new int[]{pos,pos+length});
            }
            // mh4n also accepts a complete final record without an EOF marker.
            require(count>0,"IPS 缺少数据或结束标记");
        }catch(EOFException e){throw new IOException("IPS 内容不完整",e);}
    }

    private static boolean codeClash(File a,File b)throws IOException {
        for(String s:new String[]{"exefs/code.bin","code.bin","exheader.bin"})
            if(new File(a,s).exists()||new File(b,s).exists())return true;
        File x=codeFile(a),y=codeFile(b);
        if(x==null||y==null||!x.getName().endsWith(".ips")||!y.getName().endsWith(".ips"))return true;
        List<int[]> left=ranges(x),right=ranges(y);
        for(int i=0,j=0;i<left.size()&&j<right.size();){
            int[] u=left.get(i),v=right.get(j);
            if(u[1]<=v[0])i++;else if(v[1]<=u[0])j++;else return true;
        }
        return false;
    }
    static final class Report {
        final LinkedHashMap<String,String> blocked=new LinkedHashMap<>(), warnings=new LinkedHashMap<>(), labels=new LinkedHashMap<>();
        String text(){
            StringBuilder out=new StringBuilder();
            for(String s:blocked.values())out.append("无法启用 · ").append(s).append('\n');
            for(String s:warnings.values())out.append("覆盖提示 · ").append(s).append('\n');
            return out.length()==0?"未发现与已启用模组的文件或代码冲突。":out.toString().trim();
        }
    }
    static Report inspect(List<Entry> list,Entry item)throws IOException {
        return inspect(list,item,new HashMap<>());
    }
    private static Set<String> cachedTargets(Map<Entry,Set<String>> cache,Entry entry)throws IOException {
        Set<String> files=cache.get(entry);
        if(files==null){files=targets(entry);cache.put(entry,files);}
        return files;
    }
    private static Report inspect(List<Entry> list,Entry item,Map<Entry,Set<String>> cache)throws IOException {
        Report r=new Report();
        Set<String> files=cachedTargets(cache,item);
        if(item.adapter<0){
            require(item.code||!files.isEmpty(),"没有可加载的资源或代码");
        }
        for(Entry other:list){
            if(!other.enabled||item.key.equals(other.key))continue;
            r.labels.put(other.key,other.label());
            String why=null;
            if(item.sameFamily(other))why="同一模组的不同版本不能同时启用";
            else if(item.adapter>=0||other.adapter>=0){
                Entry gx=item.adapter>=0?item:other,mod=gx==item?other:item;
                cachedTargets(cache,gx);
                try{conflictWith(mod.file,gx.adapter);}catch(IOException ex){why=ex.getMessage();}
            }else if(item.code&&other.code&&codeClash(item.file,other.file))
                why="代码范围重叠或含整段替换，请检查游戏库";
            if(why!=null){r.blocked.put(other.key,other.label()+" · "+why);continue;}
            if(item.adapter>=0||other.adapter>=0||files.isEmpty())continue;
            for(String target:cachedTargets(cache,other))if(files.contains(target)){
                r.warnings.put(other.key,other.label()+" 同时写入 "+target+"，排在后面的资源优先");
                break;
            }
        }
        return r;
    }
    static synchronized void toggle(File root,String key,boolean enable)throws IOException {
        List<Entry> entries=catalog(root);
        Entry item=find(entries,key);
        if(enable){
            Report report=inspect(entries,item);
            require(report.blocked.isEmpty(),report.text());
        }
        if(item.adapter>=0){change(root,item.adapter,enable);return;}
        item.enabled=enable;
        persist(root,entries);
        require(CodeVariants.enabledMods(root).contains(item.file)==enable,"加载顺序未保存");
    }
    static synchronized void retire(File root,String key,boolean playing)throws IOException {
        List<Entry> items=catalog(root);
        Entry item=find(items,key);
        require(!item.synced,"从游戏目录同步的模组请在源目录管理");
        require(!item.enabled&&!(item.adapter>=0&&running==item.adapter),"请先停用并完全退出游戏");
        if(playing){
            boolean off=false;
            for(String line:lines(root,"load_order.ok"))if(orderKey(line).equals(key)){
                off=line.trim().startsWith(OFF);break;
            }
            require(off,"为避免移除游戏正在读取的文件，请停用并重启后再移除");
        }
        // Removal is reversible. Keep the original outside the active list, never delete user files.
        File trash=Files.createTempDirectory(root.toPath(),".removed-").toFile();
        File hidden=new File(trash,item.key);
        StringBuilder kept=new StringBuilder();
        for(String line:lines(root,"load_order.txt"))
            if(!item.key.equals(orderKey(line)))kept.append(line).append('\n');
        File alias=item.adapter<0?null:item.labelFile();
        File savedAlias=new File(trash,"display.txt");
        Files.move(item.file.toPath(),hidden.toPath());
        try{
            if(alias!=null&&alias.exists())Files.move(alias.toPath(),savedAlias.toPath());
            ImportCenter.atomicText(new File(root,"load_order.txt"),kept.toString());
        }catch(IOException|RuntimeException failure){
            try{
                Files.move(hidden.toPath(),item.file.toPath());
                if(alias!=null&&savedAlias.exists())Files.move(savedAlias.toPath(),alias.toPath());
            }
            catch(IOException|RuntimeException restore){
                failure.addSuppressed(restore);
                throw new IOException("保存顺序失败，文件已保留在 "+hidden,failure);
            }
            throw failure;
        }
    }


    // Imports are assembled below a private hidden directory. No file is written to a
    // visible mod before the entire package is accepted and its default-off order is saved.
    private static void component(String s)throws IOException {
        require(s!=null&&!s.isEmpty()&&!s.equals(".")&&!s.equals("..")&&s.equals(s.trim())&&
                !s.matches("(?s).*[\\x00-\\x1f/\\\\:].*")&&s.getBytes(StandardCharsets.UTF_8).length<=240,
                "目录或文件名无效");
    }
    private static String key(String name,String version)throws IOException {
        name=name.trim();version=version.trim();component(name);
        if(!version.isEmpty())component(version);
        String key=name+(version.isEmpty()?"":" [版本 "+version+"]");
        component(key);
        require(!name.startsWith(".")&&!name.startsWith("_")&&!name.startsWith("#")&&
                !name.toLowerCase(Locale.ROOT).startsWith(PREFIX.toLowerCase(Locale.ROOT))&&
                !name.equalsIgnoreCase("3GX · 已适配插件")&&
                !name.contains("[版本 ")&&!version.contains("[")&&!version.contains("]")&&
                !name.equalsIgnoreCase("load_order.txt")&&!name.equalsIgnoreCase("load_order.ok")&&
                !title(name),"请使用普通模组名称，不能含有保留名称或版本标记");
        return key;
    }
    private static void checkLabel(Entry current,String name,String version)throws IOException {
        // Permit changing only the version while keeping the default adapter name.
        boolean keepDefault=current!=null&&current.adapter>=0&&(GX_FAMILY.equals(name)||current.key.equals(name));
        key(keepDefault?"3GX":name,version);
    }
    // Labels never select a loader or adapter. Versions share the immutable directory family.
    private static void unique(List<Entry> all,Entry current,String family,String name,String version,String type)throws IOException {
        require(!version.isEmpty(),"请填写版本名称");
        checkLabel(current,name,version);
        for(Entry e:all)if(e!=current&&(e.family.equalsIgnoreCase(family)||e.name.equalsIgnoreCase(name)||
                e.family.equalsIgnoreCase(name)||e.name.equalsIgnoreCase(family))){
            // Different kinds can share a display name, never a physical key or a version family.
            if(!e.type().equals(type)&&!type.equals("3GX")&&e.adapter<0&&!e.synced&&!title(e.key))continue;
            require(e.type().equals(type),"同名条目受保护，请使用其他显示名");
            require(e.family.equals(family),"名称已被其他模组使用");
            require(!e.version.equalsIgnoreCase(version),"已存在同名版本，请修改版本名称");
        }
    }
    private static void writeLabel(File folder,String name,String version)throws IOException {
        File f=new File(folder,ALIAS);
        require(!Files.isSymbolicLink(f.toPath()),"不支持链接文件");
        ImportCenter.atomicText(f,name+"\n"+version+"\n");
    }
    static synchronized void rename(File root,String key,String name,String version)throws IOException {
        List<Entry> all=catalog(root);
        Entry e=find(all,key);
        require(e.editable(),"此条目的显示名称受保护");
        name=name.trim();version=version.trim();
        unique(all,e,e.family,name,version,e.type());
        if(e.adapter>=0){
            verify(e.file,e.adapter);
            ImportCenter.atomicText(e.labelFile(),name+"\n"+version+"\n");
        }else writeLabel(e.file,name,version);
    }

    private static final class Transfer {
        long remaining=MAX_ARCHIVE;
        final int[] n={0};
        void put(InputStream in,File file)throws IOException {
            require(in!=null,"无法打开所选文件");
            noPlugin(file.getName());
            require(file.createNewFile(),"重复文件 · "+file.getName());
            copy(in,file,remaining);
            remaining-=file.length();
        }
        void local(File source,File dest,int depth)throws IOException {
            for(File f:listFiles(source)){
                count(n,depth);
                require(!Files.isSymbolicLink(f.toPath()),"不允许导入链接");
                String name=f.getName();component(name);
                File out=new File(dest,name);
                if(f.isDirectory()){
                    require(out.mkdir(),"子目录同名或不可写");
                    local(f,out,depth+1);
                }else{
                    require(f.isFile(),"只能选择普通文件");
                    try(InputStream in=new FileInputStream(f)){put(in,out);}
                }
            }
        }
        void document(Context c,Uri tree,String id,File dest,int depth)throws IOException {
            Uri children=DocumentsContract.buildChildDocumentsUriUsingTree(tree,id);
            String[] cols={DocumentsContract.Document.COLUMN_DOCUMENT_ID,DocumentsContract.Document.COLUMN_DISPLAY_NAME,
                    DocumentsContract.Document.COLUMN_MIME_TYPE};
            try(Cursor cursor=c.getContentResolver().query(children,cols,null,null,null)){
                require(cursor!=null,"无法列出所选文件夹");
                while(cursor.moveToNext()){
                    count(n,depth);
                    String child=cursor.getString(0),name=cursor.getString(1);
                    component(name);
                    File f=new File(dest,name);
                    if(DocumentsContract.Document.MIME_TYPE_DIR.equals(cursor.getString(2))){
                        require(f.mkdir(),"子目录同名或不可写");
                        document(c,tree,child,f,depth+1);
                    }else{
                        Uri uri=DocumentsContract.buildDocumentUriUsingTree(tree,child);
                        try(InputStream in=c.getContentResolver().openInputStream(uri)){put(in,f);}
                    }
                }
            }
        }
        void unzip(File zip,File dest)throws IOException {
            Set<String> seen=new HashSet<>();
            try(ZipFile z=new ZipFile(zip)){
                for(Enumeration<? extends ZipEntry> it=z.entries();it.hasMoreElements();){
                    ZipEntry entry=it.nextElement();
                    String path=entry.getName();
                    if(entry.isDirectory())path=path.substring(0,path.length()-1);
                    String[] parts=path.split("/",-1);
                    count(n,parts.length);
                    require(seen.add(path.toLowerCase(Locale.ROOT)),"同名或重复文件");
                    File out=dest;
                    for(String part:parts){
                        component(part);out=new File(out,part);
                    }
                    File parent=entry.isDirectory()?out:out.getParentFile();
                    require(parent.isDirectory()||parent.mkdirs(),"文件和文件夹同名");
                    if(entry.isDirectory())continue;
                    require(entry.getSize()>=0&&entry.getSize()<=remaining,"解压后内容过大或大小未知");
                    CRC32 crc=new CRC32();
                    try(InputStream in=new CheckedInputStream(z.getInputStream(entry),crc)){put(in,out);}
                    require(entry.getSize()==out.length()&&entry.getCrc()==crc.getValue(),"ZIP 文件不完整");
                }
            }
        }
    }
    private static boolean part(File f){
        String low=f.getName().toLowerCase(Locale.ROOT);
        return f.isDirectory()?low.equals("romfs")||low.equals("romfs_ext")||low.equals("exefs"):
            low.equals("exheader.bin")||low.matches("code\\.(ips|bps|bin)");
    }
    private static int rank(File f){
        return f.getName().equalsIgnoreCase(TITLE)?0:f.getName().equalsIgnoreCase(UPDATE)?1:2;
    }
    private static File locate(File folder,int depth,boolean bare)throws IOException {
        File[] children=listFiles(folder);
        for(File f:children)if(bare?(f.isDirectory()&&Arrays.asList(TOP).contains(f.getName().toLowerCase(Locale.ROOT))):part(f))return folder;
        if(depth>=(bare?3:4))return null;
        Arrays.sort(children,Comparator.comparingInt(GearGX::rank).thenComparing(File::getName));
        for(File f:children)if(f.isDirectory()&&!f.getName().startsWith(".")&&(!title(f.getName())||own(f.getName()))){
            File found=locate(f,depth+1,bare);
            if(found!=null)return found;
        }
        return null;
    }
    private static void normalize(File src,File dest)throws IOException {
        File folder=locate(src,0,false);
        boolean bare=folder==null;
        if(bare)folder=locate(src,0,true);
        require(folder!=null,"未找到适用于本作日版的 romfs、romfs_ext、exefs 或代码文件");
        if(bare){
            dest=new File(dest,"romfs");require(dest.mkdir(),"无法创建资源目录");
        }
        // Only install data consumed by the loader. Never copy unrelated directories, save files or order markers.
        for(File f:listFiles(folder)){
            String low=f.getName().toLowerCase(Locale.ROOT);
            if(bare?f.isDirectory()&&Arrays.asList(TOP).contains(low):part(f))
                Files.move(f.toPath(),new File(dest,low).toPath());
        }
        File exe=new File(dest,"exefs");
        if(!bare&&exe.isDirectory())for(File f:listFiles(exe)){
            String low=f.getName().toLowerCase(Locale.ROOT);
            if(f.isFile()&&low.matches("code\\.(ips|bps|bin)")&&!low.equals(f.getName())){
                File temp=new File(dest,".normalize-code");
                Files.move(f.toPath(),temp.toPath());
                Files.move(temp.toPath(),new File(exe,low).toPath());
            }
        }
    }
    static final class Source {
        final File local;
        final Uri uri;
        final boolean folder;
        final String label;
        Source(File f,Uri u,boolean dir,String name){local=f;uri=u;folder=dir;label=name;}
        static Source local(File f){return new Source(f,null,f.isDirectory(),f.getName());}
    }
    static synchronized String receive(Context c,File root,Source src,String name,String version,String family)throws IOException {
        safeRoot(root);
        require(src.label!=null,"文件名无效");
        noPlugin(src.label);
        require(!src.folder||!title(src.label)||own(src.label),"请选择本作日版模组目录");
        if(src.local!=null){
            require(!Files.isSymbolicLink(src.local.toPath()),"不允许导入链接");
            Path from=src.local.getCanonicalFile().toPath(),to=root.getCanonicalFile().toPath();
            require(!from.startsWith(to)&&!to.startsWith(from),"请从模组目录之外选择来源");
        }
        Set<String> external=synced(root);
        require(!external.isEmpty()||!new File(root,".from_game_folder").exists(),"请先重新同步游戏目录");
        File stage=Files.createTempDirectory(root.toPath(),".adding-").toFile();
        try{
            File srcFiles=new File(stage,"input"),ready=new File(stage,"ready");
            require(srcFiles.mkdir()&&ready.mkdir(),"不能创建临时目录");
            Transfer transfer=new Transfer();
            if(!src.folder){
                File zip=new File(stage,"source.zip");
                try(InputStream in=src.local!=null?new FileInputStream(src.local):c.getContentResolver().openInputStream(src.uri)){
                    require(in!=null,"无法读取 ZIP");
                    copy(in,zip,MAX_ARCHIVE);
                }
                int id=zip.length()<=LIMIT?Arrays.asList(GearList.ZIP).indexOf(digest(zip,LIMIT)):-1;
                if(id>=0){
                    String pinned=dir(root,id).getName();
                    require(family==null||family.equals(GX_FAMILY),"所选文件不属于此模组");
                    require(!external.contains(pinned),"该版本由游戏目录管理");
                    install(root,zip,src.label);
                    return pinned;
                }
                transfer.unzip(zip,srcFiles);
            }else if(src.local!=null)transfer.local(src.local,srcFiles,1);
            else transfer.document(c,src.uri,DocumentsContract.getTreeDocumentId(src.uri),srcFiles,1);
            require(family==null||!family.equals(GX_FAMILY),UNSUPPORTED);
            name=name.trim();version=version.trim();
            normalize(srcFiles,ready);
            Entry item=new Entry(ready,false,false);
            Set<String> assets=targets(item);
            require(!assets.isEmpty()||item.code,"没有可加载的资源或代码文件");
            List<Entry> all=catalog(root);
            String stable=family==null?name:family;
            if(family==null){
                for(Entry e:all){
                    if(e.name.equals(name)&&e.type().equals(item.type())){stable=e.family;break;}
                    if(e.family.equalsIgnoreCase(name)&&!e.type().equals(item.type()))
                        stable=name+" ("+item.type()+")";
                }
            }else{
                boolean known=false;
                for(Entry e:all)if(e.family.equals(family)&&e.name.equals(name)&&e.type().equals(item.type())){known=true;break;}
                require(known,"所选模组类型不一致或原模组已变更，请重新选择");
            }
            unique(all,null,stable,name,version,item.type());
            String installed=key(stable,version);
            require(!external.contains(installed),"该名称由游戏目录管理");
            File dest=new File(root,installed);
            require(!dest.exists()&&!Files.isSymbolicLink(dest.toPath()),"该版本目录已存在，请修改版本名称");
            if(!name.equals(stable))writeLabel(ready,name,version);
            all.add(new Entry(dest,false,false));
            persist(root,all);
            Files.move(ready.toPath(),dest.toPath());
            return installed;
        }finally{if(stage.exists())remove(stage);}
    }


    // Same stable rule as settings_panel.cpp:suggested_mods. Only the slots of
    // enabled, overlapping resource packs participate. Smaller overrides load last.
    static synchronized boolean suggest(File root)throws IOException {
        List<Entry> all=catalog(root);
        Map<String,Entry> byPath=new HashMap<>();
        Set<Entry> touched=new HashSet<>();
        Map<Entry,Integer> sizes=new HashMap<>();
        for(Entry e:all)if(e.enabled){
            Set<String> paths=targets(e);sizes.put(e,paths.size());
            for(String path:paths){
                Entry first=byPath.put(path,e);
                if(first!=null){touched.add(first);touched.add(e);}
            }
        }
        List<Entry> order=new ArrayList<>();
        for(Entry e:all)if(touched.contains(e))order.add(e);
        order.sort((a,b)->Integer.compare(sizes.get(b),sizes.get(a)));
        boolean changed=false;int j=0;
        for(int i=0;i<all.size();i++)if(touched.contains(all.get(i))){
            Entry next=order.get(j++);changed|=all.get(i)!=next;all.set(i,next);
        }
        if(changed)persist(root,all);
        return changed;
    }
    // One snapshot per refresh. Do not use a label or the current index as identity.
    // The renderer receives no filesystem paths and returns only a generation-specific token.
    private static long nextToken;
    private static volatile Map<String,Entry> visible=Collections.emptyMap();
    private static final java.util.concurrent.ThreadPoolExecutor scans=
            new java.util.concurrent.ThreadPoolExecutor(0,1,5L,java.util.concurrent.TimeUnit.SECONDS,
                    new java.util.concurrent.LinkedBlockingQueue<>(),r->new Thread(r,"GearModRows"));
    static void refresh(Activity a, boolean notify) {
        scans.execute(()->{
            String payload,status;
            Map<String,Entry> rows=new HashMap<>();
            try {
                List<Entry> entries=catalog(root(a));StringBuilder out=new StringBuilder();
                for(Entry e:entries){
                    String id=Long.toString(++nextToken);
                    rows.put(id,e);
                    out.append(id).append(':').append(e.enabled?'1':'0')
                        .append(rows.size()).append("　").append(e.name).append("　　 ")
                        .append(e.type()).append(" · ").append(e.version).append('\n');
                }
                payload=out.toString();
                status="已重新扫描，共 "+entries.size()+" 个模组";
            } catch(IOException|RuntimeException ex) {
                rows.clear();payload="!读取模组失败，点此重新扫描";status="请检查加载目录和存储权限。";
            }
            try {
                android.system.Os.setenv("MH4G_GX_ROWS",payload,true);
                visible=rows;
            } catch(android.system.ErrnoException|SecurityException ex) {
                visible=Collections.emptyMap();status="无法同步模组列表";panelToast(a,status);return;
            }
            if(notify)panelToast(a,status);
        });
    }
    static void panelToast(Activity a,String message){
        a.runOnUiThread(()->{if(!a.isFinishing()&&!a.isDestroyed())toast(a,message);});
    }
    static void resumePanel(Activity game){refresh(game,false);}
    public static void fromPanel(int command){
        Activity game=org.libsdl.app.SDLActivity.getContext();
        if(game==null)return;
        String key=android.system.Os.getenv("MH4G_GX_TARGET");
        Entry entry=key==null?null:visible.get(key);
        game.runOnUiThread(()->{
            if(game.isFinishing()||game.isDestroyed())return;
            if(command==6){refresh(game,true);return;}
            if((command==0||command==1)&&(entry==null||visible.get(key)!=entry)){
                toast(game,"列表已更改，请重新选择。");refresh(game,false);return;
            }
            Panel old=active(game);
            if(old!=null&&old.modal!=null&&old.modal.isShowing())return;
            Panel p=new Panel(game);p.inGame=true;
            if(command==2||command==3){
                game.findViewById(android.R.id.content).setTag(p);
                p.sourceKind=command;p.addPage(null);return;
            }
            p.page(command==0?"模组详情":command==1?"启用状态":command==4?"冲突检查":"应用建议顺序",()->p.list(""));
            if(command==0)p.detail(entry.key,"");
            else if(command==1){
                p.quick=true;
                if(entry.enabled){
                    p.note("确定停用 "+entry.label()+"？\n"+RESTART);
                    p.button("确认停用",()->p.apply(entry,false));p.button("取消",p.previous);
                }else p.check(entry,true);
            }else if(command==4)p.allConflicts();
            else if(command==5){
                p.note("只调整已启用且有重叠资源的模组。覆盖文件多的排在前面，少的排在后面。");
                p.button("应用",()->p.run("检查覆盖文件…",()->suggest(p.mods),
                    changed->p.list(changed?"顺序已更新，"+RESTART:"当前顺序无需调整")));
                p.button("取消",p.previous);
            }
        });
    }
    public static void showFromGame(){fromPanel(6);}
    public static void addFromGame(){fromPanel(2);}
    static void show(Activity a){ImportCenter.open(a,LIST);}
    static void add(Activity a){ImportCenter.open(a,ADD);}
    static boolean attach(Activity a,int mode){
        if(mode!=LIST&&mode!=ADD)return false;
        Panel panel=new Panel(a);
        if(mode==ADD)panel.addPage(null);else panel.list("");
        return true;
    }
    private static Panel active(Activity a){
        android.view.View content=a.findViewById(android.R.id.content);
        Object tag=content==null?null:content.getTag();
        return tag instanceof Panel?(Panel)tag:null;
    }
    static boolean back(Activity a){
        Panel panel=active(a);
        if(panel==null)return false;
        if(!panel.busy)panel.previous.run();
        return true;
    }
    static boolean result(Activity a,int request,int result,Intent data){
        if(request!=PICK&&request!=TREE)return false;
        Panel panel=active(a);
        if(panel!=null&&result==Activity.RESULT_OK&&data!=null&&data.getData()!=null)
            panel.document(data.getData(),request==TREE);
        return true;
    }
    private interface Task<T>{T run()throws IOException;}
    static final class Panel {
        final Activity a;
        final File mods;
        boolean busy, inGame, quick;
        android.app.Dialog modal;
        int sourceKind;
        Entry adding;
        Runnable previous;
        LinearLayout body;
        TextView message;
        Panel(Activity activity){a=activity;mods=root(a);}
        void page(String title,Runnable back){
            if(inGame){
                if(modal==null){
                    modal=new android.app.Dialog(a);
                    modal.requestWindowFeature(android.view.Window.FEATURE_NO_TITLE);
                    modal.setCancelable(false);
                    modal.setOnKeyListener((dlg,key,event)->{
                        if(key!=android.view.KeyEvent.KEYCODE_BACK&&key!=android.view.KeyEvent.KEYCODE_ESCAPE&&
                                key!=android.view.KeyEvent.KEYCODE_BUTTON_B)return false;
                        if(!busy&&event.getAction()==android.view.KeyEvent.ACTION_UP)previous.run();
                        return true;
                    });
                }
                body=new LinearLayout(a);body.setOrientation(LinearLayout.VERTICAL);
                int pad=Look.dp(a,16);body.setPadding(pad,pad,pad,pad);
                body.addView(Look.text(a,title,18,Look.GOLD,true));
                ScrollView scroll=new ScrollView(a);scroll.setBackground(Look.plate(a,Look.WINE,8));scroll.addView(body);
                modal.setContentView(scroll);
                if(!modal.isShowing())modal.show();
                android.view.Window win=modal.getWindow();
                if(win!=null){
                    win.setBackgroundDrawable(new android.graphics.drawable.ColorDrawable(android.graphics.Color.TRANSPARENT));
                    win.setLayout(Math.min(Look.dp(a,620),(int)(a.getResources().getDisplayMetrics().widthPixels*.84f)),
                        (int)(a.getResources().getDisplayMetrics().heightPixels*.84f));
                }
            }else body=ImportCenter.page(a,title);
            a.findViewById(android.R.id.content).setTag(this);
            previous=back;
            message=Look.text(a,"",15,Look.GOLD,false);
            body.addView(message);
        }
        void note(String text){body.addView(Look.text(a,text,15,Look.CREAM,false));}
        void button(String text,Runnable action){button(text,action,true);}
        void button(String text,Runnable action,boolean enabled){
            Button b=Look.button(a,text,true);
            int pad=Look.dp(a,8);
            b.setGravity(android.view.Gravity.START|android.view.Gravity.CENTER_VERTICAL);
            b.setPadding(pad*2,pad,pad*2,pad);
            b.setMinHeight(Look.dp(a,46));
            b.setOnClickListener(v->{if(!busy)action.run();});
            ImportCenter.available(b,enabled);
            LinearLayout.LayoutParams lp=new LinearLayout.LayoutParams(-1,-2);
            lp.setMargins(0,pad,0,0);body.addView(b,lp);
        }
        <T> void run(String text,Task<T> job,java.util.function.Consumer<T> finish){
            if(busy)return;
            busy=true;message.setText(text);
            new Thread(()->{
                try{
                    T value=job.run();
                    a.runOnUiThread(()->{
                        if(a.isFinishing()||a.isDestroyed()||active(a)!=this)return;
                        busy=false;message.setText("");finish.accept(value);
                    });
                }catch(Exception ex){
                    String error=ex.getMessage();
                    a.runOnUiThread(()->{
                        if(a.isFinishing()||a.isDestroyed()||active(a)!=this)return;
                        busy=false;
                        message.setText("操作失败 · "+(error==null?"请检查所选文件和存储权限":error));
                        if(body.getParent() instanceof ScrollView)((ScrollView)body.getParent()).scrollTo(0,0);
                        toast(a,message.getText().toString());
                    });
                }
            },"GearMods").start();
        }
        void list(String status){
            if(inGame){
                if(modal!=null)modal.dismiss();
                if(active(a)==this)a.findViewById(android.R.id.content).setTag(null);
                if(!status.isEmpty())toast(a,status);
                refresh(a,false);
                return;
            }
            page("外部模组",a::finish);
            button("重新扫描模组",()->list("已刷新本机加载目录"));
            button("返回",a::finish);
            run("正在读取加载顺序…",()->catalog(mods),items->{
                page("外部模组",a::finish);
                message.setText(status);
                if(items.isEmpty())note("还没有模组。可在「模组与金手指」选择「添加模组」，或重新扫描。");
                else{
                    note("模组加载顺序 · 后面的资源优先。更改后请完全退出再启动。");
                    int i=1;
                    for(Entry e:items)
                        button((i++)+"　"+e.label()+"\n"+e.type()+" · "+(e.enabled?"已启用":"已关闭"),()->detail(e.key,""));
                    button("冲突检查",this::allConflicts);
                    button("应用建议顺序",()->Look.notice(a,"应用建议顺序",
                        "只调整已启用且有重叠资源的模组。覆盖文件多的排在前面，少的排在后面。",
                        new Look.Choice("应用",true,()->run("检查覆盖文件…",()->suggest(mods),
                            changed->list(changed?"顺序已更新，"+RESTART:"当前顺序无需调整"))),
                        new Look.Choice("取消",false,()->{})));
                }
                button("重新扫描模组",()->list("已刷新本机加载目录"));
                button("返回",a::finish);
            });
        }
        void allConflicts(){
            run("正在检查已启用的模组…",()->{
                Map<Entry,String> conflicts=new LinkedHashMap<>();
                Map<Entry,Set<String>> cache=new HashMap<>();
                List<Entry> items=catalog(mods);
                for(Entry e:items)if(e.enabled){
                    try{
                        Report r=inspect(items,e,cache);
                        if(!r.blocked.isEmpty()||!r.warnings.isEmpty())conflicts.put(e,r.text());
                    }catch(IOException ex){conflicts.put(e,"无法完成校验 · "+ex.getMessage());}
                }
                return conflicts;
            },found->{
                page("冲突检查",()->list(""));
                if(found.isEmpty())note("已启用模组之间未发现文件或代码冲突。");
                for(Map.Entry<Entry,String> match:found.entrySet())
                    button(match.getKey().label()+"\n"+match.getValue(),()->detail(match.getKey().key,""));
                button("返回外部模组",previous);
            });
        }
        void detail(String key,String status){
            run("正在读取模组…",()->{
                List<Entry> items=catalog(mods);
                find(items,key);return items;
            },items->{
                Entry item=null;
                for(Entry e:items)if(e.key.equals(key))item=e;
                if(item!=null)render(items,item,status);
            });
        }
        void render(List<Entry> items,Entry e,String status){
            page("模组详情",()->list(""));
            message.setText(status);
            note("模组名称　"+e.name+"\n模组类型　"+e.type()+"\n当前版本　"+e.version+
                "\n加载顺序　"+(items.indexOf(e)+1)+" / "+items.size()+"\n目录　"+e.key);
            if(e.code)note(BUILD_NOTE);
            if(e.invalidLabel)note("显示信息损坏，已按原目录显示。");
            if(e.editable())button("编辑名称和版本",()->editLabel(e));
            if(e.adapter>=0)note(e.identity()+"\n仅限离线。启动前仍会核验原包文件及日版 1.2 游戏代码。");
            if(e.synced)note("此模组从游戏目录同步，请在源目录管理文件。");
            button("启用模组　"+(e.enabled?"开启 · 点此停用":"关闭 · 点此启用"),()->{
                if(e.enabled)apply(e,false);else check(e,true);
            });
            button("冲突检查",()->check(e,false));
            for(Entry v:items)if(v!=e&&e.sameFamily(v))
                button("查看其他版本　"+v.version+(v.enabled?" · 已启用":""),()->detail(v.key,""));
            button("添加版本",()->addPage(e));
            button("上移",()->shift(e,-1),items.indexOf(e)>0);
            button("下移",()->shift(e,1),items.indexOf(e)+1<items.size());
            button("移除当前版本",()->Look.notice(a,"移除当前版本？",
                e.label()+"\n文件将移出加载列表并保留在本地的隐藏目录。不会删除原始导入来源。",
                new Look.Choice("移除",true,()->run("正在移除…",()->{
                    retire(mods,e.key,inGame||a.getIntent().getBooleanExtra("in_game",false));return true;
                },ok->list("已移除 "+e.label()))),
                new Look.Choice("取消",false,()->{})),!e.enabled&&!e.synced);
            if(e.enabled)note("移除前请先停用。游戏使用中的文件需要完全退出并重启后才能移除。");
            button("返回外部模组",previous);
        }
        void editLabel(Entry e){
            page("编辑名称和版本",()->detail(e.key,""));
            note("仅更改当前条目的显示信息。原目录、加载顺序和版本互斥关系均保留。");
            if(e.adapter>=0)note(e.identity());
            EditText name=field("模组名称",e.name);
            EditText version=field("版本名称",e.version);
            button("确认更改",()->{
                String display=name.getText().toString(),label=version.getText().toString();
                run("正在保存…",()->{rename(mods,e.key,display,label);return true;},
                    ok->detail(e.key,"显示信息已更新"));
            });
            button("取消",previous);
        }
        void shift(Entry e,int delta){
            run("正在调整顺序…",()->{move(mods,e.key,delta);return true;},v->detail(e.key,"顺序已更新，"+RESTART));
        }
        void apply(Entry e,boolean on){
            run("正在保存…",()->{toggle(mods,e.key,on);return true;},v->{String tip=(on?"已启用，":"已停用，")+RESTART;if(quick)list(tip);else detail(e.key,tip);});
        }
        void check(Entry e,boolean enable){
            run("正在校验文件与代码…",()->{
                List<Entry> items=catalog(mods);
                return inspect(items,find(items,e.key));
            },report->{
                page("冲突检查",quick?()->list(""):()->detail(e.key,""));
                note(e.label()+"\n"+report.text());
                if(e.code)note(BUILD_NOTE);
                if(new File(e.file,"code.bin").isFile()||new File(e.file,"exefs/code.bin").isFile())
                    note("此模组会替换游戏程序。请先在「游戏文件 → 存档」导出备份。");
                if(e.adapter>=0)note("只支持已校验的适配版本。请在离线状态下使用。");
                if(enable&&report.blocked.isEmpty())button("确认启用",()->apply(e,true));
                Set<String> related=new LinkedHashSet<>(report.blocked.keySet());
                related.addAll(report.warnings.keySet());
                for(String k:related)button("查看相关模组　"+report.labels.get(k),()->detail(k,""));
                button(quick?"返回列表":"返回模组详情",previous);
            });
        }
        void addPage(Entry family){
            adding=family;
            if(inGame&&family==null){
                if(sourceKind==2)FolderBrowser.openFile(a,"选择 ZIP",UNSUPPORTED,
                    f->f.getName().toLowerCase(Locale.ROOT).endsWith(".zip"),f->selected(Source.local(f)),()->pick(false));
                else FolderBrowser.open(a,null,"选择模组文件夹",GearGX::hasResources,
                    (f,ok)->"请选择含 romfs、romfs_ext 或 exefs 的普通模组目录",f->selected(Source.local(f)),()->pick(true),false);
                return;
            }
            page(family==null?"添加模组":"添加版本",family==null?a::finish:()->detail(family.key,""));
            if(family!=null)note("模组名称　"+family.name);
            note("选择普通模组 ZIP 或含 romfs、romfs_ext、exefs 的文件夹。支持日版本体和更新目录。");
            note(UNSUPPORTED);
            button("选择 ZIP",()->FolderBrowser.openFile(a,"选择 ZIP","选择模组压缩包",
                f->f.getName().toLowerCase(Locale.ROOT).endsWith(".zip"),f->selected(Source.local(f)),()->pick(false)));
            if(family==null||family.adapter<0)
                button("选择文件夹",()->FolderBrowser.open(a,null,"选择模组文件夹",GearGX::hasResources,
                    (f,ok)->"请选择一个普通模组目录",f->selected(Source.local(f)),()->pick(true),false));
            button("返回",previous);
        }
        void pick(boolean folder){
            Intent intent=new Intent(folder?Intent.ACTION_OPEN_DOCUMENT_TREE:Intent.ACTION_OPEN_DOCUMENT);
            if(!folder)intent.addCategory(Intent.CATEGORY_OPENABLE).setType("*/*");
            try{a.startActivityForResult(intent,folder?TREE:PICK);}
            catch(android.content.ActivityNotFoundException|SecurityException e){toast(a,"未找到系统选择器，请使用本机目录");}
        }
        void document(Uri uri,boolean folder){
            if(inGame&&modal==null)page("确认添加",()->list(""));
            run("正在读取来源…",()->{
                Uri doc=folder?DocumentsContract.buildDocumentUriUsingTree(uri,DocumentsContract.getTreeDocumentId(uri)):uri;
                String name="";
                try(Cursor cursor=a.getContentResolver().query(doc,new String[]{OpenableColumns.DISPLAY_NAME},null,null,null)){
                    if(cursor!=null&&cursor.moveToFirst())name=cursor.getString(0);
                }
                return new Source(null,uri,folder,name==null?"":name);
            },this::selected);
        }
        EditText field(String label,String value){
            note(label);
            EditText t=new EditText(a);t.setSingleLine(true);t.setText(value);
            t.setTextColor(0xff24160c);
            t.setBackgroundColor(0xfffaf7ef);
            int pad=Look.dp(a,10);
            t.setPadding(pad,pad,pad,pad);
            body.addView(t);return t;
        }
        void selected(Source source){
            if(source.label.toLowerCase(Locale.ROOT).endsWith(".3gx")){toast(a,UNSUPPORTED);return;}
            page("确认添加",inGame&&adding==null?()->list(""):()->addPage(adding));
            note("来源　"+source.label+"\n导入后默认关闭。不会覆盖已有模组。");
            String proposed=source.label.replaceFirst("(?i)\\.zip$","");
            if(title(proposed))proposed="";
            EditText name=field("普通模组名称",adding==null?proposed:adding.name);
            EditText version=field("版本名称",adding==null?"初版":"");
            if(adding!=null)name.setEnabled(false);
            if(adding!=null&&adding.adapter>=0){version.setText("根据原包识别");version.setEnabled(false);}
            note("资源和代码类型由内容识别。3GX 按原包校验识别，忽略普通模组字段。安装后可在详情编辑显示名称和版本。");
            button("确认添加",()->{
                String title=name.getText().toString(),v=version.getText().toString();
                String family=adding==null?null:adding.family;
                run("正在校验并导入…",()->receive(a,mods,source,title,v,family),key->{
                    adding=null;detail(key,"已导入，默认关闭");
                });
            });
            button("取消",previous);
        }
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
                        if(state==3)toast(a,"3GX v"+V[running]+" 已进入游戏");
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
