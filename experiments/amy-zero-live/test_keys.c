#include "keys.h"
#include <assert.h>
#include <linux/input.h>
#include <stdio.h>
static Event events[32]; static unsigned count;
static void emit(void *ctx, Event event) { (void)ctx; events[count++]=event; }
int main(void) {
    ZeroKeys z; zero_keys_init(&z,emit,0);
    zero_keys_event(&z,EV_KEY,KEY_Z,1); zero_keys_event(&z,EV_KEY,KEY_B,1); zero_keys_event(&z,EV_KEY,KEY_Q,1);
    assert(count==3 && events[0].note==60 && events[1].note==64 && events[2].note==67);
    zero_keys_event(&z,EV_KEY,KEY_Z,2); assert(count==3);
    zero_keys_event(&z,EV_KEY,KEY_2,1); zero_keys_event(&z,EV_KEY,KEY_4,1);
    zero_keys_event(&z,EV_KEY,KEY_Z,0); assert(count==4 && events[3].type==NOTE_OFF && events[3].part==0 && events[3].note==60);
    zero_keys_event(&z,EV_SYN,SYN_DROPPED,0); assert(events[4].type==PANIC);
    zero_keys_event(&z,EV_KEY,KEY_B,0); zero_keys_event(&z,EV_SYN,SYN_REPORT,0); zero_keys_event(&z,EV_KEY,KEY_B,0); assert(count==5);
    zero_keys_event(&z,EV_KEY,KEY_5,1); assert(events[5].type==ARM_RECORD);
    zero_keys_event(&z,EV_KEY,KEY_0,1); assert(z.quit && events[6].type==PANIC);
    zero_keys_init(&z,emit,0);
    count=0;
    zero_keys_event(&z,EV_KEY,KEY_ENTER,1);
    zero_keys_event(&z,EV_KEY,KEY_SPACE,1);
    zero_keys_event(&z,EV_KEY,KEY_SPACE,2);
    zero_keys_event(&z,EV_KEY,KEY_SPACE,1);
    assert(z.demo_confirm && count==0);
    zero_keys_event(&z,EV_KEY,KEY_SPACE,0);
    zero_keys_event(&z,EV_KEY,KEY_SPACE,1);
    assert(!z.demo_confirm && count==1 && events[0].type==LOAD_DEMO);
    zero_keys_event(&z,EV_KEY,KEY_ENTER,1);
    zero_keys_event(&z,EV_KEY,KEY_6,1);
    assert(count==2 && events[1].type==TRANSPORT);
    puts("Zero raw-key mapping passed; physical rollover remains unverified");
}
