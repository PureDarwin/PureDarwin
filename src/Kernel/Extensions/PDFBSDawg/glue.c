/*
 * Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MIT
 */
// if_awg on a device-tree node: the bus, ofw, clock, reset, syscon and dma calls it makes,
// answered from the node the platform nub stands for

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/bus.h>
#include <sys/rman.h>
#include <sys/kernel.h>
#include <sys/malloc.h>
#include <machine/bus.h>
#include <net/if.h>
#include <stdarg.h>

#include "pd_awg_kpi.h"
#include "pd_fbsd_os.h"
#include "pd_fbsd_attach.h"

void pdos_dma_sync_phys(uint64_t phys, size_t len);
status_t _fbsd_init_hardware_platform(driver_t *drivers[]);

extern driver_t *DRIVER_MODULE_NAME(awg, simplebus);

HAIKU_FBSD_DRIVERS_GLUE(awg);
HAIKU_DRIVER_REQUIREMENTS(0);
HAIKU_FBSD_MII_DRIVER(ukphy);
NO_HAIKU_REENABLE_INTERRUPTS();

// the interrupt goes through pdos_intr_install below, never through haiku's handler
int
HAIKU_CHECK_DISABLE_INTERRUPTS(device_t dev)
{
	return 1;
}

// the node being attached, kept for the life of the kext (one emac), and its device
static struct pd_fbsd_platform sPlatform;
static device_t sDev;
static uint64_t sIntrs;

// FreeBSD printf here goes to dprintf, which the console does not show
void
pd_awg_log(const char *fmt, ...)
{
	char buf[256];
	va_list ap;

	va_start(ap, fmt);
	vsnprintf(buf, sizeof(buf), fmt, ap);
	va_end(ap);
	pdos_log(buf);
}

void pd_awg_debug_dump(device_t dev, uint32_t syscon, uint64_t intrs);
static uint32_t debug_syscon(void);

// boot-arg pdawg_debug=1: the emac, phy and rings every 5 s for 60 s after attach
static void
debug_thread(void *arg)
{
	for (int i = 0; i < 12; i++) {
		pdos_sleep_us(5000000);
		pd_awg_debug_dump(sDev, debug_syscon(), sIntrs);
	}
	pd_awg_log("awg: debug done, %llu interrupts %s\n", (unsigned long long)sIntrs,
	    sIntrs != 0 ? "delivered" : "never delivered");
	pdos_thread_exit();
}

void
__haiku_init_hardware()
{
	driver_t *drivers[] = {
		DRIVER_MODULE_NAME(awg, simplebus),
		NULL
	};
	const struct pd_fbsd_platform *pd = pd_fbsd_pending_platform();

	if (pd == NULL)
		return;
	if (sPlatform.nub != NULL && sPlatform.nub != pd->nub) {
		pd_awg_log("awg: one emac per kext, %p stays unattached\n", pd->nub);
		return;
	}
	sPlatform = *pd;
	if (_fbsd_init_hardware_platform(drivers) == B_OK && sDev != NULL &&
	    pdos_bootarg_int("pdawg_debug", 0) != 0)
		pdos_thread_start(debug_thread, NULL);
}

// ofw: node handles are small indexes into a table of registry entries,
// an xref the tree lacks gets a handle that answers nothing, as FreeBSD hands back the xref

#define PD_AWG_NODES		32
#define PD_AWG_DANGLING		0x80000000u
static void *sNodes[PD_AWG_NODES];

static phandle_t
node_handle(void *entry)
{
	int i;

	if (entry == NULL)
		return 0;
	for (i = 0; i < PD_AWG_NODES && sNodes[i] != NULL; i++) {
		if (sNodes[i] == entry)
			return i + 1;
	}
	if (i == PD_AWG_NODES)
		return 0;
	sNodes[i] = entry;
	return i + 1;
}

static void *
node_entry(phandle_t node)
{
	if (node == 0 || node > PD_AWG_NODES)
		return NULL;
	return sNodes[node - 1];
}

static int
node_prop(phandle_t node, const char *name, const void **data, uint32_t *len)
{
	void *entry = node_entry(node);

	if (entry == NULL)
		return -1;
	return pdos_dt_prop(entry, name, data, len);
}

phandle_t
ofw_bus_get_node(device_t dev)
{
	return node_handle(sPlatform.node);
}

// true when the nul-separated string list in name holds want
static int
prop_has_string(phandle_t node, const char *name, const char *want)
{
	const void *data;
	uint32_t len;
	const char *s;

	if (node_prop(node, name, &data, &len) != 0)
		return 0;
	s = data;
	for (uint32_t o = 0; o < len; o += strnlen(s + o, len - o) + 1) {
		if (strncmp(s + o, want, len - o) == 0)
			return 1;
	}
	return 0;
}

// the position of want in a -names list, or -1
static int
prop_string_index(phandle_t node, const char *name, const char *want)
{
	const void *data;
	uint32_t len;
	const char *s;
	int i = 0;

	if (node_prop(node, name, &data, &len) != 0)
		return -1;
	s = data;
	for (uint32_t o = 0; o < len; o += strnlen(s + o, len - o) + 1, i++) {
		if (strncmp(s + o, want, len - o) == 0)
			return i;
	}
	return -1;
}

int
ofw_bus_status_okay(device_t dev)
{
	phandle_t node = ofw_bus_get_node(dev);
	const void *data;
	uint32_t len;

	if (node_prop(node, "status", &data, &len) != 0 || len == 0)
		return 1;
	return strncmp(data, "okay", len) == 0 || strncmp(data, "ok", len) == 0;
}

int
ofw_bus_node_is_compatible(phandle_t node, const char *compat)
{
	return prop_has_string(node, "compatible", compat);
}

const struct ofw_compat_data *
ofw_bus_search_compatible(device_t dev, const struct ofw_compat_data *compat)
{
	phandle_t node = ofw_bus_get_node(dev);

	for (; compat->ocd_str != NULL; compat++) {
		if (ofw_bus_node_is_compatible(node, compat->ocd_str))
			break;
	}
	return compat;
}

// the loader stored numeric cells in host order, so the raw and the decoded read are the same
ssize_t
OF_getprop(phandle_t node, const char *name, void *buf, size_t len)
{
	const void *data;
	uint32_t plen;

	if (node_prop(node, name, &data, &plen) != 0)
		return -1;
	memcpy(buf, data, plen < len ? plen : len);
	return plen;
}

ssize_t
OF_getencprop(phandle_t node, const char *name, pcell_t *buf, size_t len)
{
	return OF_getprop(node, name, buf, len);
}

ssize_t
OF_getprop_alloc(phandle_t node, const char *name, void **buf)
{
	const void *data;
	uint32_t plen;

	*buf = NULL;
	if (node_prop(node, name, &data, &plen) != 0)
		return -1;
	*buf = malloc(plen + 1, M_DEVBUF, M_NOWAIT | M_ZERO);
	if (*buf == NULL)
		return -1;
	memcpy(*buf, data, plen);
	return plen;
}

void
OF_prop_free(void *buf)
{
	if (buf != NULL)
		free(buf, M_DEVBUF);
}

int
OF_hasprop(phandle_t node, const char *name)
{
	const void *data;
	uint32_t len;

	return node_prop(node, name, &data, &len) == 0;
}

phandle_t
OF_parent(phandle_t node)
{
	void *entry = node_entry(node);

	return entry != NULL ? node_handle(pdos_dt_parent(entry)) : 0;
}

phandle_t
OF_node_from_xref(phandle_t xref)
{
	void *entry = pdos_dt_find_phandle(xref);

	if (entry == NULL) {
		pd_awg_log("awg: no node for phandle %u\n", xref);
		return PD_AWG_DANGLING | xref;
	}
	return node_handle(entry);
}

device_t
OF_device_from_xref(phandle_t xref)
{
	return NULL;
}

int
fdt_ether_get_addr(phandle_t node, void *ifp, uint8_t *addr)
{
	static const char *names[] = { "local-mac-address", "mac-address" };
	const void *data;
	uint32_t len;

	for (int i = 0; i < 2; i++) {
		if (node_prop(node, names[i], &data, &len) != 0 || len != 6)
			continue;
		const uint8_t *m = data;
		if ((m[0] | m[1] | m[2] | m[3] | m[4] | m[5]) == 0 || (m[0] & 1) != 0)
			continue;
		memcpy(addr, m, 6);
		return 0;
	}
	return ENXIO;
}

// clocks, resets and the phy regulator: the board firmware (u-boot) leaves the emac's
// bus clock on, its reset deasserted and the phy powered, so these find the named entry
// in the node and do nothing with it

struct pd_awg_res {
	int unused;
};
static struct pd_awg_res sRes;

// the emac bus clock rate the mdc divider is worked out from. not read from the ccu: 300 MHz
// is above what the ahb runs at, so if_awg picks the largest divider (128) and mdc stays slow
#define PD_AWG_AHB_HZ		300000000ULL

static int
res_by_name(phandle_t node, const char *list, const char *name, struct pd_awg_res **out)
{
	*out = NULL;
	if (prop_string_index(node, list, name) < 0)
		return ENOENT;
	*out = &sRes;
	return 0;
}

static int
res_by_index(phandle_t node, const char *prop, int idx, struct pd_awg_res **out)
{
	const void *data;
	uint32_t len;

	*out = NULL;
	if (node_prop(node, prop, &data, &len) != 0 || len == 0)
		return ENOENT;
	*out = &sRes;
	return 0;
}

int
clk_get_by_ofw_name(device_t dev, phandle_t node, const char *name, clk_t *clk)
{
	return res_by_name(node != 0 ? node : ofw_bus_get_node(dev), "clock-names", name, clk);
}

int
clk_get_by_ofw_index(device_t dev, phandle_t node, int idx, clk_t *clk)
{
	return res_by_index(node != 0 ? node : ofw_bus_get_node(dev), "clocks", idx, clk);
}

// only the tx clock path (no syscon) asks by global name, which this board does not take
int
clk_get_by_name(device_t dev, const char *name, clk_t *clk)
{
	*clk = NULL;
	return ENOENT;
}

int
clk_set_parent_by_clk(clk_t clk, clk_t parent)
{
	return 0;
}

int
clk_enable(clk_t clk)
{
	return 0;
}

int
clk_disable(clk_t clk)
{
	return 0;
}

int
clk_get_freq(clk_t clk, uint64_t *freq)
{
	*freq = PD_AWG_AHB_HZ;
	return 0;
}

int
clk_release(clk_t clk)
{
	return 0;
}

int
hwreset_get_by_ofw_name(device_t dev, phandle_t node, const char *name, hwreset_t *rst)
{
	return res_by_name(node != 0 ? node : ofw_bus_get_node(dev), "reset-names", name, rst);
}

int
hwreset_get_by_ofw_idx(device_t dev, phandle_t node, int idx, hwreset_t *rst)
{
	return res_by_index(node != 0 ? node : ofw_bus_get_node(dev), "resets", idx, rst);
}

int
hwreset_assert(hwreset_t rst)
{
	return 0;
}

int
hwreset_deassert(hwreset_t rst)
{
	return 0;
}

void
hwreset_release(hwreset_t rst)
{
}

int
regulator_get_by_ofw_property(device_t dev, phandle_t node, const char *name, regulator_t *reg)
{
	const void *data;
	uint32_t len;

	*reg = NULL;
	if (node_prop(node != 0 ? node : ofw_bus_get_node(dev), name, &data, &len) != 0)
		return ENOENT;
	*reg = &sRes;
	return 0;
}

int
regulator_enable(regulator_t reg)
{
	return 0;
}

// the phy stays powered at shutdown, the firmware powers it on the next boot anyway
int
regulator_disable(regulator_t reg)
{
	return 0;
}

int
regulator_release(regulator_t reg)
{
	return 0;
}

// syscon: the system-control block mapped as plain mmio. if_awg rewrites the emac clock
// register (offset 0x30 for emac0 on h6/h616) from phy-mode and the delay properties.
// what reaches the register:
//   - PD_AWG_SYSCON_VALUE, or boot-arg pdawg_syscon=0x..., when set: written as is
//   - otherwise if_awg's value, but with the rgmii tx/rx delay fields (bits 12:10, 9:5)
//     u-boot left, unless boot-arg pdawg_dtdelays=1 takes the device tree's
// TODO: plug in the value u-boot leaves at 0x03000030 on the orange pi zero 3

#define PD_AWG_SYSCON_VALUE	0
#define PD_AWG_SYSCON_PHYS	0x03000000ULL
#define PD_AWG_SYSCON_SIZE	0x1000
#define PD_AWG_SYSCON_DELAYS	((0x7u << 10) | (0x1fu << 5))

struct syscon {
	volatile uint8_t	*va;
	uint64_t		phys;
};
static struct syscon sSyscon;

static uint64_t
node_reg_base(void *entry)
{
	const void *data;
	uint32_t len, ac = 1;
	void *parent = pdos_dt_parent(entry);

	if (parent != NULL && pdos_dt_prop(parent, "#address-cells", &data, &len) == 0 && len >= 4)
		ac = *(const uint32_t *)data;
	if (pdos_dt_prop(entry, "reg", &data, &len) != 0)
		return 0;
	if (ac == 2 && len >= 8)
		return *(const uint64_t *)data;
	return len >= 4 ? *(const uint32_t *)data : 0;
}

int
syscon_get_by_ofw_property(device_t dev, phandle_t node, char *name, struct syscon **sc)
{
	uint32_t xref;
	void *entry;
	uint64_t phys = 0;

	if (OF_getencprop(node, name, &xref, sizeof(xref)) == sizeof(xref) &&
	    (entry = pdos_dt_find_phandle(xref)) != NULL)
		phys = node_reg_base(entry);
	if (phys == 0)
		phys = PD_AWG_SYSCON_PHYS;
	if (sSyscon.va == NULL) {
		sSyscon.va = pdos_map_phys(phys, PD_AWG_SYSCON_SIZE, 1);
		if (sSyscon.va == NULL)
			return ENXIO;
		sSyscon.phys = phys;
	}
	device_printf(dev, "syscon at 0x%llx\n", (unsigned long long)sSyscon.phys);
	*sc = &sSyscon;
	return 0;
}

static uint32_t
debug_syscon(void)
{
	return sSyscon.va != NULL ? *(volatile uint32_t *)(sSyscon.va + 0x30) : 0;
}

uint32_t
pd_awg_syscon_read_4(struct syscon *sc, bus_size_t off)
{
	return *(volatile uint32_t *)(sc->va + off);
}

void
pd_awg_syscon_write_4(struct syscon *sc, bus_size_t off, uint32_t val)
{
	uint32_t old = pd_awg_syscon_read_4(sc, off), out = val;
	int forced = pdos_bootarg_int("pdawg_syscon", PD_AWG_SYSCON_VALUE);

	if (forced != 0)
		out = (uint32_t)forced;
	else if (pdos_bootarg_int("pdawg_dtdelays", 0) == 0)
		out = (val & ~PD_AWG_SYSCON_DELAYS) | (old & PD_AWG_SYSCON_DELAYS);
	pd_awg_log("awg: syscon 0x%llx was 0x%08x, driver wants 0x%08x, writing 0x%08x\n",
	    (unsigned long long)(sc->phys + off), old, val, out);
	*(volatile uint32_t *)(sc->va + off) = out;
}

// the sid root key a mac address is made from when u-boot left none in the emac.
// h6/h616 efuses at 0x03006000, the root key (chip id) at offset 0x200. a blank read gets a
// stable made-up key, so the address is the same each boot either way
#define PD_AWG_SID_KEY_PHYS	0x03006200ULL

int
aw_sid_get_fuse(enum aw_sid_fuse_id id, uint8_t *out, uint32_t *size)
{
	volatile uint32_t *sid;
	uint32_t key[4], any = 0, hash = 2166136261u;
	const char *name = "PDFBSDawg emac0";

	if (id != AW_SID_FUSE_ROOTKEY || *size < 16)
		return ENOENT;
	sid = pdos_map_phys(PD_AWG_SID_KEY_PHYS, 16, 1);
	for (int i = 0; i < 4; i++) {
		key[i] = sid != NULL ? sid[i] : 0;
		any |= key[i];
	}
	if (sid != NULL)
		pdos_unmap_phys((void *)sid, 16);
	if (any == 0) {
		for (; *name != '\0'; name++)
			hash = (hash ^ (unsigned char)*name) * 16777619u;
		for (int i = 0; i < 4; i++)
			key[i] = hash = hash * 16777619u + 0x9e3779b9u;
	}
	memcpy(out, key, 16);
	*size = 16;
	return 0;
}

// bus resources: the node's register windows mapped uncached, and its interrupts by index

#undef bus_alloc_resources
#undef bus_release_resources
#undef bus_setup_intr
#undef bus_teardown_intr

int
pd_awg_bus_alloc_resources(device_t dev, struct resource_spec *spec, struct resource **res)
{
	int i;

	sDev = dev;
	for (i = 0; spec[i].type != -1; i++) {
		struct resource *r = NULL;
		int rid = spec[i].rid;

		if (spec[i].type == SYS_RES_MEMORY && rid >= 0 && rid < sPlatform.nmem) {
			void *va = pdos_map_phys(sPlatform.mem_phys[rid], sPlatform.mem_size[rid], 1);
			r = va != NULL ? malloc(sizeof(*r), M_DEVBUF, M_NOWAIT | M_ZERO) : NULL;
			if (r != NULL) {
				r->r_bustag = BUS_SPACE_TAG_MEM;
				r->r_bushandle = (bus_space_handle_t)va;
				r->r_mapped_area = -2;
			}
		} else if (spec[i].type == SYS_RES_IRQ && rid >= 0 && rid < sPlatform.nirq) {
			r = malloc(sizeof(*r), M_DEVBUF, M_NOWAIT | M_ZERO);
			if (r != NULL) {
				r->r_bustag = BUS_SPACE_TAG_IRQ;
				r->r_bushandle = rid;
			}
		}
		if (r != NULL)
			r->r_type = spec[i].type;
		res[i] = r;
		if (r == NULL && (spec[i].flags & RF_OPTIONAL) == 0) {
			device_printf(dev, "no resource type %d rid %d\n", spec[i].type, rid);
			for (i++; spec[i].type != -1; i++)
				res[i] = NULL;
			pd_awg_bus_release_resources(dev, spec, res);
			return ENXIO;
		}
	}
	return 0;
}

void
pd_awg_bus_release_resources(device_t dev, const struct resource_spec *spec, struct resource **res)
{
	for (int i = 0; spec[i].type != -1; i++) {
		if (res[i] == NULL)
			continue;
		if (res[i]->r_type == SYS_RES_MEMORY)
			pdos_unmap_phys((void *)res[i]->r_bushandle, 0);
		free(res[i], M_DEVBUF);
		res[i] = NULL;
	}
}

struct pd_awg_intr {
	driver_intr_t	*handler;
	void		*arg;
	void		*cookie;
};

// runs on the interrupt's work loop thread, if_awg's handler takes its own lock
static int
intr_thunk(void *arg)
{
	struct pd_awg_intr *intr = arg;

	if (sIntrs++ == 0)
		pd_awg_log("awg: first interrupt delivered\n");
	intr->handler(intr->arg);
	return 1;
}

int
pd_awg_bus_setup_intr(device_t dev, struct resource *r, int flags,
    driver_filter_t *filter, driver_intr_t handler, void *arg, void **cookiep)
{
	struct pd_awg_intr *intr;

	if (r == NULL || handler == NULL)
		return EINVAL;
	intr = malloc(sizeof(*intr), M_DEVBUF, M_NOWAIT | M_ZERO);
	if (intr == NULL)
		return ENOMEM;
	intr->handler = handler;
	intr->arg = arg;
	intr->cookie = pdos_intr_install(sPlatform.nub, (int)r->r_bushandle, intr_thunk, intr);
	if (intr->cookie == NULL) {
		free(intr, M_DEVBUF);
		return ENXIO;
	}
	*cookiep = intr;
	return 0;
}

int
pd_awg_bus_teardown_intr(device_t dev, struct resource *r, void *cookie)
{
	struct pd_awg_intr *intr = cookie;

	if (intr == NULL)
		return EINVAL;
	pdos_intr_remove(intr->cookie);
	free(intr, M_DEVBUF);
	return 0;
}

// dma: the emac does not snoop the cpu caches, and haiku's busdma does no cache upkeep.
// every load is remembered by map, and a sync cleans and invalidates the lines of its segments

#undef bus_dmamap_load
#undef bus_dmamap_load_mbuf_sg
#undef bus_dmamap_unload
#undef bus_dmamap_sync

int bus_dmamap_load(bus_dma_tag_t dmat, bus_dmamap_t map, void *buf, bus_size_t buflen,
    bus_dmamap_callback_t *callback, void *callback_arg, int flags);
int bus_dmamap_load_mbuf_sg(bus_dma_tag_t dmat, bus_dmamap_t map, struct mbuf *mb,
    bus_dma_segment_t *segs, int *nsegs, int flags);
void bus_dmamap_unload(bus_dma_tag_t dmat, bus_dmamap_t map);
void bus_dmamap_sync(bus_dma_tag_t dmat, bus_dmamap_t map, bus_dmasync_op_t op);

// if_awg's TX_MAX_SEGS, and room for every map it makes (1024 tx, 256 rx, a spare and two rings)
#define PD_AWG_MAX_SEGS		20
#define PD_AWG_MAPS		2048

struct pd_awg_dmarec {
	bus_dmamap_t		map;
	int			nsegs;
	bus_dma_segment_t	segs[PD_AWG_MAX_SEGS];
};
static struct pd_awg_dmarec *sDmaRecs[PD_AWG_MAPS];

static struct pd_awg_dmarec *
dma_rec(bus_dmamap_t map, int create)
{
	uintptr_t h = ((uintptr_t)map >> 4) % PD_AWG_MAPS;

	for (int n = 0; n < PD_AWG_MAPS; n++, h = (h + 1) % PD_AWG_MAPS) {
		if (sDmaRecs[h] == NULL) {
			if (!create)
				return NULL;
			sDmaRecs[h] = malloc(sizeof(struct pd_awg_dmarec), M_DEVBUF, M_NOWAIT | M_ZERO);
			if (sDmaRecs[h] != NULL)
				sDmaRecs[h]->map = map;
			return sDmaRecs[h];
		}
		if (sDmaRecs[h]->map == map)
			return sDmaRecs[h];
	}
	return NULL;
}

static void
dma_remember(bus_dmamap_t map, const bus_dma_segment_t *segs, int nsegs)
{
	struct pd_awg_dmarec *rec = dma_rec(map, 1);

	if (rec == NULL) {
		pd_awg_log("awg: no room to track a dma map, its syncs do no cache upkeep\n");
		return;
	}
	if (nsegs > PD_AWG_MAX_SEGS)
		nsegs = PD_AWG_MAX_SEGS;
	memcpy(rec->segs, segs, nsegs * sizeof(*segs));
	rec->nsegs = nsegs;
}

static void
dma_flush(bus_dmamap_t map)
{
	struct pd_awg_dmarec *rec = dma_rec(map, 0);

	for (int i = 0; rec != NULL && i < rec->nsegs; i++)
		pdos_dma_sync_phys(rec->segs[i].ds_addr, rec->segs[i].ds_len);
}

struct dma_load_ctx {
	bus_dmamap_t		map;
	bus_dmamap_callback_t	*callback;
	void			*arg;
};

static void
dma_load_cb(void *arg, bus_dma_segment_t *segs, int nsegs, int error)
{
	struct dma_load_ctx *ctx = arg;

	if (error == 0)
		dma_remember(ctx->map, segs, nsegs);
	ctx->callback(ctx->arg, segs, nsegs, error);
}

int
pd_awg_dmamap_load(bus_dma_tag_t dmat, bus_dmamap_t map, void *buf, bus_size_t buflen,
    bus_dmamap_callback_t *callback, void *callback_arg, int flags)
{
	struct dma_load_ctx ctx = { map, callback, callback_arg };

	return bus_dmamap_load(dmat, map, buf, buflen, dma_load_cb, &ctx, flags);
}

int
pd_awg_dmamap_load_mbuf_sg(bus_dma_tag_t dmat, bus_dmamap_t map, struct mbuf *mb,
    bus_dma_segment_t *segs, int *nsegs, int flags)
{
	int error = bus_dmamap_load_mbuf_sg(dmat, map, mb, segs, nsegs, flags);

	if (error == 0)
		dma_remember(map, segs, *nsegs);
	return error;
}

void
pd_awg_dmamap_unload(bus_dma_tag_t dmat, bus_dmamap_t map)
{
	struct pd_awg_dmarec *rec = dma_rec(map, 0);

	if (rec != NULL)
		rec->nsegs = 0;
	bus_dmamap_unload(dmat, map);
}

// a bounced map copies in before the device reads and out after it wrote, so the lines are
// cleaned after the copy in and dropped before the copy out
void
pd_awg_dmamap_sync(bus_dma_tag_t dmat, bus_dmamap_t map, bus_dmasync_op_t op)
{
	if ((op & BUS_DMASYNC_POSTREAD) != 0)
		dma_flush(map);
	bus_dmamap_sync(dmat, map, op);
	if ((op & (BUS_DMASYNC_PREREAD | BUS_DMASYNC_PREWRITE)) != 0)
		dma_flush(map);
}
