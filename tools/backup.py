#!/usr/bin/env python3
"""Copies the partitions of a phone running the RAM-only rescue system into private/backups/.

It only reads. Each partition is copied in small blocks, then compared with a checksum that the phone works
out in a second, separate read.
"""
import argparse
import datetime
import hashlib
import os
import re
import secrets
import select
import sys
import termios
import tty
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
# These hold the IMEI, the radio calibration and the sensor and SIM-lock data. Without them, stop.
VITAL = ("modemst1", "modemst2", "fsg", "fsc", "persist")
WANTED = ("boot", "vendor_boot", "dtbo", "vbmeta")
# Small enough never to fill this computer's serial buffer (640 KiB in Linux), which drops what does not fit.
BLOCK = 256 * 1024
ENDS = 128 * 1024


def find_port():
    """The second serial port (USB interface 2) of the rescue system."""
    ports = []
    for t in Path("/sys/class/tty").glob("ttyACM*"):
        interface = (t / "device").resolve()
        product = interface.parent / "product"
        if product.is_file() and product.read_text().strip() == "old-phone rescue":
            if (interface / "bInterfaceNumber").read_text().strip() == "02":
                ports.append("/dev/" + t.name)
    if len(ports) != 1:
        sys.exit(f"Expected one phone in the rescue system, found {len(ports)}.")
    return ports[0]


class Phone:
    def __init__(self, port):
        self.fd = os.open(port, os.O_RDWR | os.O_NOCTTY)
        tty.setraw(self.fd)
        termios.tcflush(self.fd, termios.TCIOFLUSH)
        self.buf = b""
        self.retries = 0

    def fill(self, timeout):
        if not select.select([self.fd], [], [], timeout)[0]:
            raise TimeoutError("the phone stopped answering")
        data = os.read(self.fd, 1 << 16)
        if not data:
            raise ConnectionError("the phone was disconnected")
        self.buf += data

    def line(self, timeout=10):
        while b"\n" not in self.buf:
            self.fill(timeout)
        line, self.buf = self.buf.split(b"\n", 1)
        return line.decode("ascii", "replace").strip()

    def ask(self, text):
        os.write(self.fd, text.encode() + b"\n")

    def hello(self):
        """Skip anything left over and return the phone's codename."""
        for _ in range(5):
            word = secrets.token_hex(8)
            self.ask("\nHELLO " + word)
            try:
                while True:
                    got = self.line(3).split()
                    if got[:2] == ["OK", word]:
                        return got[2]
            except TimeoutError:
                continue
        sys.exit("The rescue system does not answer on this port.")

    def list(self):
        self.ask("LIST")
        disks, parts = {}, []
        while (line := self.line()) != "END":
            f = line.split()
            if f[0] == "DISK":
                disks[f[1]] = int(f[2])
            elif f[0] == "PART" and len(f) == 5:
                parts.append((f[1], f[2], f[3], int(f[4])))
            else:
                sys.exit(f"Unexpected answer: {line}")
        return disks, parts

    def block(self, name, offset, size):
        """One block. Whatever arrives is dropped and asked for again if it is not complete."""
        for _ in range(10):
            self.ask(f"READ {name} {offset} {size}")
            try:
                while len(self.buf) < size:
                    self.fill(3)
            except TimeoutError:
                self.retries += 1
                self.hello()
                continue
            data, self.buf = self.buf, b""
            if len(data) == size:
                return data
            self.retries += 1
            self.hello()
        raise RuntimeError(f"{name}: block at {offset} did not arrive")

    def partition(self, name, size, path):
        """Copy a partition and compare it with the checksum the phone works out in a separate read."""
        with open(path, "xb") as out:
            for offset in range(0, size, BLOCK):
                out.write(self.block(name, offset, min(BLOCK, size - offset)))
            out.flush()
            os.fsync(out.fileno())
        self.ask(f"SUM {name}")
        answer = self.line(60 + size / 5e6).split()
        with open(path, "rb") as f:
            got = hashlib.file_digest(f, "sha256").hexdigest()
        if answer != ["OK", str(size), got]:
            raise RuntimeError(f"{name}: the copy does not match the phone")
        return got

    def ends(self, disk, size, path):
        """The first and last 128 KiB of a disk, which hold its partition tables, read twice."""
        n = min(ENDS, size)
        first, second = (self.block(disk, 0, n) + self.block(disk, size - n, n) for _ in range(2))
        if first != second:
            raise RuntimeError(f"{disk}: two reads differ")
        path.write_bytes(first)
        return hashlib.sha256(first).hexdigest()


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--device", default="cypfq", help="codename the phone must report (default: cypfq)")
    ap.add_argument("--max-mib", type=int, default=1024,
                    help="skip partitions larger than this, which are super and userdata (default: 1024)")
    ap.add_argument("--port", help="serial port, if it is not found by itself")
    ap.add_argument("--out", type=Path, default=ROOT / "private" / "backups")
    args = ap.parse_args()
    os.umask(0o077)

    phone = Phone(args.port or find_port())
    device = phone.hello()
    if device != args.device:
        sys.exit(f"This phone reports '{device}', not '{args.device}'. Nothing was read.")
    disks, parts = phone.list()

    base = {re.sub(r"_[ab]$", "", label) for _, _, label, _ in parts}
    missing = [v for v in VITAL if v not in base]
    if missing:
        print("WARNING: not found on this phone:", ", ".join(missing))
    odd = [w for w in WANTED if w not in base]
    if odd:
        print("Note: not found on this phone:", ", ".join(odd))

    dest = args.out / f"{device}-{datetime.datetime.now():%Y%m%d-%H%M%S}"
    dest.mkdir(parents=True)
    jobs = [(phone.ends, d, size, f"{d}.partition-tables.bin") for d, size in disks.items()]
    skipped = []
    # The irreplaceable partitions go first.
    for name, disk, label, size in sorted(parts, key=lambda p: re.sub(r"_[ab]$", "", p[2]) not in VITAL):
        if size > args.max_mib << 20:
            skipped.append(label)
        else:
            jobs.append((phone.partition, name, size, f"{disk}.{re.sub(r'[^A-Za-z0-9_.-]', '_', label)}.img"))
    failed = []
    with open(dest / "SHA256SUMS", "x") as sums:
        for n, (copy, source, size, name) in enumerate(jobs, 1):
            print(f"[{n}/{len(jobs)}] {name}" + (f" ({size / 1048576:.1f} MiB)" if copy == phone.partition else ""),
                  flush=True)
            for attempt in range(3):
                try:
                    digest = copy(source, size, dest / name)
                    sums.write(f"{digest}  {name}\n")
                    sums.flush()
                    break
                except (RuntimeError, TimeoutError) as e:
                    print(f"  {e}")
                    (dest / name).unlink(missing_ok=True)
                    phone.hello()
            else:
                failed.append(name)
    with open(dest / "partitions.txt", "x") as f:
        f.writelines(f"{n} {d} {label} {size}\n" for n, d, label, size in parts)

    print(f"\nSaved to {dest}. Blocks that had to be asked for again: {phone.retries}")
    if skipped:
        print("Skipped because of their size:", ", ".join(skipped))
    if failed or missing:
        sys.exit("NOT COMPLETE. " + "; ".join(filter(None, [
            failed and "failed: " + ", ".join(failed), missing and "missing: " + ", ".join(missing)])))
    print(f"All {len(jobs)} files match the phone. Now make a second copy on another disk and check it with:"
          "\n  sha256sum -c SHA256SUMS")


if __name__ == "__main__":
    main()
