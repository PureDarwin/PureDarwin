// SPDX-License-Identifier: MIT
// prints what the gfx ring was doing when a job timed out to the kernel log, PD has no devcoredump to read it from

#include <linux/kernel.h>
#include <linux/delay.h>
#include <linux/highmem.h>
#include <linux/string.h>

#include <drm/drm_print.h>
#include <drm/ttm/ttm_tt.h>

#include "amdgpu.h"
#include "amdgpu_gfx.h"
#include "amdgpu_job.h"
#include "amdgpu_res_cursor.h"
#include "amdgpu_vm.h"
#include "soc15.h"
#include "soc15_common.h"
#include "gc/gc_10_1_0_offset.h"

int printf(const char *fmt, ...);
int pd_drm_vsnprintf(char *buf, size_t size, const char *fmt, va_list ap);
long pd_drm_tunable_long(const char *path, long def);
void pd_amdgpu_hangdump(struct amdgpu_device *adev, struct amdgpu_job *job);

#define PD_HANG_WAVES	24	// printed, all are counted
#define PD_HANG_PCS	4	// places in shaders whose code is printed
#define PD_HANG_DWORDS	96

// gfx_v10_0_read_wave_data's order
enum { W_TYPE, W_STATUS, W_PC_LO, W_PC_HI, W_EXEC_LO, W_EXEC_HI, W_HW_ID1, W_HW_ID2, W_INST, W_GPR, W_LDS, W_TRAPSTS,
	W_IB_STS, W_IB_STS2, W_IB_DBG1, W_M0, W_MODE, W_COUNT };
// gfx11 has the same without the instruction, gfx12 also splits TRAPSTS up and adds more at the end
enum { W11_GPR = W_HW_ID2 + 1, W11_LDS, W11_TRAPSTS, W11_IB_STS, W11_IB_STS2, W11_IB_DBG1, W11_M0, W11_MODE, W11_COUNT };
enum { W12_GPR = W_HW_ID2 + 1, W12_LDS, W12_IB_STS, W12_IB_STS2, W12_IB_DBG1, W12_M0, W12_MODE, W12_STATE_PRIV,
	W12_EXCP_PRIV, W12_EXCP_USER, W12_TRAP_CTRL, W12_ACTIVE, W12_VALID_IDLE, W12_DVGPR_LO, W12_DVGPR_HI, W12_SCHED_MODE,
	W12_COUNT };
#define W_STATUS_VALID	(1u << 16)

static atomic_t pd_hang_printed;

static void
pd_hang_printfn(struct drm_printer *p, struct va_format *vaf)
{
	char line[160];

	pd_drm_vsnprintf(line, sizeof(line), vaf->fmt, *vaf->va);
	printf("amdgpu hang: %s", line);
}

// size bytes at the process's gpu address va, returns how many could be read. vm's root is locked
static size_t
pd_hang_read(struct amdgpu_device *adev, struct amdgpu_vm *vm, u64 va, void *buf, size_t size)
{
	struct dma_resv *root = vm->root.bo->tbo.base.resv;
	struct amdgpu_bo_va_mapping *mapping;
	struct amdgpu_bo *bo;
	u64 off, left;
	size_t got = 0;

	va &= AMDGPU_GMC_HOLE_MASK;
	mapping = amdgpu_vm_bo_lookup_mapping(vm, va / AMDGPU_GPU_PAGE_SIZE);
	if (mapping == NULL || mapping->bo_va == NULL || (bo = mapping->bo_va->base.bo) == NULL)
		return 0;
	off = va - mapping->start * AMDGPU_GPU_PAGE_SIZE + mapping->offset;
	left = (mapping->last + 1) * AMDGPU_GPU_PAGE_SIZE - va;
	size = min_t(u64, size, left);
	if (bo->tbo.base.resv != root && !dma_resv_trylock(bo->tbo.base.resv))
		return 0;
	if (bo->tbo.resource != NULL && bo->tbo.resource->mem_type == TTM_PL_VRAM) {
		struct amdgpu_res_cursor cur;

		amdgpu_res_first(bo->tbo.resource, off, size, &cur);
		got = min_t(u64, size, cur.size);
		amdgpu_device_vram_access(adev, cur.start, buf, got, false);
	} else if (bo->tbo.ttm != NULL && bo->tbo.ttm->pages != NULL &&
	    bo->tbo.ttm->pages[off >> PAGE_SHIFT] != NULL) {
		struct page *page = bo->tbo.ttm->pages[off >> PAGE_SHIFT];
		char *at = kmap(page);

		got = min_t(size_t, size, PAGE_SIZE - offset_in_page(off));
		memcpy(buf, at + offset_in_page(off), got);
		kunmap(page);
	}
	if (bo->tbo.base.resv != root)
		dma_resv_unlock(bo->tbo.base.resv);
	return got;
}

static void
pd_hang_words(struct amdgpu_device *adev, struct amdgpu_vm *vm, const char *what, u64 va)
{
	u32 w[PD_HANG_DWORDS];
	size_t n = 0;

	// a read ends where a page or a block of memory does
	while (n < sizeof(w)) {
		size_t got = pd_hang_read(adev, vm, va + n, (char *)w + n, sizeof(w) - n);
		if (got < 4)
			break;
		n += got & ~(size_t)3;
	}
	if (n == 0)
		printf("amdgpu hang: %s 0x%llx: not readable\n", what, (unsigned long long)va);
	for (size_t i = 0; i < n / 4; i += 8) {
		char line[8 * 9 + 1];
		size_t len = 0;

		for (size_t k = i; k < i + 8 && k < n / 4; k++)
			len += snprintf(line + len, sizeof(line) - len, " %08x", w[k]);
		printf("amdgpu hang: %s 0x%llx:%s\n", what, (unsigned long long)(va + i * 4), line);
	}
}

// the job's address space with its root locked, or NULL. *root is to be unlocked and put
static struct amdgpu_vm *
pd_hang_vm(struct amdgpu_device *adev, u32 pasid, struct amdgpu_bo **root)
{
	struct amdgpu_vm *vm;
	unsigned long flags;

	xa_lock_irqsave(&adev->vm_manager.pasids, flags);
	vm = xa_load(&adev->vm_manager.pasids, pasid);
	*root = vm != NULL ? amdgpu_bo_ref(vm->root.bo) : NULL;
	xa_unlock_irqrestore(&adev->vm_manager.pasids, flags);
	if (*root == NULL)
		return NULL;
	// a submit may hold it, and may wait for this very job
	for (int i = 0; !dma_resv_trylock((*root)->tbo.base.resv); i++) {
		if (i == 40) {
			amdgpu_bo_unref(root);
			return NULL;
		}
		msleep(5);
	}
	xa_lock_irqsave(&adev->vm_manager.pasids, flags);
	vm = xa_load(&adev->vm_manager.pasids, pasid);
	if (vm != NULL && vm->root.bo != *root)
		vm = NULL;
	xa_unlock_irqrestore(&adev->vm_manager.pasids, flags);
	if (vm == NULL) {
		dma_resv_unlock((*root)->tbo.base.resv);
		amdgpu_bo_unref(root);
	}
	return vm;
}

// a wave's registers, the first ones are the same on every generation. False when there is no wave
static bool
pd_hang_wave_line(int gfx, const u32 *w, int fields, char *line, size_t size)
{
	static const struct { u32 type; int count; } layouts[] = { { 2, W_COUNT }, { 3, W11_COUNT }, { 4, W12_COUNT } };

	if (fields != layouts[gfx - 10].count || w[W_TYPE] != layouts[gfx - 10].type || !(w[W_STATUS] & W_STATUS_VALID))
		return false;
	if (gfx == 10)
		snprintf(line, size, "inst %08x exec %08x%08x status %08x trapsts %08x ib_sts %08x %08x hw_id %08x %08x m0 %08x "
		    "mode %08x", w[W_INST], w[W_EXEC_HI], w[W_EXEC_LO], w[W_STATUS], w[W_TRAPSTS], w[W_IB_STS], w[W_IB_STS2],
		    w[W_HW_ID1], w[W_HW_ID2], w[W_M0], w[W_MODE]);
	else if (gfx == 11)
		snprintf(line, size, "exec %08x%08x status %08x trapsts %08x ib_sts %08x %08x hw_id %08x %08x m0 %08x mode %08x",
		    w[W_EXEC_HI], w[W_EXEC_LO], w[W_STATUS], w[W11_TRAPSTS], w[W11_IB_STS], w[W11_IB_STS2], w[W_HW_ID1],
		    w[W_HW_ID2], w[W11_M0], w[W11_MODE]);
	else
		snprintf(line, size, "exec %08x%08x status %08x state %08x excp %08x %08x ib_sts %08x %08x hw_id %08x %08x "
		    "m0 %08x mode %08x", w[W_EXEC_HI], w[W_EXEC_LO], w[W_STATUS], w[W12_STATE_PRIV], w[W12_EXCP_PRIV],
		    w[W12_EXCP_USER], w[W12_IB_STS], w[W12_IB_STS2], w[W_HW_ID1], w[W_HW_ID2], w[W12_M0], w[W12_MODE]);
	return true;
}

// every wave on the gpu, and the different places they are at
static int
pd_hang_waves(struct amdgpu_device *adev, int gfx, u64 *pcs)
{
	unsigned int found = 0;
	int n = 0;

	for (u32 se = 0; se < adev->gfx.config.max_shader_engines; se++)
	for (u32 sa = 0; sa < adev->gfx.config.max_sh_per_se; sa++)
	for (u32 simd = 0; simd < adev->gfx.config.max_cu_per_sh * 2; simd++)
	for (u32 wave = 0; wave < (gfx == 10 ? 20 : 16); wave++) {
		u32 w[32] = { 0 };
		char line[256];
		int fields = 0, i;
		u64 pc;

		// an instance is a wgp and one of its four simds, two for each cu
		mutex_lock(&adev->grbm_idx_mutex);
		amdgpu_gfx_select_se_sh(adev, se, sa, simd, 0);
		adev->gfx.funcs->read_wave_data(adev, 0, 0, wave, w, &fields);
		amdgpu_gfx_select_se_sh(adev, 0xffffffff, 0xffffffff, 0xffffffff, 0);
		mutex_unlock(&adev->grbm_idx_mutex);
		if (!pd_hang_wave_line(gfx, w, fields, line, sizeof(line)))
			continue;
		pc = (u64)w[W_PC_HI] << 32 | w[W_PC_LO];
		if (found++ < PD_HANG_WAVES)
			printf("amdgpu hang: wave se%u sa%u simd%u.%u pc 0x%llx %s\n", se, sa, simd, wave,
			    (unsigned long long)pc, line);
		for (i = 0; i < n && pcs[i] != pc; i++)
			;
		if (i == n && n < PD_HANG_PCS)
			pcs[n++] = pc;
	}
	printf("amdgpu hang: %u waves on the gpu\n", found);
	return n;
}

// amdgpu_coredump calls this before the stuck job is killed or the gpu is reset
void
pd_amdgpu_hangdump(struct amdgpu_device *adev, struct amdgpu_job *job)
{
	struct amdgpu_task_info *ti;
	struct amdgpu_bo *root;
	struct amdgpu_vm *vm;
	u32 ib[2][4] = { { 0 } };
	u64 pcs[PD_HANG_PCS];
	int gfx, n;

	if (job == NULL || atomic_inc_return(&pd_hang_printed) > pd_drm_tunable_long("pdamdgpu_hangdump", 2))
		return;
	ti = amdgpu_vm_get_task_info_pasid(adev, job->pasid);
	printf("amdgpu hang: ring %s, %s (%d), vmid %u, %u ibs, first at 0x%llx with %u dwords\n",
	    job->base.sched != NULL ? job->base.sched->name : "?", ti != NULL ? ti->process_name : "?",
	    ti != NULL ? (int)ti->tgid : -1, job->vmid, job->num_ibs,
	    job->num_ibs > 0 ? (unsigned long long)job->ibs[0].gpu_addr : 0, job->num_ibs > 0 ? job->ibs[0].length_dw : 0);
	if (ti != NULL)
		amdgpu_vm_put_task_info(ti);
	// the wave registers read here are those of gfx10 to gfx12
	gfx = IP_VERSION_MAJ(amdgpu_ip_version(adev, GC_HWIP, 0));
	if (gfx < 10 || gfx > 12)
		return;

	for (int i = 0; i < adev->num_ip_blocks; i++) {
		struct amdgpu_ip_block *block = &adev->ip_blocks[i];
		struct drm_printer p = { .printfn = pd_hang_printfn };
		uint32_t *queues = adev->gfx.ip_dump_compute_queues;

		if (block->version->type != AMD_IP_BLOCK_TYPE_GFX || block->version->funcs->print_ip_state == NULL)
			continue;
		// without the queues, they are several hundred lines
		adev->gfx.ip_dump_compute_queues = NULL;
		block->version->funcs->print_ip_state(block, &p);
		adev->gfx.ip_dump_compute_queues = queues;
	}

	amdgpu_gfx_off_ctrl(adev, false);
	// gc 11 and 12 have these at gc 10's offsets, but gc 11's header names no CP_IB1_OFFSET
	ib[0][0] = RREG32_SOC15(GC, 0, mmCP_IB1_BASE_LO), ib[0][1] = RREG32_SOC15(GC, 0, mmCP_IB1_BASE_HI);
	ib[0][2] = gfx == 11 ? 0 : RREG32_SOC15(GC, 0, mmCP_IB1_OFFSET), ib[0][3] = RREG32_SOC15(GC, 0, mmCP_IB1_BUFSZ);
	ib[1][0] = RREG32_SOC15(GC, 0, mmCP_IB2_BASE_LO), ib[1][1] = RREG32_SOC15(GC, 0, mmCP_IB2_BASE_HI);
	ib[1][2] = RREG32_SOC15(GC, 0, mmCP_IB2_OFFSET), ib[1][3] = RREG32_SOC15(GC, 0, mmCP_IB2_BUFSZ);
	n = pd_hang_waves(adev, gfx, pcs);
	amdgpu_gfx_off_ctrl(adev, true);

	vm = pd_hang_vm(adev, job->pasid, &root);
	if (vm == NULL) {
		printf("amdgpu hang: the process's memory is busy or gone, no code\n");
		return;
	}
	for (int i = 0; i < 2; i++) {
		u64 base = ((u64)(ib[i][1] & 0xffff) << 32 | ib[i][0]) & ~3ull;
		u32 at = ib[i][2] & 0xfffff;

		printf("amdgpu hang: ib%d base 0x%llx offset 0x%x left 0x%x\n", i + 1, (unsigned long long)base, ib[i][2],
		    ib[i][3]);
		// what was fetched last ends the lines
		if (base != 0)
			pd_hang_words(adev, vm, i == 0 ? "ib1" : "ib2",
			    base + 4ull * (at > PD_HANG_DWORDS - 16 ? at - (PD_HANG_DWORDS - 16) : 0));
	}
	for (int i = 0; i < n; i++)
		pd_hang_words(adev, vm, "code", (pcs[i] & ~3ull) - 4 * (PD_HANG_DWORDS - 32));
	dma_resv_unlock(root->tbo.base.resv);
	amdgpu_bo_unref(&root);
	printf("amdgpu hang: end\n");
}
