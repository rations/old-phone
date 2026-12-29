// SPDX-License-Identifier: GPL-2.0-only
/*
 * Goes in front of the kernel. Motorola's bootloader starts any image at
 * 0xa0080000 and passes the device tree of the stock kernel. Mainline needs a
 * 2 MiB aligned start and our device tree, so:
 *
 *   PAD_SIZE is 0x180000, which puts the kernel at 0xa0200000.
 *   Our device tree sits at DTB_OFFSET. pack.py blanks its magic number, or the
 *   bootloader could mistake it for one of its own. It is put back here.
 *
 * With FB_MARK and LOG_MARK (pack.py --marks) it first shows that it ran: a white bar on the
 * bootloader's picture, and a line in the console part of the crash log area. Linux replaces
 * that line with its own log once its crash log driver starts.
 *
 * Runs with the MMU and data cache off, as the arm64 boot protocol says.
 */
	.text
	.globl	_start
_start:
	b	1f
	.long	0
	.quad	0x80000			/* text_offset; this bootloader ignores it */
	.quad	TOTAL_SIZE		/* memory needed, including the kernel's own */
	.quad	0xa			/* little endian, 4K pages, any address */
	.quad	0, 0, 0
	.ascii	"ARM\x64"
	.long	0

1:	adrp	x0, _start		/* page aligned: loaded at 0xa0080000 */
	add	x0, x0, #DTB_OFFSET
	ldr	w9, =0xedfe0dd0		/* d0 0d fe ed in memory */
	str	w9, [x0]
	dc	civac, x0
	dsb	sy
#ifdef FB_MARK
	ldr	x1, =FB_MARK
	ldr	x2, =FB_MARK_SIZE
	mov	x3, #-1
2:	stp	x3, x3, [x1], #16
	subs	x2, x2, #16
	b.hi	2b
	ldr	x1, =LOG_MARK
	adr	x2, mark
	mov	x3, #(mark_end - mark)
3:	ldr	w4, [x2], #4
	str	w4, [x1], #4
	subs	x3, x3, #4
	b.hi	3b
	dsb	sy
#endif
	mov	x1, xzr
	mov	x2, xzr
	mov	x3, xzr
	b	_start + PAD_SIZE
	.ltorg

#ifdef FB_MARK
/* struct persistent_ram_buffer: signature "DBGC", start, size, text */
	.balign	4
mark:	.ascii	"DBGC"
	.long	text_end - text
	.long	text_end - text
text:	.ascii	"old-phone stub ran; Linux did not reach its crash log driver\n"
text_end:
	.balign	4
mark_end:
#endif
