// PDDRMvirtio.cpp - the iokit side of the virtio-gpu drm driver: sits on IOVirtIOGPU and bridges to it
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include <IOKit/IOLib.h>
#include <IOKit/IOService.h>
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/pci/IOPCIDevice.h>

#include "IOVirtIOGPU.h"

#include "pd_fbsd_os.h"
#include "pd_fbsd_attach.h"
#include "pd_dri_cdev.h"
#include "pd_fbsd_driver.h"
#include "pd_fbsd_xnu.h"
#include "pd_vgpu_bridge.h"

// IOVirtIOGPU owns the device and its queues, the linux driver only adds the drm node over it
class PDFBSD_CLASS : public IOService
{
	OSDeclareDefaultStructors(PDFBSD_CLASS);

public:
	bool start(IOService *provider) override;

private:
	void *fDevice;
};

OSDefineMetaClassAndStructors(PDFBSD_CLASS, IOService);

static IOVirtIOGPU *sGPU;

bool
PDFBSD_CLASS::start(IOService *provider)
{
	IOVirtIOGPU *gpu = OSDynamicCast(IOVirtIOGPU, provider);
	IOPCIDevice *pci = gpu != NULL ? OSDynamicCast(IOPCIDevice, gpu->getProvider()) : NULL;

	if (pci == NULL || !IOService::start(provider))
		return false;
	gpu->retain();
	sGPU = gpu;
	pdos_xnu_init();
	pd_fbsd_driver_enter(pd_fbsd_driver_record());
	fDevice = pd_fbsd_attach_pci_device(pci);
	pd_fbsd_driver_leave();
	if (fDevice == NULL) {
		IOLog("PDDRMvirtio: no drm device on the virtio gpu\n");
		pd_dri_remove_pci_nodes(pci->getBusNumber(), pci->getDeviceNumber(), pci->getFunctionNumber());
		sGPU = NULL;
		gpu->release();
		return false;
	}
	registerService();
	return true;
}

#define GPU(d)	((IOVirtIOGPU *)(d))

void *
pd_vgpu_device(void)
{
	return sGPU;
}

void
pd_vgpu_get_info(void *dev, struct pd_vgpu_info *info)
{
	info->features = GPU(dev)->features();
	info->capset_mask = GPU(dev)->capsetMask();
	info->virgl = GPU(dev)->virglAvailable();
	info->venus = GPU(dev)->venusAvailable();
	info->hostmem_size = GPU(dev)->hostmemSize();
}

int
pd_vgpu_get_caps(void *dev, uint32_t id, uint32_t version, void *out, uint32_t *size)
{
	return GPU(dev)->getCapset(id, version, out, size) ? 0 : -1;
}

uint32_t
pd_vgpu_ctx_create(void *dev, uint32_t capset, const char *name)
{
	uint32_t ctx = GPU(dev)->allocContextId();
	bool ok = capset != 0 ? GPU(dev)->gpu3DCreateContextInit(ctx, name, capset & 0xff) :
	    GPU(dev)->gpu3DCreateContext(ctx, name);

	return ok ? ctx : 0;
}

void
pd_vgpu_ctx_destroy(void *dev, uint32_t ctx)
{
	GPU(dev)->gpu3DDestroyContext(ctx);
}

int
pd_vgpu_ctx_attach(void *dev, uint32_t ctx, uint32_t res)
{
	return GPU(dev)->gpu3DCtxAttachResource(ctx, res) ? 0 : -1;
}

int
pd_vgpu_ctx_detach(void *dev, uint32_t ctx, uint32_t res)
{
	return GPU(dev)->gpu3DCtxDetachResource(ctx, res) ? 0 : -1;
}

uint32_t
pd_vgpu_res_id(void *dev)
{
	return GPU(dev)->allocResourceId();
}

uint64_t
pd_vgpu_fence_id(void *dev)
{
	return GPU(dev)->allocFenceId();
}

int
pd_vgpu_res_create_3d(void *dev, uint32_t res, const uint32_t fields[10])
{
	return GPU(dev)->gpu3DCreateResourceEx(res, fields) ? 0 : -1;
}

void *
pd_vgpu_mem_alloc(size_t size, void **mem)
{
	IOBufferMemoryDescriptor *md = IOVirtIOGPU::allocBacking(size);

	*mem = md;
	return md != NULL ? md->getBytesNoCopy() : NULL;
}

void
pd_vgpu_mem_free(void *mem)
{
	if (mem != NULL)
		((IOBufferMemoryDescriptor *)mem)->release();
}

uint64_t
pd_vgpu_mem_page(void *mem, uint64_t offset)
{
	return ((IOBufferMemoryDescriptor *)mem)->getPhysicalSegment(offset, NULL, kIOMemoryMapperNone) &
	    ~(uint64_t)PAGE_MASK;
}

int
pd_vgpu_res_attach_backing(void *dev, uint32_t res, void *mem, uint64_t size)
{
	return GPU(dev)->gpuAttachBacking(res, (IOBufferMemoryDescriptor *)mem, 0, size) ? 0 : -1;
}

int
pd_vgpu_res_unref(void *dev, uint32_t res)
{
	return GPU(dev)->gpuResourceUnref(res) ? 0 : -1;
}

int
pd_vgpu_blob_create(void *dev, uint32_t ctx, uint32_t res, uint32_t mem, uint32_t flags,
    uint64_t blob_id, uint64_t size)
{
	IOVirtIOGPU *g = GPU(dev);

	if (!g->gpuCreateBlob(ctx, res, mem, flags, blob_id, size))
		return -1;
	if (!g->gpu3DCtxAttachResource(ctx, res)) {
		g->gpuResourceUnref(res);
		return -1;
	}
	if (!g->blobAdd(res, mem, flags, size)) {
		g->gpu3DCtxDetachResource(ctx, res);
		g->gpuResourceUnref(res);
		return -1;
	}
	return 0;
}

void
pd_vgpu_blob_release(void *dev, uint32_t res)
{
	GPU(dev)->blobRelease(res);
}

int
pd_vgpu_blob_map(void *dev, uint32_t res, uint64_t *phys, uint32_t *cache)
{
	uint32_t info = 0;
	IOMemoryDescriptor *w;
	IOByteCount len = 0;

	if (!GPU(dev)->blobMap(res, &info))
		return -1;
	w = GPU(dev)->blobWindow(res, &info);
	if (w == NULL)
		return -1;
	*phys = w->getPhysicalSegment(0, &len, kIOMemoryMapperNone);
	*cache = info;
	w->release();
	return *phys != 0 ? 0 : -1;
}

int
pd_vgpu_submit(void *dev, uint32_t ctx, int use_ring, uint32_t ring, const void *cmd,
    uint32_t len, uint64_t fence)
{
	IOBufferMemoryDescriptor *bounce = NULL;
	bool ok;

	if (len != 0) {
		bounce = IOBufferMemoryDescriptor::inTaskWithOptions(kernel_task,
		    kIODirectionInOut | kIOMemoryPhysicallyContiguous, len, PAGE_SIZE);
		// no large contiguous run left, the queue takes the pieces instead
		if (bounce == NULL)
			bounce = IOBufferMemoryDescriptor::inTaskWithOptions(kernel_task,
			    kIODirectionInOut, len, PAGE_SIZE);
		if (bounce == NULL)
			return -1;
		memcpy(bounce->getBytesNoCopy(), cmd, len);
	}
	ok = GPU(dev)->gpuSubmitRing(ctx, use_ring != 0, ring, bounce, len, fence);
	if (bounce != NULL)
		bounce->release();
	return ok ? 0 : -1;
}

int
pd_vgpu_transfer(void *dev, int to_host, uint32_t ctx, uint32_t res, const uint32_t box[6],
    uint32_t level, uint32_t stride, uint32_t layer_stride, uint64_t offset, uint64_t fence)
{
	return GPU(dev)->gpu3DTransfer(to_host != 0, ctx, res, box[0], box[1], box[2], box[3], box[4],
	    box[5], level, stride, offset, fence, layer_stride) ? 0 : -1;
}

int
pd_vgpu_fence_done(void *dev, uint64_t fence)
{
	return GPU(dev)->fenceRetired(fence);
}

uint64_t
pd_vgpu_wait_progress(void *dev, uint64_t seen, uint64_t timeout_us)
{
	return GPU(dev)->waitProgress(seen, timeout_us);
}

int
pd_vgpu_res_create_2d(void *dev, uint32_t res, uint32_t width, uint32_t height)
{
	return GPU(dev)->gpuCreateResource2D(res, width, height) ? 0 : -1;
}

int
pd_vgpu_scanout_size(void *dev, uint32_t scanout, uint32_t *width, uint32_t *height)
{
	return GPU(dev)->scanoutSize(scanout, width, height) ? 0 : -1;
}

int
pd_vgpu_present_begin(void *dev, uint32_t scanout)
{
	return GPU(dev)->presenterBegin(scanout) ? 0 : -1;
}

int
pd_vgpu_present_show(void *dev, uint32_t scanout, uint32_t res, uint32_t width, uint32_t height)
{
	return GPU(dev)->presenterShow(scanout, res, width, height) ? 0 : -1;
}

void
pd_vgpu_present_end(void *dev, uint32_t scanout)
{
	GPU(dev)->presenterEnd(scanout);
}

int
pd_vgpu_flush(void *dev, uint32_t res, uint32_t x, uint32_t y, uint32_t width, uint32_t height)
{
	return GPU(dev)->gpuFlushSurface(res, x, y, width, height) ? 0 : -1;
}

int
pd_vgpu_cursor_set(void *dev, const void *argb, uint32_t width, uint32_t height)
{
	return GPU(dev)->cursorAvailable() && GPU(dev)->gpuSetCursorImage(argb, width, height, 0, 0) ? 0 : -1;
}

void
pd_vgpu_cursor_move(void *dev, uint32_t x, uint32_t y)
{
	if (GPU(dev)->cursorAvailable())
		GPU(dev)->gpuMoveCursor(x, y);
}
