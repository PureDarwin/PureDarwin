// pd_pan_soc_h616.c - allwinner h616/h618 gpu power domain, clocks and reset
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MIT
// every value is what the board showed with the gpu running (spec/observations/h618-gpu.txt)

#include <linux/kernel.h>
#include <linux/delay.h>
#include <linux/io.h>
#include <linux/device.h>

#include "pd_fbsd_os.h"
#include "pd_pan.h"

#define CCU_PHYS		0x03001000ull
#define CCU_PLL_GPU		0x030	// 0xb8002301 running: 432 mhz
#define CCU_GPU0_CLK		0x670	// 0x80000000 running: gate, pll-gpu, /1
#define CCU_GPU_BGR		0x67c	// 0x00010001 running: bus gate, reset deasserted
#define PLL_GPU_432MHZ		0xb8002301u
#define PLL_LOCK		(1u << 28)
#define PLL_LOCK_EN		(1u << 29)
#define GPU0_CLK_ON		0x80000000u
#define GPU_BGR_GATE		(1u << 0)
#define GPU_BGR_RESET		(1u << 16)

// prcm ppu block of the gpu domain (the dt's power-domains = <&prcm_ppu 2>)
#define PRCM_PHYS		0x07010000ull
#define PPU_GPU			0x250	// 0x10 at +0, 0x1 at +0x10 with the domain on
#define PPU_GPU_STATUS		0x260
// read back as 1 after mainline u-boot, and a gpu register read then stalls the bus. it reads
// back as 0 under linux with the gpu running, and clearing it is all the gpu needs on the board
#define PPU_GPU_HOLD		0x254

int
pd_pan_soc_h616_on(struct device *dev)
{
	u8 *ccu = pdos_map_phys(CCU_PHYS, 0x1000, 1);
	u8 *prcm = pdos_map_phys(PRCM_PHYS, 0x1000, 1);
	int i, error = 0;

	if (ccu == NULL || prcm == NULL) {
		error = -ENOMEM;
		goto out;
	}
	// how to switch the domain is not known yet, so it is only checked: u-boot leaves it on
	dev_info(dev, "ppu gpu domain %08x hold %08x status %08x\n", readl(prcm + PPU_GPU),
	    readl(prcm + PPU_GPU_HOLD), readl(prcm + PPU_GPU_STATUS));
	if (readl(prcm + PPU_GPU_HOLD) != 0) {
		writel(0, prcm + PPU_GPU_HOLD);
		udelay(10);
	}

	if ((readl(ccu + CCU_PLL_GPU) & 0x80000000u) == 0)
		writel(PLL_GPU_432MHZ, ccu + CCU_PLL_GPU);
	// after mainline u-boot it reads back 0x88002301, under linux 0xb8002301: the lock bit (28)
	// only shows once bit 29 is set too
	else if ((readl(ccu + CCU_PLL_GPU) & PLL_LOCK_EN) == 0)
		writel(readl(ccu + CCU_PLL_GPU) | PLL_LOCK_EN, ccu + CCU_PLL_GPU);
	for (i = 0; i < 1000 && (readl(ccu + CCU_PLL_GPU) & PLL_LOCK) == 0; i++)
		udelay(10);
	if (i == 1000) {
		dev_err(dev, "pll-gpu did not lock: %08x\n", readl(ccu + CCU_PLL_GPU));
		error = -ETIMEDOUT;
		goto out;
	}
	writel(GPU0_CLK_ON, ccu + CCU_GPU0_CLK);
	writel(readl(ccu + CCU_GPU_BGR) | GPU_BGR_GATE, ccu + CCU_GPU_BGR);
	udelay(10);
	writel(readl(ccu + CCU_GPU_BGR) | GPU_BGR_RESET, ccu + CCU_GPU_BGR);
	udelay(10);
	dev_info(dev, "pll-gpu %08x gpu0 %08x bgr %08x\n", readl(ccu + CCU_PLL_GPU),
	    readl(ccu + CCU_GPU0_CLK), readl(ccu + CCU_GPU_BGR));
out:
	if (ccu != NULL)
		pdos_unmap_phys(ccu, 0x1000);
	if (prcm != NULL)
		pdos_unmap_phys(prcm, 0x1000);
	return (error);
}
