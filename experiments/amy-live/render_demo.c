#include "adapter.h"
#include "amy.h"
#include "phrase.h"
#include <stdio.h>

typedef struct {
    int solo;
    char *comparison_patch;
} Render;

static void output(void *context, Event event)
{
    Render *render=context;
    if ((event.type==NOTE_ON || event.type==NOTE_ACCENT || event.type==NOTE_OFF) &&
        render->solo>=0 && render->solo!=event.part) return;
    adapter_event(event);
    if (event.type==LOAD_DEMO && render->comparison_patch)
        amy_add_message(render->comparison_patch);
}

int main(int argc, char **argv)
{
    if (argc!=2) return 2;
    /* Each invocation has exactly one AMY runtime. */
    Render renders[]={{-1,NULL},{0,NULL},{1,NULL},{0,"i0K1Z"},{1,"i1K17Z"}};
    char mode=argv[1][0];
    if (mode<'0' || mode>'4' || argv[1][1]) return 2;
    Render *render=&renders[mode-'0'];
    Phrase phrase;
    adapter_start();
    phrase_init(&phrase,output,render);
    phrase_event(&phrase,(Event){LOAD_DEMO,0,0});
    for(int i=0;i<4;i++) adapter_block();
    phrase_event(&phrase,(Event){TRANSPORT,0,0});
    for (unsigned frame=0;frame<182000;frame+=256) {
        phrase_tick(&phrase,frame);
        if (fwrite(adapter_block(),sizeof(int16_t),512,stdout)!=512) return 1;
    }
    adapter_stop();
    return fflush(stdout)!=0;
}
