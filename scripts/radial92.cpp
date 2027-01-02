#include <jni.h>
#include <time.h>
#include "radial92.h"
static Dial92 pool{};
extern "C" JNIEXPORT Dial92 *gear_dial92_ref(){return &pool;}
#define BRIDGE92(ret,n) extern "C" JNIEXPORT ret JNICALL Java_com_mh4u_port_TouchDials_##n
BRIDGE92(void,mode)(JNIEnv*,jclass,jboolean enabled,jboolean ready){
 SET92(pool.ready,0);SET92(pool.tickPending,0);SET92(pool.held,0);SET92(pool.pending,0);
 SET92(pool.request,0); SET92(pool.serial,0);
 SET92(pool.enabled,int(enabled)); SET92(pool.ready,int(ready));
}
BRIDGE92(void,tick)(JNIEnv*,jclass){
 if(READ92(pool.ready)&&READ92(pool.active)) SET92(pool.tickPending,1);
}
BRIDGE92(void,press)(JNIEnv*,jclass,jint mask){
 if (!READ92(pool.ready)||!READ92(pool.active)) mask=0;
 mask &= 0x30f03;
 int last=__atomic_exchange_n(&pool.held,mask,__ATOMIC_ACQ_REL);
 if (mask && mask!=last)SET92(pool.pending,mask);
}
BRIDGE92(void,pick)(JNIEnv*,jclass,jint item,jint serial){
 if (!READ92(pool.ready)||!READ92(pool.active)||serial<=0||item<=0)return;
 SET92(pool.request,item); SET92(pool.serial,serial);
}
BRIDGE92(jint,sample)(JNIEnv*e,jclass,jintArray dest){
 timespec now{};clock_gettime(CLOCK_MONOTONIC,&now);
 const unsigned long long t=(unsigned long long)now.tv_sec*1000000000ull+now.tv_nsec;
 SET92(pool.heartbeat,t);
 // A paused F1 menu stops the touch callback without losing window focus.
 // Drop both the visible overlay and its hit targets on the next UI poll.
 const auto frame=READ92(pool.inputFrame);
 if(!frame || t>frame+175000000ull)return 0;
 if (!READ92(pool.active)||!READ92(pool.enabled)||!READ92(pool.ready))return 0;
 if(!dest||e->GetArrayLength(dest)<58)return 0;
 int tmp[58];
 for(int pass=0;pass<3;pass++){
  int n=READ92(pool.seq);
  if(n&1)continue;
  for(int i=0;i<50;i++)tmp[i]=READ92(pool.shown[i]);
  for(int i=0;i<4;i++){
   tmp[50+i]=READ92(pool.bar[i]);
   tmp[54+i]=READ92(pool.top[i]);
  }
  if(READ92(pool.seq)==n){
   e->SetIntArrayRegion(dest,0,58,tmp);return 1;
  }
 }
 return 2;
}
