#include "input.h"
#include <assert.h>
#include <stdio.h>
static Event events[32]; static int count;
static void emit(void *p, Event e) { (void)p; events[count++]=e; }
int main(void) {
    Input i; input_init(&i,emit,0);
    input_key(&i,0,true,false); input_key(&i,0,true,true); assert(count==1);
    i.part=1; i.octave=5; input_key(&i,0,false,false);
    assert(count==2 && events[1].type==NOTE_OFF && events[1].part==0 && events[1].note==60);
    input_key(&i,4,true,false); assert(events[2].part==1 && events[2].note==76);
    input_key(&i,7,true,false); input_panic(&i); assert(events[4].type==PANIC);
    input_key(&i,4,false,false); input_key(&i,7,false,false); assert(count==5);
    input_key(&i,1,true,false); i.part=0; input_key(&i,2,true,false); input_stop(&i,1);
    input_key(&i,1,false,false); input_key(&i,2,false,false);
    assert(count==9 && events[7].type==STOP_PART && events[8].type==NOTE_OFF && events[8].part==0);
    puts("input regressions passed");
}
