#!/usr/bin/env python3
"""Packs a mainline Image and device tree so that Motorola's bootloader can start them from memory.

pack.py IMAGE DTB OUT.img --cmdline '...' [--ramdisk FILE] [--marks]
It writes OUT.img and OUT.img.kernel (the same kernel, not compressed, for QEMU). It touches no phone.
"""
import argparse
import gzip
import os
import struct
import subprocess
import tempfile
from pathlib import Path

PAD_SIZE, DTB_OFFSET = 0x180000, 0x1000
# G51: 200 rows of the boot picture from row 1800, and the console part of the ramoops area (see its device tree).
MARKS = [f"-DFB_MARK={0x85200000 + 1800 * 4320}", f"-DFB_MARK_SIZE={200 * 4320}", f"-DLOG_MARK={0xaf000000 + 0x3f800}"]
MAX_KERNEL = 100 << 20    # reported limit of the G62's bootloader

ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
ap.add_argument("image", type=Path)
ap.add_argument("dtb", type=Path)
ap.add_argument("out", type=Path)
ap.add_argument("--cmdline", required=True)
ap.add_argument("--ramdisk", type=Path, help="unused by our kernel, but the image format has a place for it")
ap.add_argument("--marks", action="store_true", help="G51 only: the stub draws a white bar and marks the crash log area")
args = ap.parse_args()
cross = os.environ.get("CROSS_COMPILE", "aarch64-linux-gnu-")

image = args.image.read_bytes()
if image[0x38:0x3C] != b"ARM\x64":
    raise SystemExit("Not an arm64 Image.")
runtime = struct.unpack_from("<Q", image, 16)[0]
total = PAD_SIZE + max(len(image), runtime)

with tempfile.TemporaryDirectory() as tmp:
    t = Path(tmp)
    subprocess.run([cross + "gcc", "-c", "-nostdlib", f"-DTOTAL_SIZE={total}", f"-DPAD_SIZE={PAD_SIZE}",
                    f"-DDTB_OFFSET={DTB_OFFSET}", *(MARKS if args.marks else []), Path(__file__).with_name("stub.S"), "-o", t / "o"], check=True)
    subprocess.run([cross + "ld", "-Ttext=0", "-o", t / "elf", t / "o"], check=True)
    subprocess.run([cross + "objcopy", "-O", "binary", "-j", ".text", t / "elf", t / "bin"], check=True)
    stub = (t / "bin").read_bytes()

    (t / "dtb").write_bytes(args.dtb.read_bytes())
    # Room for the command line.
    subprocess.run(["fdtput", "-p", "-t", "s", t / "dtb", "/chosen", "bootargs", args.cmdline], check=True)
    dtb = bytearray((t / "dtb").read_bytes())
    if len(stub) > DTB_OFFSET or DTB_OFFSET + len(dtb) > PAD_SIZE or dtb[:4] != b"\xd0\x0d\xfe\xed":
        raise SystemExit("The stub or the device tree does not fit.")
    dtb[:4] = bytes(4)
    kernel = bytearray(PAD_SIZE)
    kernel[:len(stub)] = stub
    kernel[DTB_OFFSET:DTB_OFFSET + len(dtb)] = dtb
    kernel += image
    if len(kernel) > MAX_KERNEL:
        raise SystemExit(f"Too big for the bootloader: {len(kernel)} bytes.")
    Path(f"{args.out}.kernel").write_bytes(kernel)
    (t / "gz").write_bytes(gzip.compress(kernel, 6, mtime=0))
    ramdisk = args.ramdisk or t / "empty"
    (t / "empty").write_bytes(gzip.compress(b"", mtime=0))
    subprocess.run(["mkbootimg", "--header_version", "3", "--kernel", t / "gz", "--ramdisk", ramdisk,
                    "--os_version", "11.0.0", "--os_patch_level", "2024-04", "--cmdline", args.cmdline,
                    "--output", args.out], check=True)
print(f"{args.out}: stub {len(stub)} bytes, device tree {len(dtb)} bytes, kernel {len(image) >> 20} MiB, "
      f"{total >> 20} MiB in memory")
