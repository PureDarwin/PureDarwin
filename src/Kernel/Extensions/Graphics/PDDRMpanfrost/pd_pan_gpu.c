// pd_pan_gpu.c - mali bifrost bring-up: identify, soft reset, power the l2, tiler and cores
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MIT

#include <linux/kernel.h>
#include <linux/delay.h>
#include <linux/io.h>
#include <linux/platform_device.h>

#include "pd_pan.h"

static int
wait_bits(struct pd_pan_dev *p, u32 reg, u32 mask, u32 want)
{
	for (int i = 0; i < 10000; i++) {
		if ((pd_pan_rd(p, reg) & mask) == want)
			return (0);
		udelay(10);
	}
	return (-ETIMEDOUT);
}

int
pd_pan_gpu_init(struct pd_pan_dev *p)
{
	struct device *dev = &p->pdev->dev;
	u32 shaders, tiler, l2;

	p->id = pd_pan_rd(p, GPU_ID);
	if (p->id == 0 || p->id == 0xffffffffu) {
		dev_err(dev, "no gpu answers: id %08x\n", p->id);
		return (-ENODEV);
	}
	dev_info(dev, "mali id %04x r%up%u, l2 %08x tiler %08x mmu %08x as %02x js %x\n",
	    p->id >> 16, (p->id >> 12) & 0xf, (p->id >> 4) & 0xff,
	    pd_pan_rd(p, GPU_L2_FEATURES), pd_pan_rd(p, GPU_TILER_FEATURES),
	    pd_pan_rd(p, GPU_MMU_FEATURES), pd_pan_rd(p, GPU_AS_PRESENT),
	    pd_pan_rd(p, GPU_JS_PRESENT));

	pd_pan_wr(p, GPU_IRQ_MASK, 0);
	pd_pan_wr(p, GPU_IRQ_CLEAR, 0xffffffffu);
	pd_pan_wr(p, GPU_COMMAND, GPU_CMD_SOFT_RESET);
	if (wait_bits(p, GPU_IRQ_RAWSTAT, GPU_IRQ_RESET_DONE, GPU_IRQ_RESET_DONE) != 0) {
		dev_err(dev, "soft reset did not finish, rawstat %08x\n",
		    pd_pan_rd(p, GPU_IRQ_RAWSTAT));
		return (-ETIMEDOUT);
	}
	pd_pan_wr(p, GPU_IRQ_CLEAR, 0xffffffffu);

	// the l2 first, then the tiler and shader cores behind it
	l2 = pd_pan_rd(p, GPU_L2_PRESENT);
	tiler = pd_pan_rd(p, GPU_TILER_PRESENT);
	shaders = pd_pan_rd(p, GPU_SHADER_PRESENT);
	pd_pan_wr(p, GPU_L2_PWRON, l2);
	if (wait_bits(p, GPU_L2_READY, l2, l2) != 0) {
		dev_err(dev, "l2 did not power up: ready %08x\n", pd_pan_rd(p, GPU_L2_READY));
		return (-ETIMEDOUT);
	}
	pd_pan_wr(p, GPU_TILER_PWRON, tiler);
	pd_pan_wr(p, GPU_SHADER_PWRON, shaders);
	if (wait_bits(p, GPU_TILER_READY, tiler, tiler) != 0 ||
	    wait_bits(p, GPU_SHADER_READY, shaders, shaders) != 0) {
		dev_err(dev, "cores did not power up: tiler %08x shader %08x\n",
		    pd_pan_rd(p, GPU_TILER_READY), pd_pan_rd(p, GPU_SHADER_READY));
		return (-ETIMEDOUT);
	}
	// written after power-up in the trace, meaning unknown
	pd_pan_wr(p, 0xf04, 0x20000);
	pd_pan_wr(p, 0xf08, 0);
	dev_info(dev, "powered: l2 %x tiler %x shaders %x\n", l2, tiler, shaders);
	return (0);
}
