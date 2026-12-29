#!/usr/bin/env python3
# Runs commands as root in the phone's Devuan over the USB serial port:  tools/devuan-shell.py 'uptime' 'dmesg | tail'
# It logs in as "phone" with private/rootfs-password, which is never printed. The port must not be open elsewhere.
#   tools/devuan-shell.py --put FILE /path/on/the/phone    sends a file and compares its SHA-256
#   tools/devuan-shell.py --follow SECONDS FILE 'command'   writes the output to FILE as it comes, also if the phone crashes
import os,sys,tty,select,time,hashlib
from pathlib import Path
pw=(Path(__file__).resolve().parent.parent/'private/rootfs-password').read_text().strip().encode()
port=None
for t in Path('/sys/class/tty').glob('ttyACM*'):
    i=(t/'device').resolve()
    if (i.parent/'product').read_text().strip()=='old-phone Devuan': port='/dev/'+t.name
if not port: raise SystemExit('no Devuan port')
fd=os.open(port,os.O_RDWR|os.O_NOCTTY); tty.setraw(fd)
def rd(ends,to):
    b=b'';e=time.time()+to
    while time.time()<e:
        if select.select([fd],[],[],.3)[0]:
            b+=os.read(fd,65536)
            for x in ends:
                if x in b: return x,b
    raise SystemExit('timeout; got '+repr(b[-300:].replace(pw,b'***')))
K=(b'login: ',b'$ ',b'ROOT> ',b'# ')
def settle(t):
    b=b'';e=time.time()+t
    while time.time()<e:
        if select.select([fd],[],[],.4)[0]: b+=os.read(fd,65536)
        elif b.endswith(K): break
    return b
x=None; b=b''
for _ in range(5):
    os.write(fd,b'\n'); b=settle(6)   # a wrong password answer takes 3 s
    x=next((k for k in K if b.endswith(k)),None)
    if x: break
else: raise SystemExit('no prompt: '+repr(b[-200:].replace(pw,b'***')))
if x==b'login: ':
    time.sleep(.3); os.write(fd,b'phone\n'); rd([b'assword: '],10); time.sleep(.3); os.write(fd,pw+b'\n'); x,_=rd([b'$ ',b'incorrect'],15)
    if x!=b'$ ': raise SystemExit('login refused')
if x==b'$ ':
    os.write(fd,b'sudo -p PW""ASK -s\n'); 
    x,_=rd([b'PWASK',b'# '],10)
    if x==b'PWASK': os.write(fd,pw+b'\n'); rd([b'# '],10)
os.write(fd,b"stty -echo; PS1='ROOT> '; PS2=; bind 'set enable-bracketed-paste off' 2>/dev/null; echo RE\"\"ADY\n"); settle(3)
if sys.argv[1:2]==['--put']:
    src,dst=sys.argv[2:4]; size=os.path.getsize(src); h=hashlib.sha256(); sent=0; t=time.time()
    # head takes exactly this many bytes, so nothing of the file can reach the shell.
    os.write(fd,b"stty raw -echo; echo GO\"\"NOW; head -c %d >'%s'; stty sane -echo; sync; sha256sum '%s'; echo EN\"\"D_put\n"%(size,dst.encode(),dst.encode()))
    rd([b'GONOW'],10); time.sleep(.5)
    with open(src,'rb') as f:
        while True:
            b=f.read(65536)
            if not b: break
            h.update(b)
            while b:
                if not select.select([],[fd],[],30)[1]: raise SystemExit('the phone stopped taking data at %d'%sent)
                k=os.write(fd,b); b=b[k:]; sent+=k
    out=rd([b'END_put'],120)[1].decode(errors='replace')
    if h.hexdigest() not in out: raise SystemExit('FAIL: damaged on the way')
    print('sent %d bytes in %.0f s, checksum good'%(size,time.time()-t)); raise SystemExit(0)
if sys.argv[1:2]==['--follow']:
    end=time.time()+float(sys.argv[2]); tail=b''; why='time is up'
    with open(sys.argv[3],'wb',buffering=0) as f:
        os.write(fd,(sys.argv[4]+'; echo EN""D_follow\n').encode())
        while time.time()<end:
            if not select.select([fd],[],[],.3)[0]: continue
            try: b=os.read(fd,65536)
            except OSError: b=b''
            if not b: why='the phone is gone from USB'; break
            f.write(b); tail=(tail+b)[-40:]
            if b'END_follow' in tail: why='finished'; break
    print(why); raise SystemExit(0)
for n,c in enumerate(sys.argv[1:]):
    os.write(fd,(c+'; echo; echo EN""D_%d\n'%n).encode())
    print(rd([b'END_%d'%n],60)[1].split(b'END_')[0].decode(errors='replace').replace('\r','').replace('ROOT> ',''))
