#!/usr/bin/env python3
# Runs on the phone, as root: notes every change of a supply of the PM6125 and PMR735A: voltage set (mV)
# and switched on or off, as seen in the chips themselves, so also what the modem asks for. It only reads.
# Changes go to standard output and to /dev/pmsg0, which survives a reset (watch-secure.c explains it).
#   python3 watch-supplies.py SECONDS       with 0: show the state once
import os, sys, time

R = '/sys/kernel/debug/regmap/0-0%d/registers'
BLOCKS = {1: [('pm6125_s%d' % (i + 1), 0x14 + 3 * i) for i in range(8)] + [('pm6125_l%d' % (i + 1), 0x40 + i) for i in range(24)],
          4: [('pmr735a_s1', 0x9b), ('pmr735a_s2', 0x9e), ('pmr735a_s3', 0xa1)] + [('pmr735a_l%d' % (i + 1), 0xc1 + i) for i in range(7)]}
regs = []
for sid, blocks in BLOCKS.items():
    fd = os.open(R % sid, os.O_RDONLY)
    regs += [(name, fd, block * 256 + 0x40) for name, block in blocks]


def state(fd, a):
    os.lseek(fd, a * 9, 0)
    t = os.read(fd, 63).decode().split('\n')
    v = [0 if 'XX' in x else int(x.split()[1], 16) for x in t if x]
    return v[0] | v[1] << 8, v[5], v[6]


now = {}
for n, fd, a in regs:
    now[n] = state(fd, a)
if sys.argv[1] == '0':
    for n, v in now.items():
        print('%-11s %4d mV mode %x on=%s' % (n, v[0], v[1], '%02x' % v[2]))
    raise SystemExit
out = os.open('/dev/pmsg0', os.O_WRONLY)
t0 = time.clock_gettime(time.CLOCK_BOOTTIME)
rounds = 0
while (t := time.clock_gettime(time.CLOCK_BOOTTIME)) < t0 + float(sys.argv[1]):
    rounds += 1
    for n, fd, a in regs:
        v = state(fd, a)
        if v != now[n]:
            line = 'SUP %.4f %s %d mV mode %x on=%s -> %d mV mode %x on=%s\n' % (
                time.clock_gettime(time.CLOCK_BOOTTIME), n, *now[n][:2], '%02x' % now[n][2], *v[:2], '%02x' % v[2])
            os.write(out, line.encode())
            print(line, end='', flush=True)
            now[n] = v
print('SUP end (on=80 is on, 00 off), %.1f ms per round' % (1000 * float(sys.argv[1]) / rounds))
