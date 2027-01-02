#include "radial92.h"
extern u64 gear_steady_now(void);
extern _Bool scene_settings_open(void),stock_touch_editing(void);
extern u8 stock_touch_visible,stock_touch_stick_on,stock_stick_sprint,stock_touch_menu;
extern void stock_haptic_tap(void);
static void dial92_frame(void *input,int editing) {
 Dial92 *s=dial92(); if(!s)return;
 // Use the stick's own hysteresis (1.60 on / 1.45 off). A release,
 // an unrelated R press or the item-use movement gate is not a rim crossing.
 int tick=__atomic_exchange_n(&s->tickPending,0,__ATOMIC_ACQ_REL);
 // A touch dispatch can recompute the run flag between two frames.
 // Compare the actual run output to the last delivered state.
 const int tracking=stock_touch_stick_on && !stock_touch_menu && !editing && stock_touch_visible;
 const int sprint=tracking && stock_stick_sprint;
 const int changed=sprint!=s->sprint;
 s->sprint=sprint;
 if(changed && tracking && !stock_touch_editing() && !scene_settings_open()){
   stock_haptic_tap();tick=0;
 }
 const u64 now=gear_steady_now();
 const u64 last=READ92(s->heartbeat);
 const int scene=READ92(s->scene);
 if(!READ92(s->enabled)||!READ92(s->ready)||!scene||editing||
    !stock_touch_visible||scene_settings_open()||stock_touch_editing()||
    !last||now>last+500000000ull||last>now+500000000ull||!input){
   if(READ92(s->active)){
    SET92(s->active,0);SET92(s->held,0);SET92(s->pending,0);
    SET92(s->serial,0);s->secondUntil=s->fireEnd=s->pulseEnd=0;
    s->neutralUntil=s->useAt=0;
    s->consumed=READ92(s->ack);
   }
   return;
 }
 // The settings loop can suspend touch frames while the Android panel
 // keeps polling. Do not replay a pending gesture when the hunt resumes.
 const u64 prior=READ92(s->inputFrame);
 if(prior && now>prior+175000000ull){
   SET92(s->held,0);SET92(s->pending,0);SET92(s->serial,0);
   s->consumed=READ92(s->ack);s->secondUntil=s->fireEnd=s->pulseEnd=0;
   s->neutralUntil=s->useAt=0;
 }
 if(tick && prior && now<=prior+175000000ull)stock_haptic_tap();
 SET92(s->inputFrame,now);
 SET92(s->active,1);
 unsigned *pad=(unsigned*)input;
 // Match UiInput and the pinned 1.0.2.5 stock merge at 0x534ab8.
 // The two extended triggers follow both sticks, outside buttons.
 u8 *triggers=(u8*)input+12;
 // Circle pad x/y occupy bytes 4..7. The native stick also holds
 // R beyond its sprint rim. Preserve other buttons and the camera.
 const int moving=pad[1]!=0;
 const int busy=(*pad & (moving?0xfeffu:0xffffu))||triggers[0]||triggers[1];
 int held=READ92(s->held),edge=__atomic_exchange_n(&s->pending,0,__ATOMIC_ACQ_REL);
 if(edge){s->pulse=edge;s->pulseEnd=now+44000000;}
 if(held)s->pulse=held;
 unsigned mask=held?held:(now<s->pulseEnd?s->pulse:0);
 // Revalidate selected slot and stack even if a menu interrupted the acknowledgement.
 int ack=READ92(s->ack);
 if(ack && ack!=s->consumed){
    s->consumed=ack;
    if(!mask && !busy && READ92(s->selected)==READ92(s->request)){
      s->fireEnd=0;
      s->useAt=moving ? now+100000000ull : now;
      s->neutralUntil=moving ? now+265000000ull : 0;
      s->secondAt=0;
      s->secondUntil=READ92(s->drawn)==1?now+2500000000ull:0;
    }
 }
 if(mask||busy||READ92(s->selected)!=READ92(s->request)){
   s->secondUntil=s->fireEnd=s->useAt=s->neutralUntil=0;
 }
 if(s->useAt && now>=s->useAt){
   s->useAt=0;s->fireEnd=now+75000000ull;
 }
 if(now<s->neutralUntil || s->secondUntil>now || now<s->fireEnd){
   if(moving)*pad &= ~256u;
   pad[1]=0;
 }
 if(!s->useAt && s->secondUntil>now){
   if(READ92(s->drawn)!=0)s->secondAt=0;
   // Match the stock item's buffer. The sheathed flag changes at the
   // start of putting the weapon away. Wait for the next hunter action.
   else if(!s->secondAt){
      s->awayAction=READ92(s->action);
      s->secondAt=now+60000000;
   }else if(now>=s->secondAt && READ92(s->action)!=s->awayAction){
      s->fireEnd=now+75000000;s->neutralUntil=now+150000000;s->secondUntil=0;
   }
 }
 *pad |= (mask&0xffffu) | (now<s->fireEnd?2048u:0u);
 if(mask&0x10000u)triggers[0]=1;
 if(mask&0x20000u)triggers[1]=1;
}
// Filter the host's layout selector, common to paint and hit testing. Leave
// the stick, camera, ZL/ZR, L, ranged aim, menus, HUD and editor alone.
__attribute__((naked)) void dial92_controls(void){
 __asm__("tbnz w1,#0,1f\nadrp x9,gear_dial92\nldr x9,[x9,:lo12:gear_dial92]\ncbz x9,1f\n"
         "ldr w10,[x9,#8]\ncbz w10,1f\ncmp w0,#2\nb.ls 2f\ncmp w0,#9\nb.eq 2f\n"
         "sub w10,w0,#11\ncmp w10,#2\nb.ls 2f\n"
         "sub w10,w0,#16\ncmp w10,#5\nb.hi 3f\ncmp w0,#18\nb.ne 2f\n"
         // C_ITEML / C_ITEMR, not the ranged ammo controls (22, 23).
         "3: sub w10,w0,#27\ncmp w10,#1\nb.ls 2f\n"
         "sub w10,w0,#48\ncmp w10,#3\nb.ls 2f\ncmp w0,#53\nb.eq 2f\n"
         "1: stp x29,x30,[sp,#-32]!\nb dial92_host_controls\n2: mov w0,wzr\nret\n");
}
