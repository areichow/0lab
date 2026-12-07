#!/usr/bin/env python3
"""Exercise and profile large projects through the real UI, with software MIDI capture."""
import sys
sys.dont_write_bytecode = True
import argparse, importlib.util, os, pathlib, pty, pwd, tempfile, time, tty

def module(name,file):
    spec=importlib.util.spec_from_file_location(name,pathlib.Path(__file__).with_name(file))
    result=importlib.util.module_from_spec(spec); spec.loader.exec_module(result); return result
w=module('workflow','check-polyphonic.py'); fixtures=module('fixtures','large-projects.py')
p=argparse.ArgumentParser(); p.add_argument('binary');p.add_argument('--zero',action='store_true');p.add_argument('--mode',choices=['eight','sixteen','mixed','32'],default='32');p.add_argument('--results',type=pathlib.Path)
a=p.parse_args(); internal,external={'eight':(8,0),'sixteen':(16,0),'mixed':(8,16),'32':(16,16)}[a.mode]
user=pwd.getpwnam('rev') if a.zero else None
master,slave=pty.openpty(); out,outs=pty.openpty();tty.setraw(slave);tty.setraw(outs);os.set_blocking(out,False)
if user:
    for fd in (slave,outs): os.chown(os.ttyname(fd),user.pw_uid,user.pw_gid)
root=pathlib.Path(tempfile.mkdtemp(prefix='zeroacid-large-')) if not a.results else a.results
root.mkdir(exist_ok=True,parents=True)
try:
 with (w.DeviceKeyboard() if user else w.DesktopKeyboard(root,pathlib.Path(__file__).with_name('polyphonic-sdl-input.c'))) as keyboard:
  trial=w.Trial(root,str(pathlib.Path(a.binary).resolve()),keyboard,user,os.ttyname(slave))
  trial.project.parent.mkdir(parents=True)
  trial.project.write_text(fixtures.project(internal,external,os.ttyname(outs),bpm=160))
  if user:
   for path in (root/'data',root/'data/zeroacid',trial.project.parent,trial.project): os.chown(path,user.pw_uid,user.pw_gid)
  midi=bytearray()
  with trial.launch(a.mode):
   trial.enter(compatibility=True);trial.keys('ctrl+o','3',*'roundtrip','return')
   trial.wait(lambda:'Loaded ROUNDTRIP' in trial.log.read_text(),'large project load')
   # Reach the last bank directly and edit its final track, including >16.
   count=internal+external
   trial.keys('alt+3',*(['alt+2']*((count-1)%8)),'ctrl+e','h','s','j','ctrl+y','k','ctrl+s')
   trial.wait(lambda:'Saved ROUNDTRIP' in trial.log.read_text(),'large save')
   saved=trial.project.read_bytes()
   assert int(saved.decode().split('tracks ')[1].split()[0])==count
   slots=[line for line in saved.decode().splitlines() if line.startswith('slot ')]
   assert int(slots[-2].split()[1])==count-1,slots[-2:]
   trial.keys('ctrl+r')
   start=time.monotonic();iteration=0
   while not trial.recording_ready():
    assert time.monotonic()-start<28,'capture timeout'
    midi.extend(w.drain_output(out))
    if iteration%20==0: trial.keys('alt+1','alt+2','ctrl+i','ctrl+y')
    time.sleep(.05);iteration+=1
   midi.extend(w.drain_output(out));w.profile_rss(trial)
   trial.keys('ctrl+q')
  (root/'midi.bin').write_bytes(midi)
  if external:
   assert 0xfa in midi and 0xfc in midi and midi.count(0xf8)>=700,len(midi)
   # Parse complete channel messages, allowing interleaved MIDI real time.
   channels=set();status=0;data=[]
   for byte in midi:
    if byte>=248: continue
    if byte>=128: status=byte;data=[];continue
    data.append(byte)
    if 128<=status<240 and len(data)==(1 if status&240 in (192,208) else 2):
     if status&240==144 and data[1]: channels.add((status&15)+1)
     data=[]
   assert channels==set(range(1,17)),channels
  (capture,)=trial.wavs.glob('*.wav');trial.capture(capture)
  assert 'missing_frames=0' in trial.log.read_text()
  assert 'MIDI output overflows: 0' in trial.log.read_text()
  with trial.launch('reopen'):
   trial.enter(compatibility=True);trial.keys('ctrl+o','3',*'roundtrip','return')
   trial.wait(lambda:'Loaded ROUNDTRIP' in trial.log.read_text(),'reopen')
   trial.keys('ctrl+s');trial.wait(lambda:'Saved ROUNDTRIP' in trial.log.read_text(),'resave')
   assert trial.project.read_bytes()==saved
   trial.keys('ctrl+q')
  print(f'{a.mode}: {internal} internal + {external} external, high-track bank/edit/bar copy/reorder/save/reopen/song/stereo capture passed; MIDI {len(midi)} bytes; artifacts {root}',flush=True)
finally:
 for fd in (master,slave,out,outs): os.close(fd)
