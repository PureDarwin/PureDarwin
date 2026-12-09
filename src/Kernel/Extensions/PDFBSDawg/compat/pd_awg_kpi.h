// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MIT
// the ofw, fdt, clk, hwreset, regulator, syscon, gpio and sid calls if_awg makes, answered by glue.c
// from the device-tree node the platform nub stands for
#ifndef PD_AWG_KPI_H
#define PD_AWG_KPI_H

#include <sys/types.h>
#include <sys/bus.h>

typedef uint32_t phandle_t;
typedef uint32_t pcell_t;

struct ofw_compat_data {
	const char	*ocd_str;
	uintptr_t	ocd_data;
};

#define SIMPLEBUS_PNP_INFO(t)

phandle_t ofw_bus_get_node(device_t dev);
int ofw_bus_status_okay(device_t dev);
const struct ofw_compat_data *ofw_bus_search_compatible(device_t dev,
    const struct ofw_compat_data *compat);
int ofw_bus_node_is_compatible(phandle_t node, const char *compat);

ssize_t OF_getprop(phandle_t node, const char *name, void *buf, size_t len);
ssize_t OF_getencprop(phandle_t node, const char *name, pcell_t *buf, size_t len);
ssize_t OF_getprop_alloc(phandle_t node, const char *name, void **buf);
void OF_prop_free(void *buf);
int OF_hasprop(phandle_t node, const char *name);
phandle_t OF_parent(phandle_t node);
phandle_t OF_node_from_xref(phandle_t xref);
device_t OF_device_from_xref(phandle_t xref);

int fdt_ether_get_addr(phandle_t node, void *ifp, uint8_t *addr);

// clocks, resets and regulators
typedef struct pd_awg_res *clk_t;
typedef struct pd_awg_res *hwreset_t;
typedef struct pd_awg_res *regulator_t;

int clk_get_by_ofw_name(device_t dev, phandle_t node, const char *name, clk_t *clk);
int clk_get_by_ofw_index(device_t dev, phandle_t node, int idx, clk_t *clk);
int clk_get_by_name(device_t dev, const char *name, clk_t *clk);
int clk_set_parent_by_clk(clk_t clk, clk_t parent);
int clk_enable(clk_t clk);
int clk_disable(clk_t clk);
int clk_get_freq(clk_t clk, uint64_t *freq);
int clk_release(clk_t clk);

int hwreset_get_by_ofw_name(device_t dev, phandle_t node, const char *name, hwreset_t *rst);
int hwreset_get_by_ofw_idx(device_t dev, phandle_t node, int idx, hwreset_t *rst);
int hwreset_assert(hwreset_t rst);
int hwreset_deassert(hwreset_t rst);
void hwreset_release(hwreset_t rst);

int regulator_get_by_ofw_property(device_t dev, phandle_t node, const char *name, regulator_t *reg);
int regulator_enable(regulator_t reg);
int regulator_disable(regulator_t reg);
int regulator_release(regulator_t reg);

// the system-control block, plain mmio
struct syscon;
int syscon_get_by_ofw_property(device_t dev, phandle_t node, char *name, struct syscon **sc);
uint32_t pd_awg_syscon_read_4(struct syscon *sc, bus_size_t off);
void pd_awg_syscon_write_4(struct syscon *sc, bus_size_t off, uint32_t val);
#define SYSCON_READ_4(sc, off)		pd_awg_syscon_read_4((sc), (off))
#define SYSCON_WRITE_4(sc, off, val)	pd_awg_syscon_write_4((sc), (off), (val))

// no gpio provider: OF_device_from_xref finds none, so the reset-gpio path stops before these
#define GPIO_PIN_LOW		0
#define GPIO_PIN_HIGH		1
#define GPIO_PIN_OUTPUT		0x0002
#define GPIO_MAP_GPIOS(...)	ENXIO
#define GPIO_PIN_SETFLAGS(...)	ENXIO
#define GPIO_PIN_SET(...)	ENXIO

// the security id efuses
enum aw_sid_fuse_id {
	AW_SID_FUSE_ROOTKEY = 0,
};
int aw_sid_get_fuse(enum aw_sid_fuse_id id, uint8_t *out, uint32_t *size);

#endif
