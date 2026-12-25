import ctypes, glob, os, subprocess, sys, time
ctypes.windll.user32.SetProcessDPIAware()
import pyautogui as g
g.FAILSAFE = False
os.makedirs('out', exist_ok=True)
n = 0
def shot(name=''):
    global n
    n += 1
    g.screenshot().convert('RGB').save(f'out/{n:02d}_{name}.jpg', quality=70)
cfg = os.path.join(os.environ['APPDATA'], 'MuseScore')
os.makedirs(cfg, exist_ok=True)
open(os.path.join(cfg, 'MuseScore4Development.ini'), 'w').write('[application]\nhasCompletedFirstLaunchSetup=true\n[project]\nlastUsedSaveLocationType=1\n')
exe = glob.glob('C:/app/src/**/MuseScore4.exe', recursive=True)[0]
here = os.getcwd()
p = subprocess.Popen([exe, os.path.join(here, 't.mscz')], cwd=os.path.dirname(exe))
def alive(what):
    print(time.strftime('%H:%M:%S'), what, 'exit', p.poll(), flush=True)
def click(x, y, w=1.0, **k):
    g.moveTo(x, y); time.sleep(.2); g.click(**k); time.sleep(w)
def drag(a, b, c, d):
    g.moveTo(a, b); time.sleep(.2); g.mouseDown(); g.moveTo(c, d, duration=.8); g.mouseUp(); time.sleep(1)
def run(cmd): subprocess.run(cmd, shell=True)
print(g.size())
exec(open('passi.py').read())
alive('fine')
