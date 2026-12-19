package com.mh4u.port;

import java.io.*;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.*;

final class ArmorSkin {
    private static void check(boolean ok) throws IOException {
        if (!ok) throw new IOException("请检查日版游戏文件、装备类别和模型编号");
    }
    private static long u(RandomAccessFile f, long p) throws IOException {
        f.seek(p);
        return Integer.reverseBytes(f.readInt()) & 0xffffffffL;
    }
    private static String name(RandomAccessFile f, long p) throws IOException {
        long n = u(f,p);
        check(n <= 256 && n%2 == 0);
        byte[] b = new byte[(int)n];
        f.readFully(b);
        return new String(b, StandardCharsets.UTF_16LE);
    }
    // Read only the root/data file index from the prepared Japanese game image.
    static byte[] make(File image, String slot, String from, String to) throws IOException {
        boolean weapon=slot.matches("two|swo|one|sou|ham|hue|lan|gun|axe|gaxe|rod|bow|lbg|hbg");
        check((weapon || slot.matches("[mf]_(helm|body|arm|wst|leg)")) && from.matches("[0-9]{3}") &&
              to.matches("[0-9]{3}") && !from.equals(to));
        try (RandomAccessFile f = new RandomAccessFile(image,"r")) {
            long p = u(f,256)==0x4453434eL ? u(f,288)*512 : 0;
            check(u(f,p+256)==0x4843434eL && u(f,p+280)==0x11d700 && u(f,p+284)==0x40000);
            long t=p+512*u(f,p+432)+4096;
            check(u(f,t-4096)==0x43465649 && u(f,t)==40);
            long d=t+u(f,t+12), files=t+u(f,t+28), data=t+u(f,t+36);
            long i=u(f,d+8);
            for(int j=0;j<512 && i!=0xffffffffL;j++,i=u(f,d+i+4)) {
                if(!name(f,d+i+20).equals("data")) continue;
                boolean target=false;
                byte[] arc=null, original=null;
                long k=u(f,d+i+12);
                for(int m=0;m<20000 && k!=0xffffffffL;m++,k=u(f,files+k+4)) {
                    long b=files+k;
                    String n=name(f,b+28);
                    if(n.equals("pl_"+slot+from+".arc")) target=true;
                    boolean base=weapon && n.equals("pl_"+slot+from+".arc");
                    if(base || n.equals("pl_"+slot+to+".arc")) {
                        long size=u(f,b+16);
                        check(size>=92 && size<=8388608 && u(f,b+20)==0 && u(f,b+12)==0);
                        byte[] buf=new byte[(int)size];
                        f.seek(data+u(f,b+8));
                        f.readFully(buf);
                        if(base) original=buf; else arc=buf;
                    }
                    if(target && arc!=null) return weapon ? weaponArc(original,arc,slot,from,to) : rename(arc,slot,from,to);
                }
                break;
            }
            throw new IOException("未找到该装备模型，请检查两个编号");
        }
    }
    static byte[] rename(byte[] a,String slot,String from,String to) throws IOException {
        check(a[0]==65 && a[1]==82 && a[2]==67 && a[3]==0 && a[4]==19 && a[5]==0);
        int end=12+80*((a[6]&255)+256*(a[7]&255)), changed=0;
        check(end<=a.length);
        String prefix="player\\mod\\"+slot.charAt(0)+"\\pl";
        for(int p=12;p<end;p+=80) {
            String n=new String(a,p,64,StandardCharsets.ISO_8859_1).split("\u0000",-1)[0];
            if(n.endsWith("_BM") || n.toLowerCase(Locale.ROOT).contains("wave")) continue;
            if(n.equals(prefix+to+"\\"+slot+to)) {
                byte[] s=(prefix+from+"\\"+slot+from).getBytes(StandardCharsets.US_ASCII);
                System.arraycopy(s,0,a,p,s.length);
                changed++;
            }
        }
        check(changed>0);
        return a;
    }

    // Keep donor texture paths intact for internal material references.
    // Match every model/material by its original lookup key before rebuilding.
    static byte[] weaponArc(byte[] base,byte[] skin,String slot,String from,String to) throws IOException {
        List<byte[]> headers=new ArrayList<>(), payloads=new ArrayList<>();
        Set<String> required=new HashSet<>();
        int models=0;
        for(byte[] src:new byte[][]{base,skin}) {
            boolean donor=src==skin;
            java.nio.ByteBuffer b=java.nio.ByteBuffer.wrap(src).order(java.nio.ByteOrder.LITTLE_ENDIAN);
            check(b.getInt(0)==0x00435241 && b.getShort(4)==19);
            int end=12+80*Short.toUnsignedInt(b.getShort(6));
            check(end<=src.length);
            String id=donor?to:from;
            String root="weapon\\"+slot+"\\"+slot+id+"\\";
            for(int p=12;p<end;p+=80) {
                byte[] h=Arrays.copyOfRange(src,p,p+80);
                int type=b.getInt(p+64);
                boolean part=type==0x2749c8a8 || type==0x58a15856;
                if(part) {
                    String n=new String(h,0,64,StandardCharsets.US_ASCII).split("\u0000",-1)[0];
                    check(n.startsWith(root) && n.endsWith(id));
                    String key="weapon\\"+slot+"\\"+slot+from+"\\"+n.substring(root.length(),n.length()-3)+from;
                    if(donor) {
                        if(!required.remove(type+key)) throw new IOException("武器部件不兼容");
                        System.arraycopy(key.getBytes(StandardCharsets.US_ASCII),0,h,0,key.length());
                        if(type==0x58a15856) models++;
                    } else check(required.add(type+key));
                }
                if(donor!=(part || type==0x241f5deb)) continue;
                int off=b.getInt(p+76), len=b.getInt(p+68);
                check(off>=end && len>0 && off<=src.length-len);
                headers.add(h);
                payloads.add(Arrays.copyOfRange(src,off,off+len));
            }
        }
        if(models==0 || !required.isEmpty()) throw new IOException("武器部件不匹配");
        int count=headers.size(), start=(12+80*count+15)&~15;
        check(count<65536);
        ByteArrayOutputStream out=new ByteArrayOutputStream();
        java.nio.ByteBuffer table=java.nio.ByteBuffer.allocate(start).order(java.nio.ByteOrder.LITTLE_ENDIAN);
        table.put(base,0,12).putShort(6,(short)count);
        for(int i=0;i<count;i++) {
            table.put(headers.get(i),0,76).putInt(start+out.size());
            out.write(payloads.get(i));
            check(out.size()<=16777216);
        }
        byte[] result=Arrays.copyOf(table.array(),start+out.size());
        System.arraycopy(out.toByteArray(),0,result,start,out.size());
        return result;
    }
    static void install(File home,File image,String slot,String from,String to) throws IOException {
        byte[] arc=make(image,slot,from,to);
        File root=new File(home,"user/load/mods");
        if(!root.mkdirs() && !root.isDirectory()) throw new IOException("无法访问 MOD 目录");
        File dest=new File(root,"GearSkin_"+slot+from);
        if(dest.exists()) throw new IOException("已有对应幻化，请先在 MOD 管理中移除");
        File stage=Files.createTempDirectory(root.getParentFile().toPath(),"skin-").toFile();
        File dir=new File(stage,"romfs/data");
        File file=new File(dir,"pl_"+slot+from+".arc");
        try {
            check(dir.mkdirs());
            Files.write(file.toPath(),arc);
            Files.move(stage.toPath(),dest.toPath());
        } finally {
            file.delete(); dir.delete(); dir.getParentFile().delete(); stage.delete();
        }
    }
}
