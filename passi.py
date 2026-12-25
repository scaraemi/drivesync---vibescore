time.sleep(18); alive('avvio')
click(1454, 160, 2)
d = os.path.join(here, 'f')
for k in range(5):
    if p.poll() is not None: break
    click(1277, 202, 2.5)
    if k == 0:
        g.write(d, interval=.01); g.press('enter'); time.sleep(2)
        shot('dialogo')
        import ctypes.wintypes as wt
    # the first file of the list, with a double click
    loc = FILES[k] if 'FILES' in globals() else (600, 300)
    h = ctypes.windll.user32.GetForegroundWindow(); r = wt.RECT(); ctypes.windll.user32.GetWindowRect(h, ctypes.byref(r))
    print('finestra', r.left, r.top, r.right, r.bottom, flush=True)
    x, y = r.left + 260, r.top + 150 + 22 * k
    g.moveTo(x, y); time.sleep(.3); shot('prima'); g.doubleClick(); time.sleep(5); shot('foto%d' % k); alive('foto%d' % k)
    if ctypes.windll.user32.GetForegroundWindow() == h: g.press('escape'); time.sleep(1)
