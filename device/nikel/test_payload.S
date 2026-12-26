// Minimal arm64 Image payload for nikel LK entry test.
// It paints the LK and real mtkfb buffers, then requests PSCI SYSTEM_RESET.
// If LK enters this payload, the phone resets in ~2 seconds.

	.section .text
	.global _start

	// arm64 Image header: branch to _start at +0x40, then header fields.
	.word	0x14000010		// b _start
	.word	0xd503201f		// nop
	.quad	0x0000000000000000	// text_offset
	.quad	0x0000000000100000	// image_size
	.quad	0x000000000000000a	// flags
	.quad	0, 0, 0
	.word	0x644d5241		// magic "ARMd"
	.word	0

_start:
	// Paint 64 KiB at LK's handoff framebuffer.
	movz	x0, #0x5e60, lsl #16
	movk	x0, #0x5000
	movz	w1, #0xff, lsl #16
	movz	x2, #0x1, lsl #16
1:
	str	w1, [x0], #4
	subs	x2, x2, #4
	b.ne	1b

	// Paint 64 KiB at the real mtkfb base.
	movz	x0, #0xb83c, lsl #16
	movz	w1, #0xff, lsl #16
	movz	x2, #0x1, lsl #16
2:
	str	w1, [x0], #4
	subs	x2, x2, #4
	b.ne	2b

	// Give the panel / caches a moment.
	movz	x2, #0x400, lsl #16
3:
	subs	x2, x2, #1
	b.ne	3b

	// PSCI SYSTEM_RESET (SMC calling convention).
	movz	x0, #0x8400, lsl #16
	movk	x0, #0x0009
	smc	#0

4:
	wfi
	b	4b
