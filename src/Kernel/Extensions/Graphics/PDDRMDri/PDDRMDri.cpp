// SPDX-License-Identifier: MIT
// /dev/dri for every drm kext, with system-wide minors

#include <mach/mach_types.h>
#include <sys/conf.h>
#include <sys/errno.h>
#include <sys/fcntl.h>
#include <sys/ioccom.h>
#include <sys/proc.h>
#include <sys/select.h>
#include <sys/sysctl.h>
#include <sys/uio.h>
#include <sys/vnode.h>
#include <miscfs/devfs/devfs.h>
#include <kern/locks.h>
#include <kern/clock.h>
#include <kern/thread_call.h>
#include <libkern/OSMalloc.h>
#include <IOKit/IOLib.h>
#include <IOKit/graphics/IOAccelerator.h>

#include "pd_dri_cdev.h"

extern "C" int pd_cdev_mmap_register(int major,
	int (*fn)(dev_t dev, off_t offset, vm_size_t size, int prot, uint64_t *pages,
		unsigned int *wimg, void (**release)(void *), void **release_arg));

// a clone minor is (open slot << 8) | drm minor, slot 0 marks the node itself
#define PD_DRI_SLOTS		1024
#define PD_DRI_SLOT(dev)	((minor(dev) >> 8) & 0xffff)
#define PD_DRI_DRM_MINOR(dev)	(minor(dev) & 0xff)

// a drm kext and the offset its minors get
#define PD_DRI_PROVIDERS	4

static int sMajor = -1;
static void *sSlots[PD_DRI_SLOTS];
static bool sSlotUsed[PD_DRI_SLOTS];
static lck_grp_t *sLockGroup;
// sLock is taken inside devfs's own lock by dri_clone, so nothing may call devfs with it held. sNodeLock covers the
// names, handles and pci devices of the nodes, and is taken before both
static lck_mtx_t *sLock;
static lck_mtx_t *sNodeLock;
static const struct pd_dri_ops *sProviders[PD_DRI_PROVIDERS];
// sys/conf.h keeps these to the kernel itself
#ifndef CDEVSW_SELECT_KQUEUE
#define CDEVSW_SELECT_KQUEUE	0x01
extern "C" int cdevsw_setkqueueok(int, const struct cdevsw *, int);
#endif
// the select and kqueue waiters of each open
static struct selinfo sSel[PD_DRI_SLOTS];
// for each system-wide minor, the kext that owns it and its own number for it
static struct {
	const struct pd_dri_ops *ops;
	int minor;
} sOwner[256];

// the kext behind each open, kept apart from sOwner, whose entry can go and be given to another card
static const struct pd_dri_ops *sSlotOps[PD_DRI_SLOTS];

static const struct pd_dri_ops *
slot_ops(dev_t dev)
{
	return sSlotOps[PD_DRI_SLOT(dev)];
}

static void *
slot_cookie(dev_t dev)
{
	int slot = PD_DRI_SLOT(dev);
	return slot > 0 && slot < PD_DRI_SLOTS ? sSlots[slot] : NULL;
}

static int
dri_clone(dev_t dev, int action)
{
	int slot;

	if (action == DEVFS_CLONE_ALLOC) {
		lck_mtx_lock(sLock);
		for (slot = 1; slot < PD_DRI_SLOTS; slot++) {
			if (!sSlotUsed[slot]) {
				sSlotUsed[slot] = true;
				break;
			}
		}
		lck_mtx_unlock(sLock);
		if (slot == PD_DRI_SLOTS)
			return -1;
		return (slot << 8) | PD_DRI_DRM_MINOR(dev);
	}
	slot = PD_DRI_SLOT(dev);
	if (slot > 0 && slot < PD_DRI_SLOTS) {
		lck_mtx_lock(sLock);
		sSlotUsed[slot] = false;
		sSlots[slot] = NULL;
		lck_mtx_unlock(sLock);
	}
	return 0;
}

static int
dri_open(dev_t dev, int flags, int devtype, proc_t p)
{
	void *cookie = NULL;
	const struct pd_dri_ops *ops;
	int slot = PD_DRI_SLOT(dev);
	int error, drm_minor;

	if (slot <= 0 || slot >= PD_DRI_SLOTS)
		return ENXIO;
	lck_mtx_lock(sLock);
	ops = sOwner[PD_DRI_DRM_MINOR(dev)].ops;
	drm_minor = sOwner[PD_DRI_DRM_MINOR(dev)].minor;
	lck_mtx_unlock(sLock);
	if (ops == NULL)
		return ENXIO;
	// drm looks the minor up itself, a card that goes away here gives ENODEV
	error = ops->open(drm_minor, flags, &cookie);
	if (error != 0)
		return error;
	sSlotOps[slot] = ops;
	sSlots[slot] = cookie;
	return 0;
}

static int
dri_close(dev_t dev, int flags, int devtype, proc_t p)
{
	void *cookie = slot_cookie(dev);

	if (cookie != NULL) {
		slot_ops(dev)->close(cookie);
		sSlots[PD_DRI_SLOT(dev)] = NULL;
		selthreadclear(&sSel[PD_DRI_SLOT(dev)]);
	}
	return 0;
}

static int
dri_read(dev_t dev, struct uio *uio, int ioflag)
{
	void *cookie = slot_cookie(dev);
	char buffer[512];
	int error;

	if (cookie == NULL)
		return ENXIO;
	while (uio_resid(uio) > 0) {
		size_t want = uio_resid(uio) < (user_ssize_t)sizeof(buffer) ?
			(size_t)uio_resid(uio) : sizeof(buffer);
		ssize_t got = slot_ops(dev)->read(cookie, buffer, want, (ioflag & IO_NDELAY) != 0);
		if (got < 0)
			return (int)-got;
		if (got == 0)
			break;
		error = uiomove(buffer, (int)got, uio);
		if (error != 0 || (size_t)got < want)
			return error;
	}
	return 0;
}

static int
dri_ioctl(dev_t dev, u_long cmd, caddr_t data, int fflag, proc_t p)
{
	void *cookie = slot_cookie(dev);

	if (cookie == NULL)
		return ENXIO;
	return slot_ops(dev)->ioctl(cookie, (unsigned int)cmd, data, IOCPARM_LEN(cmd));
}

static int
dri_select(dev_t dev, int which, void *wql, proc_t p)
{
	void *cookie = slot_cookie(dev);

	if (cookie == NULL)
		return 0;
	// recorded first, so an event between the check and the sleep still wakes it
	selrecord(p, &sSel[PD_DRI_SLOT(dev)], wql);
	return slot_ops(dev)->poll(cookie, which, (void *)(uintptr_t)PD_DRI_SLOT(dev));
}

extern "C" void
pd_dri_wakeup(void *waker)
{
	uintptr_t slot = (uintptr_t)waker;

	if (slot > 0 && slot < PD_DRI_SLOTS)
		selwakeup(&sSel[slot]);
}

static int
dri_mmap_pages(dev_t dev, off_t offset, vm_size_t size, int prot, uint64_t *pages,
	unsigned int *wimg, void (**release)(void *), void **release_arg)
{
	void *cookie = slot_cookie(dev);

	if (cookie == NULL)
		return ENXIO;
	return slot_ops(dev)->mmap_pages(cookie, offset, size, prot, pages, wimg, release, release_arg);
}

static struct cdevsw sDriCdevsw = {
	.d_open = dri_open,
	.d_close = dri_close,
	.d_read = dri_read,
	.d_write = eno_rdwrt,
	.d_ioctl = dri_ioctl,
	.d_stop = eno_stop,
	.d_reset = eno_reset,
	.d_ttys = NULL,
	.d_select = dri_select,
	.d_mmap = eno_mmap,
	.d_strategy = eno_strat,
	.d_reserved_1 = eno_getc,
	.d_reserved_2 = eno_putc,
	.d_type = 0,
};

extern "C" int
pd_dri_register(const struct pd_dri_ops *ops)
{
	int k;

	if (sMajor < 0) {
		sLockGroup = lck_grp_alloc_init("pd dri", LCK_GRP_ATTR_NULL);
		sLock = lck_mtx_alloc_init(sLockGroup, LCK_ATTR_NULL);
		sNodeLock = lck_mtx_alloc_init(sLockGroup, LCK_ATTR_NULL);
		sMajor = cdevsw_add(-1, &sDriCdevsw);
		if (sMajor < 0)
			return ENXIO;
		// kqueue on a node goes through select, as wayland's event loop watches the drm fd
		cdevsw_setkqueueok(sMajor, &sDriCdevsw, CDEVSW_SELECT_KQUEUE);
		pd_cdev_mmap_register(sMajor, dri_mmap_pages);
		IOLog("pd_dri: character major %d\n", sMajor);
	}
	lck_mtx_lock(sLock);
	for (k = 0; k < PD_DRI_PROVIDERS && sProviders[k] != NULL && sProviders[k] != ops; k++)
		;
	if (k < PD_DRI_PROVIDERS)
		sProviders[k] = ops;
	lck_mtx_unlock(sLock);
	return k < PD_DRI_PROVIDERS ? 0 : ENOSPC;
}

static int
provider_index(const struct pd_dri_ops *ops)
{
	for (int k = 0; k < PD_DRI_PROVIDERS; k++) {
		if (sProviders[k] == ops)
			return k;
	}
	return -1;
}

// what libdrm reads to find the pci device behind a minor: kern.pd_dri.major and
// kern.pd_dri.devices, one "minor busid vendor device subvendor subdevice revision" line each
struct pd_dri_info {
	bool used;
	char busid[80];
	char compatible[64];	// platform devices only
	uint16_t vendor, device, subvendor, subdevice;
	uint8_t revision;
};
static struct pd_dri_info sInfo[256];

static int
dri_sysctl_devices(__unused struct sysctl_oid *oidp, __unused void *arg1,
	__unused int arg2, struct sysctl_req *req)
{
	char *text = (char *)IOMallocZero(256 * 64);
	size_t len = 0;
	int error;

	if (text == NULL)
		return ENOMEM;
	lck_mtx_lock(sNodeLock);
	for (int i = 0; i < 256; i++) {
		if (!sInfo[i].used)
			continue;
		// a platform line has two fields, so libdrm's pci parser passes it by
		if (strncmp(sInfo[i].busid, "platform:", 9) == 0)
			len += snprintf(text + len, 256 * 64 - len, "%d %s %s\n", i, sInfo[i].busid,
			    sInfo[i].compatible);
		else
			len += snprintf(text + len, 256 * 64 - len, "%d %s 0x%04x 0x%04x 0x%04x 0x%04x 0x%02x\n",
			    i, sInfo[i].busid, sInfo[i].vendor, sInfo[i].device, sInfo[i].subvendor,
			    sInfo[i].subdevice, sInfo[i].revision);
	}
	lck_mtx_unlock(sNodeLock);
	error = SYSCTL_OUT(req, text, len + 1);
	IOFree(text, 256 * 64);
	return error;
}

SYSCTL_DECL(_kern);
SYSCTL_NODE(_kern, OID_AUTO, pd_dri, CTLFLAG_RD | CTLFLAG_LOCKED, 0, "drm devices");
SYSCTL_INT(_kern_pd_dri, OID_AUTO, major, CTLFLAG_RD | CTLFLAG_LOCKED, &sMajor, 0, "dri character major");
SYSCTL_PROC(_kern_pd_dri, OID_AUTO, devices, CTLTYPE_STRING | CTLFLAG_RD | CTLFLAG_LOCKED,
    0, 0, dri_sysctl_devices, "A", "drm minors and their pci devices");

static volatile UInt32 sSysctls;

static void
dri_register_sysctls(void)
{
	// two cards may be here at once
	if (!OSCompareAndSwap(0, 1, &sSysctls))
		return;
	sysctl_register_oid(&sysctl__kern_pd_dri);
	sysctl_register_oid(&sysctl__kern_pd_dri_major);
	sysctl_register_oid(&sysctl__kern_pd_dri_devices);
}

// a node per drm minor: the kext's card0 or renderD128 gets the system-wide
// number, dri/card1 or dri/renderD129 for the second kext
static int dri_make_node(const struct pd_dri_ops *ops, int drm_minor, const char *name,
	const struct pd_dri_pci *pci, const struct pd_dri_platform *plat);

extern "C" int
pd_dri_make_node(const struct pd_dri_ops *ops, int drm_minor, const char *name,
	const struct pd_dri_pci *pci)
{
	return dri_make_node(ops, drm_minor, name, pci, NULL);
}

extern "C" int
pd_dri_make_platform_node(const struct pd_dri_ops *ops, int drm_minor, const char *name,
	const struct pd_dri_platform *plat)
{
	return dri_make_node(ops, drm_minor, name, NULL, plat);
}

// node names not yet in devfs, and the devfs handles of those that are, by system-wide minor
static char sNode[256][32];
static void *sHandle[256];

extern "C" int devfs_is_ready(void);
static int dri_publish(int global);
static void dri_schedule_publish(void);

static int
dri_make_node(const struct pd_dri_ops *ops, int drm_minor, const char *name,
	const struct pd_dri_pci *pci, const struct pd_dri_platform *plat)
{
	int k = provider_index(ops), global, error = 0;
	char node[32];

	if (sMajor < 0 || k < 0 || drm_minor < 0 || drm_minor >= 256)
		return ENXIO;
	global = drm_minor + k;
	if (global >= 256)
		return EEXIST;
	lck_mtx_lock(sLock);
	if (sOwner[global].ops != NULL) {
		lck_mtx_unlock(sLock);
		return EEXIST;
	}
	sOwner[global].ops = ops;
	sOwner[global].minor = drm_minor;
	lck_mtx_unlock(sLock);
	if (drm_minor >= 128)
		snprintf(node, sizeof(node), "renderD%d", global);
	else if (drm_minor < 64)
		snprintf(node, sizeof(node), "card%d", global);
	else
		strlcpy(node, name, sizeof(node));

	if (pci != NULL || plat != NULL)
		dri_register_sysctls();
	lck_mtx_lock(sNodeLock);
	if (pci != NULL) {
		struct pd_dri_info *info = &sInfo[global];

		snprintf(info->busid, sizeof(info->busid), "pci:%04x:%02x:%02x.%u", pci->domain,
		    pci->bus, pci->dev, pci->func);
		info->vendor = pci->vendor;
		info->device = pci->device;
		info->subvendor = pci->subvendor;
		info->subdevice = pci->subdevice;
		info->revision = pci->revision;
		info->used = true;
		IOLog("pd_dri: minor %d is %s, %04x:%04x\n", global, info->busid, info->vendor,
		    info->device);
	}
	if (plat != NULL) {
		struct pd_dri_info *info = &sInfo[global];

		snprintf(info->busid, sizeof(info->busid), "platform:%s", plat->fullname);
		strlcpy(info->compatible, plat->compatible[0] ? plat->compatible : "-",
		    sizeof(info->compatible));
		info->used = true;
		IOLog("pd_dri: minor %d is %s (%s)\n", global, info->busid, info->compatible);
	}
	strlcpy(sNode[global], node, sizeof(sNode[global]));
	// a drm kext that attaches before devfs is up gets its node once devfs is
	if (!devfs_is_ready())
		dri_schedule_publish();
	else
		error = dri_publish(global);
	lck_mtx_unlock(sNodeLock);
	return error;
}

static void gpu_remove(int global);

// a card that is gone, or never came up, takes its node along. drm frees the minor number after this returns, so no
// other card can have it yet, and the last close of an open node may be what calls here
extern "C" void
pd_dri_remove_node(const struct pd_dri_ops *ops, int drm_minor)
{
	int k = provider_index(ops), global = drm_minor + k;
	void *handle;
	bool mine;

	if (sMajor < 0 || k < 0 || drm_minor < 0 || global >= 256)
		return;
	lck_mtx_lock(sLock);
	mine = sOwner[global].ops == ops && sOwner[global].minor == drm_minor;
	lck_mtx_unlock(sLock);
	if (!mine)
		return;
	lck_mtx_lock(sNodeLock);
	handle = sHandle[global];
	sHandle[global] = NULL;
	sNode[global][0] = 0;
	bzero(&sInfo[global], sizeof(sInfo[global]));
	lck_mtx_unlock(sNodeLock);
	// without the lock, devfs tells the node's watchers
	if (handle != NULL)
		devfs_remove(handle);
	lck_mtx_lock(sLock);
	sOwner[global].ops = NULL;
	lck_mtx_unlock(sLock);
	IOLog("pd_dri: minor %d is gone\n", global);
	gpu_remove(global);
}

// the nodes of a pci device whose driver failed to start. linuxkpi keeps such a drm device, and its minor numbers, for
// good, so nothing else takes the nodes away
extern "C" void
pd_dri_remove_pci_nodes(unsigned int bus, unsigned int dev, unsigned int func)
{
	char busid[sizeof(sInfo[0].busid)];

	if (sMajor < 0)
		return;
	snprintf(busid, sizeof(busid), "pci:0000:%02x:%02x.%u", bus, dev, func);
	for (int i = 0; i < 256; i++) {
		const struct pd_dri_ops *ops;
		int drm_minor;
		bool match;

		lck_mtx_lock(sNodeLock);
		match = sInfo[i].used && strcmp(sInfo[i].busid, busid) == 0;
		lck_mtx_unlock(sNodeLock);
		if (!match)
			continue;
		lck_mtx_lock(sLock);
		ops = sOwner[i].ops;
		drm_minor = sOwner[i].minor;
		lck_mtx_unlock(sLock);
		if (ops != NULL)
			pd_dri_remove_node(ops, drm_minor);
	}
}

// with sNodeLock held
static int
dri_publish(int global)
{
	sHandle[global] = devfs_make_node_clone(makedev(sMajor, global & 0xff), DEVFS_CHAR, 0, 0, 0666,
	    dri_clone, "dri/%s", sNode[global]);
	if (sHandle[global] == NULL)
		return ENOMEM;
	IOLog("pd_dri: /dev/dri/%s\n", sNode[global]);
	sNode[global][0] = 0;
	return 0;
}

static void
dri_publish_pending(thread_call_param_t, thread_call_param_t)
{
	if (!devfs_is_ready()) {
		dri_schedule_publish();
		return;
	}
	lck_mtx_lock(sNodeLock);
	for (int i = 0; i < 256; i++)
		if (sNode[i][0] != 0)
			dri_publish(i);
	lck_mtx_unlock(sNodeLock);
}

static void
dri_schedule_publish(void)
{
	static thread_call_t call;
	uint64_t deadline;

	if (call == NULL)
		call = thread_call_allocate(dri_publish_pending, NULL);
	clock_interval_to_deadline(100, 1000 * 1000, &deadline);
	thread_call_enter_delayed(call, deadline);
}

// a drm gpu in the registry for system reports, with no user client of its own
class PDDRMAccelerator : public IOAccelerator
{
	OSDeclareDefaultStructors(PDDRMAccelerator);
};

OSDefineMetaClassAndStructors(PDDRMAccelerator, IOAccelerator);

#define PD_DRI_GPUS	8

// the slot keeps a reference to its nub, so a freed nub's address cannot match a new one
static struct {
	IOService *nub;
	PDDRMAccelerator *accel;
	bool published;
	// the system-wide minor of the render node, once the accelerator is registered, else -1
	int render;
} sGpu[PD_DRI_GPUS];

// the slot of a nub's accelerator, made on first use, -1 when the table is full
static int
gpu_slot(IOService *nub)
{
	int slot = -1;

	if (nub == NULL || sLock == NULL)
		return -1;
	lck_mtx_lock(sLock);
	for (int i = 0; i < PD_DRI_GPUS; i++) {
		if (sGpu[i].nub == nub) {
			lck_mtx_unlock(sLock);
			return i;
		}
		if (sGpu[i].nub == NULL && slot < 0)
			slot = i;
	}
	if (slot >= 0) {
		PDDRMAccelerator *accel = OSTypeAlloc(PDDRMAccelerator);

		if (accel != NULL && !accel->init()) {
			accel->release();
			accel = NULL;
		}
		if (accel != NULL) {
			nub->retain();
			sGpu[slot].nub = nub;
			sGpu[slot].accel = accel;
			sGpu[slot].published = false;
			sGpu[slot].render = -1;
		} else {
			slot = -1;
		}
	}
	lck_mtx_unlock(sLock);
	return slot;
}

static void
gpu_drop(int slot)
{
	lck_mtx_lock(sLock);
	sGpu[slot].accel->release();
	sGpu[slot].nub->release();
	sGpu[slot].accel = NULL;
	sGpu[slot].nub = NULL;
	sGpu[slot].published = false;
	sGpu[slot].render = -1;
	lck_mtx_unlock(sLock);
}

// the accelerator of a render node that is gone leaves the registry with it
static void
gpu_remove(int global)
{
	PDDRMAccelerator *accel = NULL;
	IOService *nub = NULL;

	if (sLock == NULL)
		return;
	lck_mtx_lock(sLock);
	for (int i = 0; i < PD_DRI_GPUS; i++) {
		if (sGpu[i].nub != NULL && sGpu[i].render == global) {
			accel = sGpu[i].accel;
			nub = sGpu[i].nub;
			sGpu[i].accel = NULL;
			sGpu[i].nub = NULL;
			sGpu[i].published = false;
			sGpu[i].render = -1;
			break;
		}
	}
	lck_mtx_unlock(sLock);
	if (accel == NULL)
		return;
	accel->terminate();
	accel->release();
	nub->release();
}

// from the pci vendor id or the first compatible's prefix, else from the drm driver's name
static const char *
gpu_vendor(const struct pd_dri_info *info, const char *driver)
{
	static const struct {
		const char *key;
		const char *name;
	} compat[] = {
		{ "qcom,", "Qualcomm" },
		{ "arm,", "ARM" },
		{ "nvidia,", "NVIDIA" },
		{ "brcm,", "Broadcom" },
	}, drivers[] = {
		{ "msm", "Qualcomm" },
		{ "panfrost", "ARM" },
		{ "lima", "ARM" },
		{ "nouveau", "NVIDIA" },
	};

	if (strncmp(info->busid, "pci:", 4) == 0) {
		switch (info->vendor) {
		case 0x1002: return "AMD";
		case 0x8086: return "Intel";
		case 0x10de: return "NVIDIA";
		case 0x1af4: return "Red Hat";
		case 0x5143: return "Qualcomm";
		}
	}
	for (size_t i = 0; i < sizeof(compat) / sizeof(compat[0]); i++) {
		if (strncmp(info->compatible, compat[i].key, strlen(compat[i].key)) == 0)
			return compat[i].name;
	}
	for (size_t i = 0; driver != NULL && i < sizeof(drivers) / sizeof(drivers[0]); i++) {
		if (strcmp(driver, drivers[i].key) == 0)
			return drivers[i].name;
	}
	return "";
}

extern "C" void
pd_dri_set_gpu_model(void *nub, const char *model)
{
	int slot = gpu_slot((IOService *)nub);

	if (slot >= 0 && model != NULL)
		sGpu[slot].accel->setProperty("model", model);
}

extern "C" int
pd_dri_publish_gpu(const struct pd_dri_ops *ops, int drm_minor, const struct pd_dri_gpu *gpu)
{
	IOService *nub = (IOService *)gpu->nub;
	int k = provider_index(ops), global = drm_minor + k, slot;
	const char *driver = gpu->driver != NULL ? gpu->driver : "";
	PDDRMAccelerator *accel;
	bool taken;
	char node[32];

	if (k < 0 || drm_minor < 128 || global >= 256)
		return ENXIO;
	slot = gpu_slot(nub);
	if (slot < 0)
		return ENOMEM;
	lck_mtx_lock(sLock);
	taken = sGpu[slot].published;
	sGpu[slot].published = true;
	lck_mtx_unlock(sLock);
	if (taken)
		return EEXIST;
	accel = sGpu[slot].accel;
	snprintf(node, sizeof(node), "/dev/dri/renderD%d", global);
	if (accel->getProperty("model") == NULL)
		accel->setProperty("model", "");
	accel->setProperty("vendor-name", gpu_vendor(&sInfo[global], driver));
	accel->setProperty("drm-driver", driver);
	accel->setProperty("drm-render-node", node);
	if (!accel->attach(nub)) {
		gpu_drop(slot);
		return ENXIO;
	}
	if (!accel->start(nub)) {
		accel->detach(nub);
		gpu_drop(slot);
		return ENXIO;
	}
	accel->registerService();
	lck_mtx_lock(sLock);
	sGpu[slot].render = global;
	lck_mtx_unlock(sLock);
	IOLog("pd_dri: %s accelerator at %s\n", driver, node);
	return 0;
}

// a library kext: the drm kexts call in, there is nothing to start
extern "C" kern_return_t pd_dri_start(kmod_info_t *ki, void *data);
extern "C" kern_return_t pd_dri_stop(kmod_info_t *ki, void *data);

extern "C" kern_return_t
pd_dri_start(kmod_info_t *ki, void *data)
{
	return KERN_SUCCESS;
}

extern "C" kern_return_t
pd_dri_stop(kmod_info_t *ki, void *data)
{
	return KERN_FAILURE;
}
