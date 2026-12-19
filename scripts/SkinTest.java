package com.mh4u.port;
import java.io.*;
public class SkinTest {
 public static void main(String[] args)throws Exception{
  File f=new File(args[0]),h=java.nio.file.Files.createTempDirectory("skin-test").toFile();
  for(String g:new String[]{"m_","f_"})for(String p:new String[]{"helm","body","arm","wst","leg"}){
   try {ArmorSkin.install(h,f,g+p,"001","002");System.out.println(g+p+" OK");}
   catch(IOException e){System.out.println(g+p+" "+e);}
  }
  try{ArmorSkin.install(h,f,"m_helm","001","002");throw new Error();}catch(IOException expected){}
  try{ArmorSkin.make(f,"../","001","002");throw new Error();}catch(IOException expected){}
  System.out.println(h);
 }
}
