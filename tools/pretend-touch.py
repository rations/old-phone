#!/usr/bin/env python3
"""Runs on the phone, as root: a pretend finger and power button, for tests without a hand on the phone.
Put it there with: tools/devuan-shell.py --put tools/pretend-touch.py /run/touch.py
  python3 /run/touch.py wake|power|shot|state|hold:X,Y|X,Y ...   (1080x2460; the Menu button is at 90,2390)
wake: light the screen and slide to unlock. shot: power and volume down together. state: are the touch devices off, and how many menus are open."""
import glob, os, struct, subprocess, sys, time
dev = next(d for d in sorted(glob.glob('/sys/class/input/event*')) if 'Touch' in open(d + '/device/name').read() and 'Pivuan' not in open(d + '/device/name').read())
f = os.open('/dev/input/' + os.path.basename(dev), os.O_WRONLY)
def ev(*l):
    for t, c, v in l + ((0, 0, 0),):
        os.write(f, struct.pack('qqHHi', 0, 0, t, c, v))
n = 100
def down(x, y):
    global n; n += 1
    ev((3, 0x2f, 0), (3, 0x39, n), (3, 0x35, x), (3, 0x36, y), (1, 0x14a, 1), (3, 0, x), (3, 1, y))
def up():
    ev((3, 0x39, -1), (1, 0x14a, 0))
menu = lambda: subprocess.run(['pgrep', '-xc', 'jgmenu'], capture_output=True, text=True).stdout.strip()

k = next(d for d in sorted(glob.glob('/sys/class/input/event*')) if 'pwrkey' in open(d + '/device/name').read())
p = os.open('/dev/input/' + os.path.basename(k), os.O_WRONLY)
def power():
    for v in (1, 0):
        os.write(p, struct.pack('qqHHi', 0, 0, 1, 116, v) + struct.pack('qqHHi', 0, 0, 0, 0, 0)); time.sleep(.1)
    time.sleep(1.5)
def shot():
    d = next(d for d in sorted(glob.glob('/sys/class/input/event*')) if 'resin' in open(d + '/device/name').read())
    v = os.open('/dev/input/' + os.path.basename(d), os.O_WRONLY)
    for on in (1, 0):
        for f, c in ((p, 116), (v, 114)):
            os.write(f, struct.pack('qqHHi', 0, 0, 1, c, on) + struct.pack('qqHHi', 0, 0, 0, 0, 0)); time.sleep(.06)
    time.sleep(1)
def hold():
    down(500, 1200); time.sleep(.9); up(); time.sleep(1.5); return menu()
def slide(y):
    down(130, y); time.sleep(.2)
    for x in range(130, 1030, 45):
        ev((3, 0x35, x), (3, 0x36, y), (3, 0, x), (3, 1, y)); time.sleep(.02)
    time.sleep(.2); up(); time.sleep(1)

env = dict(l.split('=', 1) for l in open('/proc/%s/environ' % subprocess.run(['pgrep', '-xo', 'jwm'], capture_output=True, text=True).stdout.strip()).read().split(chr(0)) if '=' in l)
def dark():
    out = subprocess.run(['xinput', 'list', '--short'], capture_output=True, text=True, env=env).stdout
    lines = [l for l in out.splitlines() if 'Touch' in l]
    off = ['floating' in l for l in lines]
    return f'{sum(off)} of {len(off)} touch devices off'
Y = 2300

def tap(x, y, wait=1.5): down(x, y); time.sleep(.08); up(); time.sleep(wait)
def wake():
    if not dark().startswith('0'): power()
    slide(Y)
for a in sys.argv[1:]:
    if a == 'wake': wake()
    elif a == 'power': power()
    elif a == 'shot': shot()
    elif a == 'state': print(dark(), '; menus', menu())
    elif a.startswith('hold'): x, y = map(int, a[5:].split(',')); down(x, y); time.sleep(.9); up(); time.sleep(1.5)
    else: tap(*map(int, a.split(',')))
