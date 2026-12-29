/* SPDX-License-Identifier: GPL-2.0 */
/*
 * Runs on the phone, as root, while something resets it. Reads the secure firmware's interrupt counters (see
 * reset-record.py), the bus errors every few microseconds, and notes changes in /dev/pmsg0, memory that survives a
 * reset: /sys/fs/pstore/pmsg-ramoops-0 after the next start. A number like 6282 means CPU 6, interrupt 282.
 * At a bus error (281, 282) it also reads the buses' own error logs. That can freeze the phone, but the secure firmware
 * is about to reset it then anyway. Never read them at another time.
 *   watch-secure SECONDS
 * Build: aarch64-linux-gnu-gcc -O2 -static -nostdlib -include .../tools/include/nolibc/nolibc.h
 */
static uint64_t ticks(void)
{
	uint64_t v;

	__asm__ volatile("isb; mrs %0, cntvct_el0" : "=r"(v));
	return v;
}

static int out;
static volatile uint32_t *snoc, *cnoc;

static void note(const char *what, uint64_t t, unsigned int num, unsigned int was, unsigned int now)
{
	char b[100];
	uint64_t us = t * 10 / 192;
	int n = snprintf(b, sizeof(b), "SEC %u.%06u %s %u %x %x\n", (unsigned int)(us / 1000000),
			 (unsigned int)(us % 1000000), what, num, was, now);

	write(out, b, n);
}

static void bus_error(unsigned int num)
{
	/* ERRVLD, then ERRLOG0 to 3, low and high halves; the same places in both buses, at 0x100 and 0. */
	static const unsigned int at[] = { 0x10, 0x20, 0x28, 0x2c, 0x30, 0x34, 0x24, 0x38, 0x3c };
	unsigned int i, n = sizeof(at) / sizeof(*at);

	if (num % 1000 != 281 && num % 1000 != 282)
		return;
	for (i = 0; i < 2 * n; i++) {
		if (i == n)
			note("config bus next", ticks(), 0, 0, 0);
		note(i < n ? "system" : "config", ticks(), i, at[i % n], (i < n ? snoc : cnoc)[at[i % n] / 4]);
	}
}

int main(int argc, char **argv)
{
	int fd = open("/dev/mem", O_RDONLY | O_SYNC);
	volatile uint32_t *d, *at[600];
	uint32_t old[600];
	unsigned int num[600], n = 0, i, c, hot;
	uint64_t t, t0, beat = 0, worst = 0, last, rounds = 0;

	out = open("/dev/pmsg0", O_WRONLY);
	if (argc != 2 || fd < 0 || out < 0)
		return 1;
	d = mmap(NULL, 0x3000, PROT_READ, MAP_SHARED, fd, 0x0c116000);
	if (d == MAP_FAILED || d[0] != 0x747a6461)
		return 1;
	snoc = mmap(NULL, 0x1000, PROT_READ, MAP_SHARED, fd, 0x1880000);
	cnoc = mmap(NULL, 0x1000, PROT_READ, MAP_SHARED, fd, 0x1900000);
	if (snoc == MAP_FAILED || cnoc == MAP_FAILED)
		return 1;
	snoc += 0x100 / 4;
	/* 14 words each: flags, number, 16 letters of name, and one 32-bit count for each of the 8 CPUs. */
	/* First the bus errors, on any CPU; those are read every round, the rest in turn. */
	for (hot = 0, c = 0; c < 2; c++) {
		for (i = 0; i < 64 * 8; i++) {
			volatile uint32_t *e = d + d[6] / 4 + i / 8 * 14;

			if (e[1] && (e[1] == 281 || e[1] == 282) == !c) {
				num[n] = e[1] + 1000 * (i % 8);
				at[n++] = e + 6 + i % 8;
			}
		}
		if (!c)
			hot = n;
	}
	for (i = 0; i < n; i++)
		old[i] = *at[i];
	t0 = last = ticks();
	note("start", t0, n, 0, 0);
	for (;;) {
		uint32_t v;

		for (i = 0; i < hot; i++) {
			v = *at[i];
			if (v != old[i]) {
				note("INT", ticks(), num[i], old[i], v);
				bus_error(num[i]);
				old[i] = v;
			}
		}
		i = hot + rounds++ % (n - hot);
		v = *at[i];
		if (v != old[i]) {
			note("INT", ticks(), num[i], old[i], v);
			old[i] = v;
		}
		t = ticks();
		if (t - last > worst)
			worst = t - last;
		last = t;
		if (t - beat > 19200) {
			beat = t;
			note("alive", t, 0, 0, 0);
		}
		if (t - t0 > 19200000ull * atoi(argv[1]))
			break;
	}
	printf("SEC end: %u rounds of %u, longest %u us\n", (unsigned int)rounds, hot, (unsigned int)(worst * 10 / 192));
	return 0;
}
