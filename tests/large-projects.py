#!/usr/bin/env python3
"""Deterministic musical projects and 8/16/32-track profiling fixtures."""
from pathlib import Path
SYMBOLS = 'abcdefghijklmnopqrstuvwxyzABCDEF'

def project(internal=16, external=0, destination='CH345:0', bars=8, bpm=120):
    parts=[]
    names=['Bass','Chords','Lead','Drums','Arp','Answer','Pulse','Air','Low Keys','High Keys','Echo','Pluck','Offbeat','Texture','Accent','Bell']
    for i in range(max(internal, external)):
        if i < internal:
            drum=i==3
            parts.append(dict(engine='6w6' if drum else 'amy', patch=0 if drum else [31,14,4,31,18,135,31,14][i%8],
                              voices=0 if drum else 4 if i==1 else 2 if i==2 else 1,
                              channel=i+1, pan=0 if i in (0,3) else (-28 if i%2 else 28),name=names[i],part=i))
        if i < external:
            parts.append(dict(engine='midi',patch=0,voices=0,channel=i+1,pan=0,name=f'MIDI {i+1}',part=i))
    tracks=[f'tracks {len(parts)} {len(parts)+1}']; pattern=['pattern 0 1 '+str(bars)+' LARGE GROOVE']; note_id=1
    for slot,p in enumerate(parts):
        symbol=SYMBOLS[slot]; engine=p['engine']; drum=engine=='6w6'; index=p['part']
        level=65 if index<4 else 38
        tracks.extend([f"slot {slot} {slot+1} {p['voices']} 0 0 {p['pan']}",
            f"track {symbol} {'drum' if drum else 'melody'} {engine} {p['patch']} {level} 0 {p['channel']} 0 0 {p['name']}"])
        if engine=='midi': tracks.append(f"output {destination or '-'} {p['channel']} 0 0 1 7 10 74")
        kits=('6w6','8w8','9w9') if drum else (engine,)
        for kit in kits: tracks.extend([f'part {symbol} {kit}','endkit',f'controls {symbol} {kit} 0','endcontrols'])
        pattern.append(f'notes {slot+1}'); count=0
        for step in range(bars*16):
            bar=step//16; root=[36,36,41,43][bar%4]; beat=step%16
            notes=[]; duration=18000
            if drum:
                if beat%4==0: notes.append((36,105))
                if beat in (4,12): notes.append((38,92))
                if beat%2==0: notes.append((42,65 if beat%4 else 77))
                if beat==14: notes.append((46,68))
                duration=1
            elif engine=='midi':
                if beat in (0,8): notes=[(48+index%12,60)]; duration=72000
            elif index==0:
                if beat in (0,3,6,8,11,14): notes=[(root+[0,0,7,12][(beat//3)%4],100)]
            elif index==1:
                if beat in (0,8): notes=[(root+12+n,65) for n in (0,3,7,10)]; duration=168000
            elif index==2:
                if beat%2==0: notes=[(root+24+[0,7,10,7,3,0,12,10][beat//2],80)]; duration=34000
            elif beat%8==index%8:
                notes=[(root+12+(index%3)*12+[0,3,7,10][(bar+index)%4],48+index%12)]; duration=42000 if index%2 else 90000
            for pitch,velocity in notes:
                pattern.append(f'note {count} {note_id} {step*24000} {duration} {pitch} {velocity}'); count+=1;note_id+=1
        pattern.append('end')
        for kit in kits:
            pattern.append(f'part {symbol} {kit}')
            if kit==engine:
                parameter='mix_level' if drum else 'cc1' if engine=='midi' else 'pan'
                pattern.extend(f'auto {parameter} 0 {step} {45+(step//16+index)%5*6}' for step in range(0,bars*16,8))
            pattern.append('endkit')
    tracks.append(f"sync {2 if external and destination else 0} {destination if external and destination else '-'}")
    pattern.extend(['endpattern','entry 1 1'])
    return '\n'.join(['ZEROACID POLYPHONIC 5',f'song {bpm} 55 1 {note_id} 2 0 1 1 0 1 1',*tracks,*pattern])+'\n'

if __name__=='__main__':
    root=Path(__file__).resolve().parents[1]/'assets/projects'
    (root/'large-groove.zpoly').write_text(project(16))
    (root/'external-16.zpoly').write_text(project(0,16))
    (root/'mixed-32.zpoly').write_text(project(16,16))
