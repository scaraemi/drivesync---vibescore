time.sleep(20); alive('avvio')
click(1454, 160, 2)
f = os.path.join(here, 'foto.jpg')
for k in range(3):
    if p.poll() is not None: break
    click(1277, 202, 3); shot('dialogo'); alive('dialogo')
    g.write(f, interval=.01); time.sleep(.5); g.press('enter'); time.sleep(4); shot('foto'); alive('foto')
    click(400, 750, 1)
