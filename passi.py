import ctypes.wintypes as wt
time.sleep(20); shot('avvio'); alive('avvio')
click(1555, 160, 2); shot('disponi')
d = os.path.join(here, 'f')
for k in range(5):
    if p.poll() is not None: break
    click(1277, 202, 2.5)
    if k == 0:
        g.write(d, interval=.01); g.press('enter'); time.sleep(2); shot('dialogo')
    h = ctypes.windll.user32.GetForegroundWindow(); r = wt.RECT(); ctypes.windll.user32.GetWindowRect(h, ctypes.byref(r))
    print('finestra', r.left, r.top, r.right, r.bottom, flush=True)
    g.moveTo(r.left + 260, r.top + 150 + 22 * k); time.sleep(.3); g.doubleClick(); time.sleep(4); shot('foto%d' % k); alive('foto%d' % k)
g.rightClick(700, 700); time.sleep(1.5); shot('destro'); alive('destro'); g.press('escape')
