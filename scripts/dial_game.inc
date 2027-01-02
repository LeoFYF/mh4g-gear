#include "radial92.h"
#include "gear_wheel92.inc"
static LOCALE_CODE void publish92(void *ctx,int drawn){
 Dial92 *s=dial92();
 if(!s)return;
 const int open=scene_current()==2 && READ92(s->enabled) && READ92(s->ready);
 if(!open && !READ92(s->scene))return;
 SET92(s->scene,open);
 int serial=__atomic_exchange_n(&s->serial,0,__ATOMIC_ACQ_REL);
 int *out=s->work;
 gear_wheel_tick(open?ctx:0,out,READ92(s->request),open&&READ92(s->active)?serial:0);
 int selected=0;
 for(int i=0;i<out[0];i++)if((unsigned)out[i+4]>>24==(unsigned)out[1])selected=out[i+4];
 SET92(s->selected,selected);
 SET92(s->action,gear_game_state.action);
 SET92(s->drawn,drawn);
 __atomic_fetch_add(&s->seq,1,__ATOMIC_ACQ_REL);
 for(int i=0;i<50;i++)SET92(s->shown[i],out[i]);
 for(int i=0;i<4;i++)SET92(s->bar[i],(int)(gear_game_state.item_bar[i]*1000000.f));
 __atomic_fetch_add(&s->seq,1,__ATOMIC_RELEASE);
 if(out[2])SET92(s->ack,out[2]);
}
