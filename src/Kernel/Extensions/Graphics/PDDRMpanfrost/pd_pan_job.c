// pd_pan_job.c - address space 0 and the job slots, polled
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MIT
// register offsets, values and the order of writes are from an mmio trace of one gles draw on the
// board (spec/observations/h618-gpu-job.txt), job descriptors from mesa's genxml (MIT)

#include <linux/kernel.h>
#include <linux/delay.h>
#include <linux/io.h>
#include <linux/platform_device.h>

#include "pd_pan.h"

#define JOB_IRQ_RAWSTAT		0x1000
#define JOB_IRQ_CLEAR		0x1004
#define JOB_IRQ_MASK		0x1008
#define JS(n, r)		(0x1800 + 0x80 * (n) + (r))
#define JS_HEAD_NEXT		0x40
#define JS_AFFINITY_NEXT	0x50
#define JS_CONFIG_NEXT		0x58
#define JS_COMMAND_NEXT		0x60
#define JS_FLUSH_ID_NEXT	0x70	// the trace copies gpu 0x38 here before each start
#define JS_CONFIG		0x87b00	// written for both slots in the trace
#define JS_START		1

#define GPU_FLUSH_ID		0x038
#define MMU_IRQ_RAWSTAT		0x2000
#define MMU_IRQ_CLEAR		0x2004
#define MMU_IRQ_MASK		0x2008
#define AS0(r)			(0x2400 + (r))
#define AS_TRANSTAB		0x00
#define AS_MEMATTR		0x08
#define AS_LOCKADDR		0x10
#define AS_COMMAND		0x18
#define AS_FAULTSTATUS		0x1c
#define AS_FAULTADDRESS		0x20
#define AS_STATUS		0x28
#define AS_TRANSCFG		0x30
#define AS_CMD_UPDATE		1
#define AS_CMD_LOCK		2
#define AS_CMD_FLUSH_PT		4	// after a mapping change
#define AS_CMD_FLUSH_MEM	5	// before the first table goes in
#define AS_MEMATTR_TRACE	0x888d88u
#define AS_LOCK_ALL		0x3f	// region 0, the largest size

static int
as_wait(struct pd_pan_dev *p)
{
	for (int i = 0; i < 100000; i++) {
		if ((pd_pan_rd(p, AS0(AS_STATUS)) & 1) == 0)
			return (0);
		udelay(1);
	}
	dev_err(&p->pdev->dev, "address space stuck, status %08x\n", pd_pan_rd(p, AS0(AS_STATUS)));
	return (-ETIMEDOUT);
}

static int
as_cmd(struct pd_pan_dev *p, u32 cmd)
{
	int error = as_wait(p);

	if (error == 0)
		pd_pan_wr(p, AS0(AS_COMMAND), cmd);
	return (error != 0 ? error : as_wait(p));
}

// the lock region is a base and log2(size) - 1 in the low six bits, as the trace writes it
static int
as_lock(struct pd_pan_dev *p, u64 va, u64 size)
{
	u32 bits = 15;

	while (bits < 63 && (1ull << bits) < size)
		bits++;
	va &= ~((1ull << bits) - 1);
	pd_pan_wr(p, AS0(AS_LOCKADDR), (u32)va | (bits - 1));
	pd_pan_wr(p, AS0(AS_LOCKADDR) + 4, (u32)(va >> 32));
	return (as_cmd(p, AS_CMD_LOCK));
}

int
pd_pan_as_enable(struct pd_pan_dev *p, u64 transtab)
{
	int error;

	pd_pan_wr(p, MMU_IRQ_CLEAR, 0xffffffffu);
	pd_pan_wr(p, MMU_IRQ_MASK, 0);
	pd_pan_wr(p, AS0(AS_LOCKADDR), AS_LOCK_ALL);
	pd_pan_wr(p, AS0(AS_LOCKADDR) + 4, 0);
	if ((error = as_cmd(p, AS_CMD_LOCK)) != 0 || (error = as_cmd(p, AS_CMD_FLUSH_MEM)) != 0)
		return (error);
	pd_pan_wr(p, AS0(AS_TRANSTAB), (u32)transtab);
	pd_pan_wr(p, AS0(AS_TRANSTAB) + 4, (u32)(transtab >> 32));
	pd_pan_wr(p, AS0(AS_MEMATTR), AS_MEMATTR_TRACE);
	pd_pan_wr(p, AS0(AS_MEMATTR) + 4, 0);
	pd_pan_wr(p, AS0(AS_TRANSCFG), 0);
	pd_pan_wr(p, AS0(AS_TRANSCFG) + 4, 0);
	return (as_cmd(p, AS_CMD_UPDATE));
}

// after page table entries for [va, va + size) changed
int
pd_pan_as_flush(struct pd_pan_dev *p, u64 va, u64 size)
{
	int error = as_lock(p, va, size);

	return (error != 0 ? error : as_cmd(p, AS_CMD_FLUSH_PT));
}

// runs one job chain on a slot and waits for it, 0 when every job in it completed
int
pd_pan_job_run(struct pd_pan_dev *p, u32 slot, u64 chain, unsigned int timeout_ms)
{
	u32 done = 1u << slot, failed = 1u << (16 + slot), raw = 0;

	if (pd_pan_rd(p, JS(slot, JS_COMMAND_NEXT)) != 0)
		return (-EBUSY);
	pd_pan_wr(p, JOB_IRQ_MASK, 0);
	pd_pan_wr(p, JOB_IRQ_CLEAR, done | failed);
	pd_pan_wr(p, JS(slot, JS_HEAD_NEXT), (u32)chain);
	pd_pan_wr(p, JS(slot, JS_HEAD_NEXT) + 4, (u32)(chain >> 32));
	pd_pan_wr(p, JS(slot, JS_AFFINITY_NEXT), pd_pan_rd(p, GPU_SHADER_PRESENT));
	pd_pan_wr(p, JS(slot, JS_AFFINITY_NEXT) + 4, 0);
	pd_pan_wr(p, JS(slot, JS_CONFIG_NEXT), JS_CONFIG);
	pd_pan_wr(p, JS(slot, JS_FLUSH_ID_NEXT), pd_pan_rd(p, GPU_FLUSH_ID));
	pd_pan_wr(p, JS(slot, JS_COMMAND_NEXT), JS_START);
	for (unsigned int i = 0; i < timeout_ms * 10; i++) {
		raw = pd_pan_rd(p, JOB_IRQ_RAWSTAT);
		if ((raw & (done | failed)) != 0)
			break;
		udelay(100);
	}
	pd_pan_wr(p, JOB_IRQ_CLEAR, done | failed);
	if ((raw & done) != 0 && (raw & failed) == 0)
		return (0);
	dev_err(&p->pdev->dev, "job chain %llx on slot %u: rawstat %08x, mmu %08x fault %08x at %08x%08x\n",
	    (unsigned long long)chain, slot, raw, pd_pan_rd(p, MMU_IRQ_RAWSTAT),
	    pd_pan_rd(p, AS0(AS_FAULTSTATUS)), pd_pan_rd(p, AS0(AS_FAULTADDRESS) + 4),
	    pd_pan_rd(p, AS0(AS_FAULTADDRESS)));
	// the slot registers at +0x00 head, +0x08 tail and +0x24 status, the last exception code
	dev_err(&p->pdev->dev, "slot %u: status %08x head %08x%08x tail %08x%08x\n", slot,
	    pd_pan_rd(p, JS(slot, 0x24)), pd_pan_rd(p, JS(slot, 0x04)), pd_pan_rd(p, JS(slot, 0x00)),
	    pd_pan_rd(p, JS(slot, 0x0c)), pd_pan_rd(p, JS(slot, 0x08)));
	pd_pan_wr(p, MMU_IRQ_CLEAR, 0xffffffffu);
	return ((raw & failed) != 0 ? -EIO : -ETIMEDOUT);
}
