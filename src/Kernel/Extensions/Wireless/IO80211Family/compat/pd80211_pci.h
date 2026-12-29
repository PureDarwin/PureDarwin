// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PureDarwin Project
// the openbsd pci, bus_space and bus_dma interfaces net80211's pci drivers use, carried out by pd80211_pci.cpp
#ifndef PD80211_PCI_H
#define PD80211_PCI_H

#include <stdint.h>
#include <sys/types.h>
#include <libkern/OSByteOrder.h>

#ifdef __cplusplus
extern "C" {
#endif

struct mbuf;
struct pd80211_pci;

// names of our own for what other kexts can define too, as for the mbuf calls in pd80211_compat.h
#define pci_conf_read		pd80211_pci_conf_read
#define pci_conf_write		pd80211_pci_conf_write
#define pci_get_capability	pd80211_pci_get_capability
#define pci_mapreg_type		pd80211_pci_mapreg_type
#define pci_mapreg_map		pd80211_pci_mapreg_map
#define pci_matchbyid		pd80211_pci_matchbyid
#define pci_set_powerstate	pd80211_pci_set_powerstate
#define pci_intr_enable_msivec	pd80211_pci_intr_enable_msivec
#define pci_intr_map_msi	pd80211_pci_intr_map_msi
#define pci_intr_map_msivec	pd80211_pci_intr_map_msivec
#define pci_intr_map		pd80211_pci_intr_map
#define pci_intr_string		pd80211_pci_intr_string
#define pci_intr_establish	pd80211_pci_intr_establish
#define pci_intr_disestablish	pd80211_pci_intr_disestablish
#define bus_dmamap_create	pd80211_bus_dmamap_create
#define bus_dmamap_destroy	pd80211_bus_dmamap_destroy
#define bus_dmamap_load		pd80211_bus_dmamap_load
#define bus_dmamap_load_mbuf	pd80211_bus_dmamap_load_mbuf
#define bus_dmamap_load_raw	pd80211_bus_dmamap_load_raw
#define bus_dmamap_unload	pd80211_bus_dmamap_unload
#define bus_dmamap_sync		pd80211_bus_dmamap_sync
#define bus_dmamem_alloc	pd80211_bus_dmamem_alloc
#define bus_dmamem_alloc_range	pd80211_bus_dmamem_alloc_range
#define bus_dmamem_free		pd80211_bus_dmamem_free
#define bus_dmamem_map		pd80211_bus_dmamem_map
#define bus_dmamem_unmap	pd80211_bus_dmamem_unmap

// registers

typedef int		bus_space_tag_t;
typedef uintptr_t	bus_space_handle_t;
typedef uint64_t	bus_size_t;
typedef uint64_t	bus_addr_t;

static inline uint8_t
bus_space_read_1(bus_space_tag_t t, bus_space_handle_t h, bus_size_t o)
{
	(void)t;
	return *(volatile uint8_t *)(h + o);
}

static inline uint16_t
bus_space_read_2(bus_space_tag_t t, bus_space_handle_t h, bus_size_t o)
{
	(void)t;
	return OSSwapLittleToHostInt16(*(volatile uint16_t *)(h + o));
}

static inline uint32_t
bus_space_read_4(bus_space_tag_t t, bus_space_handle_t h, bus_size_t o)
{
	(void)t;
	return OSSwapLittleToHostInt32(*(volatile uint32_t *)(h + o));
}

static inline void
bus_space_write_1(bus_space_tag_t t, bus_space_handle_t h, bus_size_t o, uint8_t v)
{
	(void)t;
	*(volatile uint8_t *)(h + o) = v;
}

static inline void
bus_space_write_2(bus_space_tag_t t, bus_space_handle_t h, bus_size_t o, uint16_t v)
{
	(void)t;
	*(volatile uint16_t *)(h + o) = OSSwapHostToLittleInt16(v);
}

static inline void
bus_space_write_4(bus_space_tag_t t, bus_space_handle_t h, bus_size_t o, uint32_t v)
{
	(void)t;
	*(volatile uint32_t *)(h + o) = OSSwapHostToLittleInt32(v);
}

static inline void
bus_space_read_region_1(bus_space_tag_t t, bus_space_handle_t h, bus_size_t o, uint8_t *p, bus_size_t n)
{
	while (n-- > 0)
		*p++ = bus_space_read_1(t, h, o++);
}

static inline void
bus_space_write_region_1(bus_space_tag_t t, bus_space_handle_t h, bus_size_t o, const uint8_t *p, bus_size_t n)
{
	while (n-- > 0)
		bus_space_write_1(t, h, o++, *p++);
}

static inline int
bus_space_subregion(bus_space_tag_t t, bus_space_handle_t h, bus_size_t o, bus_size_t n, bus_space_handle_t *hp)
{
	(void)t;
	(void)n;
	*hp = h + o;
	return 0;
}

// the bars stay mapped until pd80211_pci_detach
#define bus_space_unmap(t, h, n)	((void)0)

#define BUS_SPACE_BARRIER_READ	1
#define BUS_SPACE_BARRIER_WRITE	2
#define bus_space_barrier(t, h, o, l, f)	__sync_synchronize()

// dma, every map and segment remembers the iokit objects behind it

typedef struct pd80211_pci *bus_dma_tag_t;

typedef struct {
	bus_addr_t	ds_addr;
	bus_size_t	ds_len;
	void		*_ds_mem;	// the IOBufferMemoryDescriptor, NULL for dma32
	void		*_ds_va;	// the dma32 pool's mapping, NULL otherwise
} bus_dma_segment_t;

struct bus_dmamap {
	bus_size_t	dm_mapsize;
	int		dm_nsegs;
	int		_dm_maxsegs;
	bus_size_t	_dm_size;
	void		*_dm_cmd;
	void		*_dm_md;
	// dma32: the buffer below 4GiB the device sees and what was loaded into it
	void		*_dm_bounce;
	bus_addr_t	_dm_bounce_pa;
	bus_size_t	_dm_bounce_len;
	void		*_dm_buf;
	void		*_dm_mbuf;
	int		_dm_flags;
	bus_dma_segment_t dm_segs[1];
};
typedef struct bus_dmamap *bus_dmamap_t;

#define BUS_DMA_WAITOK		0x0000
#define BUS_DMA_NOWAIT		0x0001
#define BUS_DMA_ALLOCNOW	0x0002
#define BUS_DMA_COHERENT	0x0004
#define BUS_DMA_ZERO		0x0008
#define BUS_DMA_64BIT		0x0010
#define BUS_DMA_READ		0x0200
#define BUS_DMA_WRITE		0x0400
#define BUS_DMASYNC_PREREAD	0x01
#define BUS_DMASYNC_POSTREAD	0x02
#define BUS_DMASYNC_PREWRITE	0x04
#define BUS_DMASYNC_POSTWRITE	0x08

int	bus_dmamap_create(bus_dma_tag_t, bus_size_t, int, bus_size_t, bus_size_t, int, bus_dmamap_t *);
void	bus_dmamap_destroy(bus_dma_tag_t, bus_dmamap_t);
int	bus_dmamap_load(bus_dma_tag_t, bus_dmamap_t, void *, bus_size_t, void *, int);
int	bus_dmamap_load_mbuf(bus_dma_tag_t, bus_dmamap_t, struct mbuf *, int);
int	bus_dmamap_load_raw(bus_dma_tag_t, bus_dmamap_t, bus_dma_segment_t *, int, bus_size_t, int);
void	bus_dmamap_unload(bus_dma_tag_t, bus_dmamap_t);
void	bus_dmamap_sync(bus_dma_tag_t, bus_dmamap_t, bus_addr_t, bus_size_t, int);
int	bus_dmamem_alloc(bus_dma_tag_t, bus_size_t, bus_size_t, bus_size_t, bus_dma_segment_t *, int, int *, int);
int	bus_dmamem_alloc_range(bus_dma_tag_t, bus_size_t, bus_size_t, bus_size_t, bus_dma_segment_t *, int, int *, int, bus_addr_t, bus_addr_t);
void	bus_dmamem_free(bus_dma_tag_t, bus_dma_segment_t *, int);
int	bus_dmamem_map(bus_dma_tag_t, bus_dma_segment_t *, int, size_t, caddr_t *, int);
void	bus_dmamem_unmap(bus_dma_tag_t, caddr_t, size_t);

// pci

typedef uint32_t	pcireg_t;
typedef struct pd80211_pci *pci_chipset_tag_t;
typedef struct pd80211_pci *pcitag_t;
typedef struct {
	int		ih_index;
} pci_intr_handle_t;

struct pci_attach_args {
	pci_chipset_tag_t pa_pc;
	pcitag_t	pa_tag;
	bus_dma_tag_t	pa_dmat;
	pcireg_t	pa_id;
};
struct pci_matchid {
	uint16_t	pm_vid;
	uint16_t	pm_pid;
};

#define PCI_VENDOR(id)		((id) & 0xffff)
#define PCI_PRODUCT(id)		(((id) >> 16) & 0xffff)
#define PCI_ID_REG		0x00
#define PCI_COMMAND_STATUS_REG	0x04
#define PCI_COMMAND_MASTER_ENABLE	0x00000004
#define PCI_MAPREG_START	0x10
#define PCI_SUBSYS_ID_REG	0x2c
#define PCI_MAPREG_TYPE_MEM	0x00000000
#define PCI_MAPREG_MEM_TYPE_64BIT	0x00000004
#define PCI_CAP_MSI		0x05
#define PCI_CAP_PCIEXPRESS	0x10
#define PCI_MSI_MC		0x00
#define PCI_MSI_MC_C64		0x00800000
#define PCI_MSI_MC_MSIE		0x00010000
#define PCI_MSI_MA		0x04
#define PCI_MSI_MAU32		0x08
#define PCI_MSI_MD32		0x08
#define PCI_MSI_MD64		0x0c
#define PCI_PCIE_LCSR		0x10
#define PCI_PCIE_LCSR_ASPM_L0S	0x00000001
#define PCI_PCIE_LCSR_ASPM_L1	0x00000002
#define PCI_PMCSR_STATE_D0	0x0000

pcireg_t pci_conf_read(pci_chipset_tag_t, pcitag_t, int);
void	pci_conf_write(pci_chipset_tag_t, pcitag_t, int, pcireg_t);
int	pci_get_capability(pci_chipset_tag_t, pcitag_t, int, int *, pcireg_t *);
pcireg_t pci_mapreg_type(pci_chipset_tag_t, pcitag_t, int);
int	pci_mapreg_map(struct pci_attach_args *, int, pcireg_t, int, bus_space_tag_t *,
	    bus_space_handle_t *, bus_addr_t *, bus_size_t *, bus_size_t);
int	pci_matchbyid(struct pci_attach_args *, const struct pci_matchid *, int);
int	pci_set_powerstate(pci_chipset_tag_t, pcitag_t, int);
int	pci_intr_enable_msivec(struct pci_attach_args *, int);
int	pci_intr_map_msi(struct pci_attach_args *, pci_intr_handle_t *);
int	pci_intr_map_msivec(struct pci_attach_args *, int, pci_intr_handle_t *);
int	pci_intr_map(struct pci_attach_args *, pci_intr_handle_t *);
const char *pci_intr_string(pci_chipset_tag_t, pci_intr_handle_t);
void	*pci_intr_establish(pci_chipset_tag_t, pci_intr_handle_t, int, int (*)(void *), void *, const char *);
void	pci_intr_disestablish(pci_chipset_tag_t, void *);

// firmware, a directory under /Library/Firmware and a file name in it
int	pd80211_loadfirmware(const char *, const char *, u_char **, size_t *);

#ifdef __cplusplus

class IOInterruptEventSource;
class IOMemoryMap;
class IOPCIDevice;
class IOService;
class IOWorkLoop;
class OSSymbol;

#define PD80211_PCI_MAX_INTRS	4
#define PD80211_PCI_MAX_BARS	6

struct pd80211_pci_intr {
	IOInterruptEventSource *source;
	int		(*fn)(void *);
	void		*arg;
};

// a driver's pci device, the tag in every pci and bus_dma call
struct pd80211_pci {
	IOService	*owner;
	IOPCIDevice	*pci;
	IOWorkLoop	*loop;
	IOMemoryMap	*bars[PD80211_PCI_MAX_BARS];
	struct pd80211_pci_intr intrs[PD80211_PCI_MAX_INTRS];
	// msis the work loop has taken
	uint32_t	intrCount;
	// set when the pci host lends dma32
	const OSSymbol	*allocSym;
	const OSSymbol	*freeSym;
	uint64_t	inUse;
	uint64_t	peak;
};

// opens the device and fills in what the driver's match and attach take
bool	pd80211_pci_attach(struct pd80211_pci *, IOService *, IOPCIDevice *, struct pci_attach_args *);
void	pd80211_pci_stop_intrs(struct pd80211_pci *);
void	pd80211_pci_detach(struct pd80211_pci *);
bool	pd80211_wait_for_root(void);

}
#endif

#endif
