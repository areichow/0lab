#include "adapter.h"
#include "amy.h"
#include <stdio.h>
#include "../../src/instrument/amy_driver.h"
static void send(char *s) { amy_add_message(s); }
void adapter_start_engine(void) { amy_driver_start(); }
void adapter_start(void) {
    adapter_start_engine();
    send("i0iv4K1Z"); send("i1iv2K129Z");
}
void adapter_event(Event e) {
    char s[64];
    if(e.type==LOAD_DEMO) { send("i0K31Z"); send("i1K18Z"); }
    else if(e.type==PANIC) send("S131072Z");
    else if(e.type==STOP_PART) { snprintf(s,sizeof s,"i%dl0Z",e.part); send(s); }
    else { snprintf(s,sizeof s,"i%dn%dl%sZ",e.part,e.note,e.type==NOTE_ACCENT?"0.82":e.type==NOTE_ON?"0.7":"0"); send(s); }
}
const int16_t *adapter_block(void) { return amy_driver_render(); }
void adapter_stop(void) { amy_driver_stop(); }
