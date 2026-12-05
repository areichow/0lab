#include "keys.h"
#include <linux/input.h>
#include <string.h>

/* Raw TCA8418 evdev codes: ordinary alphabetic positions use Linux KEY_*.
   Number-row controls leave both pitched rows available simultaneously. */
static int pitch(unsigned code) {
    static const unsigned keys[]={KEY_Z,KEY_X,KEY_C,KEY_V,KEY_B,KEY_N,KEY_M,
                                  KEY_Q,KEY_W,KEY_E,KEY_R,KEY_T,KEY_Y,KEY_U,KEY_I,KEY_O,KEY_P};
    for (unsigned i=0;i<sizeof(keys)/sizeof(keys[0]);i++) if(keys[i]==code) return (int)i;
    return -1;
}
void zero_keys_init(ZeroKeys *z, Emit emit, void *ctx) { memset(z,0,sizeof(*z)); input_init(&z->input,emit,ctx); }
void zero_keys_event(ZeroKeys *z, unsigned type, unsigned code, int value) {
    Input *in=&z->input;
    if(type==EV_SYN && code==SYN_DROPPED) { input_panic(in); z->demo_confirm=z->space_down=false; z->syncing=true; return; }
    if(z->syncing) { if(type==EV_SYN && code==SYN_REPORT) z->syncing=false; return; }
    if(type!=EV_KEY) return;
    if (code == KEY_SPACE && value == 0) z->space_down=false;
    if (z->timing && code == KEY_SPACE) {
        if (value != 1 || z->space_down) return;
        z->space_down=true;
        if (z->demo_confirm) in->emit(in->context,(Event){LOAD_DEMO,0,0});
        z->demo_confirm=!z->demo_confirm;
        return;
    }
    if (value == 1) z->demo_confirm=false;
    int index=pitch(code);
    if(index>=0) { input_key(in,index,value!=0,value==2); return; }
    if(value!=1) return;
    if (code == KEY_ENTER) { z->timing = !z->timing; return; }
    if (z->timing && code >= KEY_3 && code <= KEY_9) {
        static const EventType actions[] = {TEMPO_STEP,TEMPO_STEP,SONG_SWING_STEP,
            SONG_SWING_STEP,TRACK_SWING_STEP,TRACK_SWING_STEP,TRACK_INHERIT};
        static const int changes[] = {-5,5,-5,5,-5,5,0};
        unsigned i = code - KEY_3;
        in->emit(in->context,(Event){actions[i],in->part,changes[i]});
        return;
    }
    switch(code) {
        case KEY_1: in->part=0; break;
        case KEY_2: in->part=1; break;
        case KEY_3: if(in->octave>0) in->octave--; break;
        case KEY_4: if(in->octave<8) in->octave++; break;
        case KEY_5: in->emit(in->context,(Event){ARM_RECORD,in->part,0}); break;
        case KEY_6: in->emit(in->context,(Event){TRANSPORT,0,0}); break;
        case KEY_7: in->emit(in->context,(Event){CLEAR_PHRASE,in->part,0}); break;
        case KEY_8: input_stop(in,in->part); break;
        case KEY_9: input_panic(in); break;
        case KEY_0: input_panic(in); z->quit=true; break;
    }
}
