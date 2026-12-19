package com.mh4u.port;
import java.io.*;
class WeaponTest {
 public static void main(String[] args)throws Exception {
  for(String s:"two swo one sou ham hue lan gun axe gaxe rod bow lbg hbg".split(" ")) {
   if(s.equals("swo")) { ArmorSkin.install(new File(args[1]),new File(args[0]),s,"002","003"); continue; }
   ArmorSkin.install(new File(args[1]),new File(args[0]),s,"001","002");
  }
 }
}
