// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MIT
// force-included into if_awg: the bus and busdma calls go to glue.c, which answers them from the
// device-tree node and keeps the caches in step with the emac's dma
#ifndef PD_AWG_COMPAT_H
#define PD_AWG_COMPAT_H

#define bus_alloc_resources		pd_awg_bus_alloc_resources
#define bus_release_resources		pd_awg_bus_release_resources
#define bus_setup_intr			pd_awg_bus_setup_intr
#define bus_teardown_intr		pd_awg_bus_teardown_intr
#define bus_dmamap_load			pd_awg_dmamap_load
#define bus_dmamap_load_mbuf_sg		pd_awg_dmamap_load_mbuf_sg
#define bus_dmamap_unload		pd_awg_dmamap_unload
#define bus_dmamap_sync			pd_awg_dmamap_sync

// no bpf listeners in the layer
#define bpf_mtap_if(ifp, m)		do { } while (0)

#endif
