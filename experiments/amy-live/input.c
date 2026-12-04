#include "input.h"
#include <string.h>
void input_init(Input *i, Emit emit, void *ctx) { memset(i, 0, sizeof(*i)); i->octave=4; i->emit=emit; i->context=ctx; }
void input_key(Input *i, int key, bool down, bool repeat) {
    if (key<0 || key>=24) return;
    if (down) {
        if (repeat || i->keys[key].down) return;
        int note=12*(i->octave+1)+key;
        if (note>127) return;
        i->keys[key].down=true; i->keys[key].part=i->part; i->keys[key].note=note;
        i->emit(i->context,(Event){NOTE_ON,i->part,note});
    } else if (i->keys[key].down) {
        i->emit(i->context,(Event){NOTE_OFF,i->keys[key].part,i->keys[key].note});
        i->keys[key].down=false;
    }
}
void input_stop(Input *i, int part) {
    for (int k=0;k<24;k++) if(i->keys[k].down && i->keys[k].part==part) i->keys[k].down=false;
    i->emit(i->context,(Event){STOP_PART,part,0});
}
void input_panic(Input *i) {
    for(int k=0;k<24;k++) i->keys[k].down=false;
    i->emit(i->context,(Event){PANIC,0,0});
}
