#!/usr/bin/env python3
"""Makes private/radio/unit-info.bin: the record that Motorola's kernel leaves for the modem in shared memory (hardware
revision, serial number, radio variant), from what this phone's own bootloader reported (private/hw/live.dts and
cmdline.txt). It holds the serial number: private. Layout: Motorola's drivers/mmi_info, struct mmi_unit_info."""
import pathlib, re, struct

hw = pathlib.Path(__file__).resolve().parent.parent / 'private/hw'
dts = (hw / 'live.dts').read_text()
args = dict(a.split('=', 1) for a in (hw / 'cmdline.txt').read_text().split() if '=' in a)


def number(name):
    found = re.search(r'^\t\t%s = <(0x[0-9a-f]+)>;' % re.escape(name), dts, re.M)
    return int(found[1], 16) if found else 0


def text(value, size):
    return value.encode()[:size - 1].ljust(size, b'\0')


found = re.search(r'^\t\tmmi,baseband = "(.*)";', dts, re.M)
radio = args.get('androidboot.radio', '')
try:
    radio_number = int(radio, 16)
except ValueError:
    radio_number = 0
record = struct.pack('<4I', 3, number('linux,hwrev'), number('linux,seriallow'), number('linux,serialhigh'))
record += text('', 33) + text(args['androidboot.serialno'], 65) + text(args.get('androidboot.carrier', ''), 65)
record += text(found[1] if found else '', 97) + text(args['androidboot.device'], 33)
record += bytes(-len(record) % 4) + struct.pack('<2I', radio_number, number('mmi,powerup_reason')) + text(radio, 33)
out = hw.parent / 'radio/unit-info.bin'
out.parent.mkdir(mode=0o700, exist_ok=True)
out.write_bytes(record.ljust(1024, b'\0'))
out.chmod(0o600)
print(f'{out}: revision {number("linux,hwrev"):#x}, device {args["androidboot.device"]}, radio {radio} '
      f'({radio_number:#x}), the serial number is in it but not shown')
