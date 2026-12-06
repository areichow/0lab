#!/usr/bin/env python3
# Run as root on the Zero with no other ZeroAcid test active.
import sys
binary = sys.argv[1]
import importlib.util, pathlib, pwd, tempfile, subprocess, os, time, re
spec=importlib.util.spec_from_file_location('workflow',pathlib.Path(__file__).with_name('check-polyphonic.py')); w=importlib.util.module_from_spec(spec); spec.loader.exec_module(w)
w.KEY.update(mute=113,volumedown=114,volumeup=115,brightnessdown=224,brightnessup=225)
if subprocess.run(['pgrep','-x','zeroacid'],stdout=subprocess.DEVNULL).returncode == 0:
 raise RuntimeError('Quit the active ZeroAcid before running this test')
user=pwd.getpwnam('rev')
env=dict(os.environ,XDG_RUNTIME_DIR='/run/user/1000',DBUS_SESSION_BUS_ADDRESS='unix:path=/run/user/1000/bus')
def command(*args): return subprocess.check_output(['runuser','-u','rev','--',*args],env=env,text=True).strip()
def volume(): return int(re.search(r'(\d+)%',command('pactl','get-sink-volume','@DEFAULT_SINK@'))[1])
def mute(): return command('pactl','get-sink-mute','@DEFAULT_SINK@')
b=pathlib.Path('/sys/class/backlight/backlight/brightness'); original=b.read_text(); v=volume(); m=mute()
subprocess.run(['runuser','-u','rev','--','systemctl','--user','stop','APPLaunch.service'],env=env,check=True)
try:
 root=pathlib.Path(tempfile.mkdtemp(prefix='zeroacid-system-ui-'))
 with w.DeviceKeyboard() as k:
  trial=w.Trial(root,binary,k,user,'')
  with trial.launch('system-controls'):
   for context,keys in [('edit',[]),('help',['escape']),('naming',['escape','ctrl+o','2']),('legacy',['escape','ctrl+j'])]:
    trial.keys(*keys)
    before=volume(); trial.keys('volumedown'); time.sleep(.3); assert volume()==max(0,before-5),(context,volume())
    trial.keys('volumeup'); time.sleep(.3); assert volume()==before
    beforemute=mute(); trial.keys('mute'); time.sleep(.3); assert mute()!=beforemute
    trial.keys('mute'); time.sleep(.3); assert mute()==beforemute
    before=int(b.read_text()); trial.keys('brightnessdown'); time.sleep(.6); assert int(b.read_text())==max(10,before-5),(context,before,b.read_text())
    trial.keys('brightnessup'); time.sleep(.6); assert int(b.read_text())==before,(context,before,b.read_text())
    print(context,'system controls pass',flush=True)
   trial.keys('ctrl+q','ctrl+q')
finally:
 command('pactl','set-sink-volume','@DEFAULT_SINK@',str(v)+'%');command('pactl','set-sink-mute','@DEFAULT_SINK@','yes' if 'yes' in m else 'no');b.write_text(original)
 subprocess.run(['runuser','-u','rev','--','systemctl','--user','start','APPLaunch.service'],env=env,check=True)
