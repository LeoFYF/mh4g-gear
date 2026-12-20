package com.mh4u.port;

import java.io.*;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.security.MessageDigest;
import java.util.zip.InflaterInputStream;

/** Read only the exact verified local release. No player resources in the APK. */
final class BoxIndex {
    private static void check(boolean b) throws IOException { if(!b)throw new IOException("Unsupported local game data"); }
    static void digest(byte[] data,String expected)throws Exception{
        byte[] d=MessageDigest.getInstance("SHA-256").digest(data);
        for(int i=0;i<32;i++) check((d[i]&255)==Integer.parseInt(expected.substring(i*2,i*2+2),16));
    }
    static int u16(byte[] b,int i){return (b[i]&255)+((b[i+1]&255)<<8);}
    static int u32(byte[] b,int i){return u16(b,i)+(u16(b,i+2)<<16);}
    static byte[] extract(byte[] a,String k)throws Exception{
        for(int i=12;i<12+80*u16(a,6);i+=80){
            int j=i;
            while(j<i+64&&a[j]!=0)j++;
            if(!new String(a,i,j-i,StandardCharsets.US_ASCII).equals("msg\\"+k+"Name_jpn"))continue;
            ByteArrayOutputStream out=new ByteArrayOutputStream();
            try(InputStream in=new InflaterInputStream(new ByteArrayInputStream(a,u32(a,i+76),u32(a,i+68)))){
                byte[] buf=new byte[8192];
                for(int n;(n=in.read(buf))>0;){out.write(buf,0,n);check(out.size()<1048576);}
            }
            return out.toByteArray();
        }
        throw new IOException("Missing names");
    }
    static byte[] build(File base,File code)throws Exception{
        byte[] a=new byte[3071371];
        try(RandomAccessFile f=new RandomAccessFile(base,"r")){
            f.seek(0x4118);check(Long.reverseBytes(f.readLong())==0x000400000011d700L);
            f.seek(2567167040L);f.readFully(a);
        }
        digest(a,"4ac30229abd1c960942062fedd2f17e60735caf638355682f011979465ed6470");
        check(code.length()<32*1024*1024);
        byte[] c=Files.readAllBytes(code.toPath());
        digest(c,"eb2b6b9c4bc10d2c9ea5b00d05e87a6a5bbad4768298b17c6d24e8f50f6283d5");
        String[] types="Body Arm Waist Leg Head - Lsword Sword Hammer Lance Light Heavy Lsword2 Axe Lance2 Bow Wsword Hammer2 Rod Gaxe".split(" ");
        String[] slots="body arm wst leg helm - two one ham lan lbg hbg swo axe gun bow sou hue rod gaxe".split(" ");
        StringBuilder out=new StringBuilder();
        for(int t=1;t<=20;t++){
            if(t==6)continue;
            boolean gun=t==11||t==12||t==16;
            int table=u32(c,t<6?0xe39218+4*(t-1):(gun?0xe391dc:0xe391a4)+4*(t-7))-0x100000;
            byte[] d=extract(a,types[t-1]);
            for(int i=1;i<u32(d,8);i++){
                int r=u32(d,28)+i*12,off=table+i*(gun||t<6?40:24);
                int flags=c[off+(t<6?4:gun?28:22)]&3;
                String name=new String(d,u32(d,r),2*u32(d,r+4),StandardCharsets.UTF_16LE);
                if(flags==0||name.trim().isEmpty()||name.equalsIgnoreCase("dummy")||name.equals("ダミー")||name.equals("无装备"))continue;
                for(int j=0;j<(t<6?2:1);j++){
                    int model=u16(c,off+2*j);
                    if(model==0||(t<6&&(flags&(1<<j))==0))continue;
                    String sex=t>6?"*":j==0?"m":"f";
                    out.append(t).append('\t').append(i).append('\t').append(sex).append('\t')
                       .append(t<6?sex+"_":"").append(slots[t-1]).append('\t').append(model).append('\t').append(name).append('\n');
                }
            }
        }
        byte[] result=out.toString().getBytes(StandardCharsets.UTF_8);
        digest(result,"68f21f5f4b7c2d2cfc03e20e759456296d878340e2d5376335ebde95f2685529");
        return result;
    }
}
