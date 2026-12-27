package com.mh4u.port;
import java.io.*;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.*;

// Declarative touch program. No code, scripts, addresses or file paths from a mod.
final class BoxMod {
    static final String FILE="romfs/gear/wardrobe.menu";
    static final Set<String> actions=new HashSet<>(Arrays.asList(
        "10/2","10/3","30/4","30/5","40/1","40/2","41/1","41/2"));
    final Map<String,String> menu=new LinkedHashMap<>();
    final int version;
    BoxMod(File file)throws IOException {
        this(new FileInputStream(file));
    }
    BoxMod(InputStream source)throws IOException {
        byte[] data=new byte[1025];int n=0;
        try(InputStream in=source){
            while(n<data.length){int r=in.read(data,n,data.length-n);if(r<0)break;n+=r;}
        }
        if(n>=data.length)throw new IOException("oversize wardrobe menu");
        String[] lines=new String(data,0,n,StandardCharsets.UTF_8).split("\\r?\\n");
        // Older external packs include three obsolete chest shortcuts.
        // Accept their file format without registering those actions.
        Set<String> allowed=new HashSet<>(actions);
        if(lines.length==actions.size()+4)allowed.addAll(Arrays.asList("20/2","20/-1","21/-1"));
        if(lines.length!=allowed.size()+1||!lines[0].matches("GearWardrobe/1 [1-9][0-9]{0,7}"))
            throw new IOException("unsupported wardrobe menu");
        version=Integer.parseInt(lines[0].substring(lines[0].indexOf(' ')+1));
        for(int i=1;i<lines.length;i++){
            String[] kv=lines[i].split("=",2);
            if(kv.length!=2||!allowed.remove(kv[0])||!kv[1].matches("[一-龥A-Za-z0-9 ]{1,10}")||
               kv[1].trim().isEmpty())throw new IOException("invalid wardrobe action");
            if(actions.contains(kv[0]))menu.put(kv[0],kv[1]);
        }
    }
    static BoxMod load(File home)throws IOException {
        return load(home,null);
    }
    static BoxMod load(File home,InputStream builtin)throws IOException {
        File user=new File(home,"user"),launch=new File(home,"launch.txt");
        if(launch.isFile())for(String l:Files.readAllLines(launch.toPath(),StandardCharsets.UTF_8))
            if(l.startsWith("user=")&&!l.substring(5).trim().isEmpty()){user=new File(l.substring(5).trim());break;}
        File selected=null;
        for(File mod:CodeVariants.enabledMods(new File(user,"load/mods"))){
            File f=new File(mod,FILE);
            if(f.isFile())selected=f;
        }
        if(selected!=null)return new BoxMod(selected);
        if(builtin==null)return null;
        return new BoxMod(builtin);
    }
}
