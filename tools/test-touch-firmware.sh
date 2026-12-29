#!/usr/bin/env bash
# Runs the touch driver's own file reader on this computer, on the real firmware file. It touches no phone.
set -euo pipefail
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
work=$(mktemp -d); trap 'rm -rf "$work"' EXIT
file=${1:-$root/private/firmware/linux/ilitek/ili7807s-tianma.hex}
python3 -I - "$root/kernel/patches/0004-ilitek-tddi-spi-touch.patch" "$work/t.c" <<'PY'
import re, sys
text = open(sys.argv[1]).read().split("+++ b/drivers/input/touchscreen/ilitek_tddi_spi.c", 1)[1]
src = "\n".join(l[1:] for l in text.splitlines() if l.startswith("+"))
part = lambda a, b: src[src.index(a):src.index(b)]
open(sys.argv[2], "w").write("""
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32;
#define SZ_256K 0x40000
struct device { int x; }; struct spi_device { struct device dev; };
struct firmware { size_t size; const u8 *data; };
#define dev_err(d, ...) ((void)(d), printf(__VA_ARGS__))
#define dev_info dev_err
static u32 be(const u8 *p, int n) { u32 v = 0; while (n--) v = v << 8 | *p++; return v; }
#define get_unaligned_be16(p) be(p, 2)
#define get_unaligned_be24(p) be(p, 3)
#define get_unaligned_be32(p) be(p, 4)
#define get_unaligned_le16(p) ((p)[0] | (p)[1] << 8)
static u32 crc32_be(u32 c, const u8 *p, size_t n)
{ while (n--) { c ^= (u32)*p++ << 24; for (int i = 0; i < 8; i++) c = c >> 31 ? c << 1 ^ 0x04c11db7 : c << 1; } return c; }
static int hex2bin(u8 *d, const u8 *s, size_t n)
{ for (; n--; s += 2) { char t[3] = { s[0], s[1] }, *e; *d++ = strtoul(t, &e, 16); if (e != t + 2) return -EINVAL; } return 0; }
""" + "\n".join(re.findall(r"^#define ILI_\S+\s+.*$", src, re.M)) + "\n" + part("struct ili_block {", "struct ili_ts {") + """
struct ili_ts { struct spi_device *spi; u8 *image; struct ili_block block[ILI_MAX_BLOCKS]; u16 width, height; };
""" + part("static int ili_parse_record", "static void ili_report") + """
int main(int argc, char **argv)
{
	static u8 b[1 << 20], image[ILI_IMAGE_SIZE];
	struct firmware fw = { fread(b, 1, sizeof(b), fopen(argv[1], "rb")), b };
	struct spi_device spi; struct ili_ts ts = { .spi = &spi, .image = image };
	if (ili_parse_firmware(&ts, &fw)) return puts("FAIL: the good file was refused"), 1;
	b[5000] ^= 1;	/* one wrong character */
	if (!ili_parse_firmware(&ts, &fw)) return puts("FAIL: a damaged file was accepted"), 1;
	b[5000] ^= 1; fw.size -= 700;	/* cut short */
	memset(ts.block, 0, sizeof(ts.block));
	for (; fw.size > 0; fw.size = fw.size * 2 / 3) ili_parse_firmware(&ts, &fw);
	return puts("PASS"), 0;
}
""")
PY
gcc -Wall -fsanitize=address,undefined -fno-sanitize-recover -o "$work/t" "$work/t.c"
"$work/t" "$file"
