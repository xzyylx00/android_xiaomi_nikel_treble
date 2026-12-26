// Minimal arm64 Image payload: if LK enters this, write the MTK top-RGU
// software-reset key and also request PSCI SYSTEM_RESET.  A quick reset proves
// LK entered the image; staying on the logo proves it did not.

	.section .text
	.global _start

	.word	0x14000010		// b _start at +0x40
	.word	0xd503201f		// nop
	.quad	0x0000000000000000	// text_offset
	.quad	0x0000000000100000	// image_size
	.quad	0x000000000000000a	// flags
	.quad	0, 0, 0
	.word	0x644d5241		// magic "ARMd"
	.word	0

_start:
	// MTK top-RGU: enable reset and write software-reset key.
	movz	x0, #0x1000, lsl #16
	movk	x0, #0x7000		// 0x10007000
	movz	w1, #0x2200, lsl #16
	movk	w1, #0x0001		// MODE key + enable
	str	w1, [x0, #0x00]
	mov	w1, #0x1209		// WDT_SWRST_KEY
	str	w1, [x0, #0x14]

	// Also try PSCI SYSTEM_RESET.
	movz	x0, #0x8400, lsl #16
	movk	x0, #0x0009
	smc	#0

1:
	wfi
	b	1b
