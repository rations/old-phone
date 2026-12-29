#!/usr/bin/env python3
# Runs on the phone, as root: shows why the phone last reset. It only reads.
#   PON: the power chips' own records (debugfs). TZ: the secure firmware's diagnostic area, which it points to from
#   the shared memory at 0xc125720, and the copy that Motorola's bootloader keeps at 0xaefa2000 after some resets.
# Layout of the area: struct tzdbg_t in Motorola's drivers/firmware/qcom/tz_log.c.
# Usage: python3 reset-record.py [RAW_DIR]     RAW_DIR gets copies of the memory areas (private)
import mmap, os, struct, sys

raw = sys.argv[1] if len(sys.argv) > 1 else None
PONS = {0: 'PM6125', 2: 'PM7250B', 4: 'PMR735A', 6: 'PMK8350'}


def pon():
    for sid, name in PONS.items():
        regs = []
        for base in (0x8c0, 0x13c0):
            try:
                with open(f'/sys/kernel/debug/regmap/0-0{sid}/registers', 'rb', buffering=0) as f:
                    f.seek(base * 9)
                    regs.append(f'{base:04x}: ' + ' '.join(l.split()[1].decode() for l in f.read(9 * 16).splitlines()))
            except (OSError, IndexError) as e:
                regs.append(f'{base:04x}: {e}')
        print(f'PON {name:8}', ' | '.join(regs))


def mem(addr, size):
    fd = os.open('/dev/mem', os.O_RDONLY | os.O_SYNC)
    base = addr & ~4095
    m = mmap.mmap(fd, (addr - base + size + 4095) & ~4095, mmap.MAP_SHARED, mmap.PROT_READ, offset=base)
    os.close(fd)
    words = memoryview(m).cast('I')     # one aligned 32-bit read at a time: some of this is not ordinary memory
    first = (addr - base) // 4
    return struct.pack(f'<{size // 4}I', *(words[first + i] for i in range(size // 4)))


def save(name, data):
    if raw:
        os.makedirs(raw, mode=0o700, exist_ok=True)
        with open(f'{raw}/{name}', 'wb') as f:
            f.write(data)


def diag(name, d):
    magic, version, cpus, vmid, boot, reset, ints, ring, ringlen = struct.unpack_from('<9I', d)
    print(f'TZ {name}: magic {magic:08x} version {version:08x}')
    if magic != 0x747a6461:
        print('   no record; bytes that are not zero:', sum(b != 0 for b in d))
        return
    print('   offsets', *(hex(v) for v in (vmid, boot, reset, ints, ring, ringlen)))
    for c in range(min(cpus, 8)):
        print('   cpu', c, 'reset type %#x count %d' % struct.unpack_from('<II', d, reset + 8 * c))
    n = struct.unpack_from('<I', d, ints - 4)[0]
    wide = 4      # bytes of a count; the 64 entries end before the ring at 0x11c0, so they cannot be 8
    for i in range(min(n, 64)):
        at = ints + i * (24 + wide * 8)
        if at + 24 + wide * 8 > len(d):
            break
        num, text = struct.unpack_from('<I16s', d, at + 4)
        counts = struct.unpack_from('<8Q' if wide == 8 else '<8I', d, at + 24)
        print(f'   int {num:4} {text.split(bytes(1))[0].decode(errors="replace"):16}', *counts)


pon()
imem = mem(0xc125000, 0x1000)
save('imem', imem)
where, = struct.unpack_from('<I', imem, 0x720)
print(f'TZ area at {where:#x}')
print('restart words', *(f'{o:#x}={struct.unpack_from("<I", imem, o)[0]:08x}' for o in (0x1c, 0x65c, 0x6dc)))
if where == 0x0c116000:
    d = mem(where, 0x3000)
    save('tz', d)
    diag('now', d)
b = mem(0xaefa2000, 0x30000)
save('tzlog-copy', b)
diag('copy', b[:0x3000])
w = mem(0xaefd2000, 0x2e000)
save('cpuctx', w)
print('CPU registers copy: bytes that are not zero', sum(x != 0 for x in w))
