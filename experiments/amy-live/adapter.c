#include "adapter.h"
#include "amy.h"
#include <stdio.h>
void delay_ms(uint32_t ms) { (void)ms; }
void amy_platform_init(void) {}
void amy_platform_deinit(void) {}
void amy_update_tasks(void) {}
size_t amy_i2s_write(const uint8_t *p, size_t n) { (void)p; (void)n; return 0; }
int16_t *amy_render_audio(void) { return NULL; }
static void send(char *s) { amy_add_message(s); }
void adapter_start_engine(void) {
    amy_config_t c=amy_default_config();
    c.features.reverb=c.features.chorus=c.features.echo=0;
    c.platform.multithread=c.platform.multicore=0;
    c.max_oscs=128; c.max_voices=16; c.max_synths=4; c.max_buses=1;
    amy_start(c);
}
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
const int16_t *adapter_block(void) { return amy_simple_fill_buffer(); }
void adapter_stop(void) { amy_stop(); }
