// SPDX-License-Identifier: GPL-2.0
/*
 * Temporary nikel bring-up aid: paint a band on the display at key kernel
 * milestones.  The last colour visible on the panel localises an early hang
 * when no UART is available.
 *
 * LK hands over atag,videolfb-fb_base=0x5e605000, but the working 3.18 mtkfb
 * driver reports the real scanout buffer at 0xb83c0000, linebytes=4352,
 * 3 pages of 1920 lines.  Write to both, and to all three pages.
 */
#include <linux/types.h>
#include <linux/export.h>
#include <linux/io.h>
#include <asm/memory.h>
#include <asm/cacheflush.h>
#include <asm-generic/early_ioremap.h>

#define NIKEL_FB_LK_PHYS	0x5e605000UL
#define NIKEL_FB_REAL_PHYS	0xb83c0000UL
#define NIKEL_FB_STRIDE		4352U
#define NIKEL_FB_WIDTH		1080U
#define NIKEL_FB_BAND		16U
#define NIKEL_FB_EARLY_SIZE	0x00020000UL
#define NIKEL_FB_PAGE_0		0x00000000UL
#define NIKEL_FB_PAGE_1		0x007f8000UL
#define NIKEL_FB_PAGE_2		0x00ff0000UL

static void fb_fill_iomem(void __iomem *base, unsigned int color)
{
	unsigned int x, y;

	for (y = 0; y < NIKEL_FB_BAND; y++) {
		for (x = 0; x < NIKEL_FB_WIDTH; x++)
			writel(color, base + y * NIKEL_FB_STRIDE + x * 4);
	}
}

static void __init fb_fill_early(unsigned long phys, unsigned int color)
{
	void __iomem *p;

	p = early_ioremap(phys, NIKEL_FB_EARLY_SIZE);
	if (!p)
		return;
	fb_fill_iomem(p, color);
	early_iounmap(p, NIKEL_FB_EARLY_SIZE);
}

static void fb_fill_real(unsigned int color)
{
	void __iomem *p;
	unsigned long offs[3] = { NIKEL_FB_PAGE_0, NIKEL_FB_PAGE_1, NIKEL_FB_PAGE_2 };
	int i;

	for (i = 0; i < 3; i++) {
		p = ioremap(NIKEL_FB_REAL_PHYS + offs[i], NIKEL_FB_EARLY_SIZE);
		if (!p)
			continue;
		fb_fill_iomem(p, color);
		iounmap(p);
	}
}

void __init fb_debug_stage_early(unsigned int color)
{
	/* LK handoff buffer, then all three real scanout pages. */
	fb_fill_early(NIKEL_FB_LK_PHYS, color);
	fb_fill_early(NIKEL_FB_REAL_PHYS + NIKEL_FB_PAGE_0, color);
	fb_fill_early(NIKEL_FB_REAL_PHYS + NIKEL_FB_PAGE_1, color);
	fb_fill_early(NIKEL_FB_REAL_PHYS + NIKEL_FB_PAGE_2, color);
}

void fb_debug_stage(unsigned int color)
{
	u32 *p = (u32 *)__va(NIKEL_FB_LK_PHYS);
	unsigned int x, y;

	for (y = 0; y < NIKEL_FB_BAND; y++)
		for (x = 0; x < NIKEL_FB_WIDTH; x++)
			p[y * (NIKEL_FB_STRIDE / 4) + x] = color;
	dcache_clean_poc((unsigned long)p,
			 (unsigned long)p + NIKEL_FB_BAND * NIKEL_FB_STRIDE);

	fb_fill_real(color);
}
EXPORT_SYMBOL_GPL(fb_debug_stage);

void nikel_reset_now(void)
{
	void __iomem *p = ioremap(0x10007000, 0x100);

	if (!p)
		return;
	writel(0x22000001, p + 0x00);
	writel(0x1209, p + 0x14);
}

void __init nikel_early_reset(void)
{
	void __iomem *p = early_ioremap(0x10007000, 0x100);

	if (!p)
		return;
	writel(0x22000001, p + 0x00);
	writel(0x1209, p + 0x14);
	early_iounmap(p, 0x100);
}
