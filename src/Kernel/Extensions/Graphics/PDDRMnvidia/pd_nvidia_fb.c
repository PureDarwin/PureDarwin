// pd_nvidia_fb.c - nvidia-drm's device probe here, and the display client's scanout buffers in nvkms video memory
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include <linux/dma-buf.h>
#include <linux/err.h>
#include <linux/iosys-map.h>
#include <linux/scatterlist.h>
#include <linux/slab.h>
#include <drm/drm_client.h>
#include <drm/drm_drv.h>
#include <drm/drm_fourcc.h>
#include <drm/drm_framebuffer.h>
#include <drm/drm_gem.h>
#include <drm/drm_print.h>

#include "nvidia-drm-priv.h"
#include "nvidia-drm-drv.h"
#include "nvidia-drm-gem.h"
#include "nvidia-drm-gem-nvkms-memory.h"
#include "nvidia-drm-os-interface.h"
#include "../PDNVLoader/pdnv_pci.h"

// the pre-include sends nvidia-drm's call here, this file reaches the real one
#undef drm_dev_register
int drm_dev_register(struct drm_device *dev, unsigned long flags);

struct drm_client_buffer *pd_drm_fb_alloc_pinned(struct drm_client_dev *client,
    u32 width, u32 height, u64 *phys);
void pd_drm_fb_free_pinned(struct drm_client_buffer *buf);
void pd_amdgpu_fb_register(struct drm_device *dev);
int pd_nvdrm_dev_register(struct drm_device *dev, unsigned long flags);

struct pd_nvdrm_dmabuf_handle {
	struct dma_buf *db;
	struct dma_buf_attachment *attach;
	struct sg_table *sgt;
	enum dma_data_direction dir;
};

static int
pd_nvdrm_dmabuf_import_common(void *os_device, struct dma_buf *db, int readonly,
    uint64_t *size_out, void **sgt_out, void **handle_out)
{
	struct device *dev = os_device;
	enum dma_data_direction dir = readonly ? DMA_TO_DEVICE : DMA_BIDIRECTIONAL;
	struct pd_nvdrm_dmabuf_handle *h;
	struct dma_buf_attachment *attach;
	struct sg_table *sgt;

	attach = dma_buf_attach(db, dev);
	if (IS_ERR(attach)) {
		dma_buf_put(db);
		return PTR_ERR(attach);
	}
	sgt = dma_buf_map_attachment_unlocked(attach, dir);
	if (IS_ERR(sgt)) {
		int err = PTR_ERR(sgt);

		pr_err("nvidia-drm: dmabuf attach map failed (%d, size=%zu)\n", err, db->size);
		dma_buf_detach(db, attach);
		dma_buf_put(db);
		return err;
	}
	h = kzalloc(sizeof(*h), GFP_KERNEL);
	if (h == NULL) {
		dma_buf_unmap_attachment_unlocked(attach, sgt, dir);
		dma_buf_detach(db, attach);
		dma_buf_put(db);
		return -ENOMEM;
	}
	h->db = db;
	h->attach = attach;
	h->sgt = sgt;
	h->dir = dir;
	*size_out = (uint64_t)db->size;
	*sgt_out = sgt;
	*handle_out = h;
	return 0;
}

static int
pd_nvdrm_dmabuf_import_fd(void *os_device, int fd, int readonly,
    uint64_t *size_out, void **sgt_out, void **handle_out)
{
	struct dma_buf *db = dma_buf_get(fd);

	if (IS_ERR(db))
		return PTR_ERR(db);
	return pd_nvdrm_dmabuf_import_common(os_device, db, readonly, size_out, sgt_out, handle_out);
}

static int
pd_nvdrm_dmabuf_import_buf(void *os_device, void *dmabuf_ptr, int readonly,
    uint64_t *size_out, void **sgt_out, void **handle_out)
{
	struct dma_buf *db = dmabuf_ptr;

	if (db == NULL)
		return -EINVAL;
	get_dma_buf(db);
	return pd_nvdrm_dmabuf_import_common(os_device, db, readonly, size_out, sgt_out, handle_out);
}

static void
pd_nvdrm_dmabuf_release_buf(void *handle)
{
	struct pd_nvdrm_dmabuf_handle *h = handle;

	if (h == NULL)
		return;
	dma_buf_unmap_attachment_unlocked(h->attach, h->sgt, h->dir);
	dma_buf_detach(h->db, h->attach);
	dma_buf_put(h->db);
	kfree(h);
}

static int
pd_nvdrm_dmabuf_fill_pages(void *sgt_ptr, uint64_t *pte_array, uint64_t page_count, int *has_pages)
{
	struct sg_table *sgt = sgt_ptr;
	struct scatterlist *sg;
	uint64_t idx = 0;
	int i;

	if (sgt->sgl == NULL)
		return -EINVAL;
	*has_pages = sg_page(sgt->sgl) != NULL;
	if (*has_pages) {
		for_each_sgtable_sg(sgt, sg, i) {
			uint64_t addr;

			if (sg_page(sg) == NULL || sg->offset != 0)
				return -EOPNOTSUPP;
			addr = sg_phys(sg);
			for (uint64_t off = 0; off < sg->length && idx < page_count; off += PAGE_SIZE)
				pte_array[idx++] = addr + off;
		}
		return idx == page_count ? 0 : -EINVAL;
	}
	for_each_sgtable_dma_sg(sgt, sg, i) {
		dma_addr_t addr = sg_dma_address(sg);
		unsigned int len = sg_dma_len(sg);

		for (uint64_t off = 0; off < len && idx < page_count; off += PAGE_SIZE)
			pte_array[idx++] = (uint64_t)(addr + off);
		if (idx == page_count)
			break;
	}
	return idx == page_count ? 0 : -EINVAL;
}

static int
pd_nvdrm_dmabuf_import_sgt(void *os_device, void *sgt, void *gem)
{
	(void)os_device;
	(void)sgt;
	drm_gem_object_get((struct drm_gem_object *)gem);
	return 0;
}

static void
pd_nvdrm_dmabuf_release_sgt(void *sgt, void *gem)
{
	(void)sgt;
	drm_gem_object_put((struct drm_gem_object *)gem);
}

static const struct pdnv_dmabuf_ops pd_nvdrm_dmabuf_ops = {
	.import_fd = pd_nvdrm_dmabuf_import_fd,
	.import_buf = pd_nvdrm_dmabuf_import_buf,
	.release_buf = pd_nvdrm_dmabuf_release_buf,
	.fill_pages = pd_nvdrm_dmabuf_fill_pages,
	.import_sgt = pd_nvdrm_dmabuf_import_sgt,
	.release_sgt = pd_nvdrm_dmabuf_release_sgt,
	.export_pages = pd_lkpi_import_pages,
	.get_exported_pages = pd_lkpi_get_imported_pages,
	.release_exported_pages = pd_lkpi_free_imported_pages,
};

// the GPUs given to nvidia-drm, each once and only after PDDRMnvidia set its linux device
static NvU32 pd_gpu_ready[NV_MAX_GPUS], pd_gpu_done[NV_MAX_GPUS];
static unsigned pd_nready, pd_ndone;

static bool
pd_gpu_in(const NvU32 *list, unsigned n, NvU32 id)
{
	for (unsigned i = 0; i < n; i++)
		if (list[i] == id)
			return true;
	return false;
}

static void
pd_register_ready(const struct NvKmsKapiGpuInfo *gpu_info)
{
	NvU32 id = gpu_info->gpuInfo.gpu_id;

	if (!pd_gpu_in(pd_gpu_ready, pd_nready, id) || pd_gpu_in(pd_gpu_done, pd_ndone, id))
		return;
	pd_gpu_done[pd_ndone++] = id;
	nv_drm_register_drm_device(gpu_info);
}

// at nv_drm_init: the GPUs ready so far, the rest come through pd_nvdrm_register_gpu
int
nv_drm_probe_devices(void)
{
	pdnv_register_dmabuf_ops(&pd_nvdrm_dmabuf_ops);
	nv_drm_update_drm_driver_features();
	nvKms->enumerateGpus(pd_register_ready);
	return 0;
}

int
pd_nvdrm_register_gpu(NvU32 gpu_id)
{
	if (!pd_gpu_in(pd_gpu_ready, pd_nready, gpu_id) && pd_nready < NV_MAX_GPUS)
		pd_gpu_ready[pd_nready++] = gpu_id;
	nvKms->enumerateGpus(pd_register_ready);
	return pd_gpu_in(pd_gpu_done, pd_ndone, gpu_id) ? 0 : -ENODEV;
}

// registered, then given to the display client behind PDDRMFramebuffer when it has heads
int
pd_nvdrm_dev_register(struct drm_device *dev, unsigned long flags)
{
	struct nv_drm_device *nv_dev = to_nv_device(dev);
	int ret = drm_dev_register(dev, flags);

	if (ret != 0 || !drm_core_check_feature(dev, DRIVER_MODESET) || dev->mode_config.num_crtc == 0)
		return ret;
	// the display client is no drm master, so it takes modeset ownership as linux's fbdev console does
	if (!nv_dev->hasFramebufferConsole) {
		if (!nvKms->grabOwnership(nv_dev->pDevice)) {
			NV_DRM_DEV_LOG_ERR(nv_dev, "pdfb: no modeset ownership, no display client");
			return ret;
		}
		nv_dev->hasFramebufferConsole = NV_TRUE;
	}
	nvKms->framebufferConsoleDisabled(nv_dev->pDevice);
	pd_amdgpu_fb_register(dev);
	return ret;
}

// pdfb_pattern=1 writes the same colors with X=0 on the left and X=255 on the right.
// From top to bottom: color swatches, then gray, red, green and blue ramps.
static void
pd_nvdrm_scanout_pattern(struct drm_framebuffer *fb, struct iosys_map *map)
{
	static const u32 swatches[] = {
		0x000000, 0x808080, 0xf2f2f7, 0xffffff, 0xff0000, 0x00ff00, 0x0000ff,
	};
	const u32 width = fb->width, height = fb->height, pitch = fb->pitches[0];
	const u32 bands = 5, count = ARRAY_SIZE(swatches);
	u32 *row;
	unsigned mismatches = 0;

	if (width < 2 * count || height < bands)
		return;
	row = kmalloc_array(width, sizeof(*row), GFP_KERNEL);
	if (row == NULL) {
		drm_warn(fb->dev, "pdfb: cannot allocate color pattern row\n");
		return;
	}

	for (u32 band = 0; band < bands; band++) {
		for (u32 x = 0; x < width; x++) {
			u32 half = 2 * x / width;
			u32 position = 2 * x % width;
			u32 level = position * 256 / width;
			u32 rgb;

			if (band == 0)
				rgb = swatches[position * count / width];
			else if (band == 1)
				rgb = level * 0x010101;
			else
				rgb = level << (8 * (bands - band - 1));
			row[x] = (half ? 0xff000000 : 0) | rgb;
		}
		for (u32 y = band * height / bands; y < (band + 1) * height / bands; y++)
			iosys_map_memcpy_to(map, (size_t)y * pitch, row, width * sizeof(*row));
	}
	kfree(row);

	nv_drm_write_combine_flush();
	for (u32 i = 0; i < 2 * count; i++) {
		// Sample the center of each swatch in the first row through the CPU aperture.
		u32 left = DIV_ROUND_UP(width * i, 2 * count);
		u32 right = DIV_ROUND_UP(width * (i + 1), 2 * count);
		u32 x = (left + right - 1) / 2;
		u32 expected = (i >= count ? 0xff000000 : 0) | swatches[i % count];
		u32 actual = iosys_map_rd(map, x * sizeof(u32), u32);

		if (actual != expected) {
			mismatches++;
			drm_warn(fb->dev, "pdfb: pattern x=%u expected %08x read %08x\n", x, expected, actual);
		}
	}
	drm_info(fb->dev, "pdfb: NVIDIA XRGB8888 pattern %ux%u pitch %u, %u BAR1 readback mismatches\n",
	    width, height, pitch, mismatches);
}

// a dumb buffer is linear nvkms video memory that never moves, its vmap maps it through BAR 1
struct drm_client_buffer *
pd_drm_fb_alloc_pinned(struct drm_client_dev *client, u32 width, u32 height, u64 *phys)
{
	struct drm_client_buffer *buf;
	struct nv_drm_gem_nvkms_memory *mem;
	struct iosys_map map;

	buf = drm_client_framebuffer_create(client, width, height, DRM_FORMAT_XRGB8888);
	if (IS_ERR(buf))
		return buf;
	if (drm_client_buffer_vmap(buf, &map) != 0) {
		drm_err(client->dev, "pdfb: the buffer does not map\n");
		drm_client_framebuffer_delete(buf);
		return ERR_PTR(-ENOMEM);
	}
	mem = to_nv_nvkms_memory(to_nv_gem_object(buf->gem));
	if (!mem->physically_mapped || mem->pPhysicalAddress == NULL) {
		drm_err(client->dev, "pdfb: the buffer is not in video memory\n");
		drm_client_buffer_vunmap(buf);
		drm_client_framebuffer_delete(buf);
		return ERR_PTR(-EINVAL);
	}
	*phys = (u64)(uintptr_t)mem->pPhysicalAddress;
	iosys_map_memset(&map, 0, 0, (size_t)buf->fb->pitches[0] * height);
	if (pd_drm_tunable_long("pdfb.pattern", 0) != 0)
		pd_nvdrm_scanout_pattern(buf->fb, &map);
	drm_info(client->dev, "pdfb: %ux%u buffer at cpu 0x%llx\n", width, height, (unsigned long long)*phys);
	return buf;
}

void
pd_drm_fb_free_pinned(struct drm_client_buffer *buf)
{
	drm_client_framebuffer_delete(buf);
}

void
pd_drm_fb_flush_cursor(void)
{
	// Publish the padded ARGB8888 image through BAR1 before NVKMS scans it out.
	nv_drm_write_combine_flush();
}
