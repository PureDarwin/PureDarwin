/*
 * Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MIT
 */
// if_awg built through this file, so the mdio filter and the debug dump can reach its softc and mii helpers
// while the vendored source stays as FreeBSD has it

// realtek phys also answer at mdio address 0, the broadcast address. mii then attaches
// the phy twice and isolates one copy, which is the real chip, so address 0 reads as
// empty when the same phy answers at its own address
#define awg_miibus_readreg(dev, phy, reg) awg_miibus_readreg_raw(dev, phy, reg)
struct device;
static int (awg_miibus_readreg)(struct device *dev, int phy, int reg);

#include "arm/allwinner/if_awg.c"

#undef awg_miibus_readreg

static int
awg_miibus_readreg(device_t dev, int phy, int reg)
{
	int id1, id2, a;

	if (phy == 0) {
		id1 = awg_miibus_readreg_raw(dev, 0, MII_PHYIDR1);
		id2 = awg_miibus_readreg_raw(dev, 0, MII_PHYIDR2);
		for (a = 1; a < 32 && id1 != 0 && id1 != 0xffff; a++) {
			if (awg_miibus_readreg_raw(dev, a, MII_PHYIDR1) == id1 &&
			    awg_miibus_readreg_raw(dev, a, MII_PHYIDR2) == id2)
				return (0xffff);
		}
	}
	return (awg_miibus_readreg_raw(dev, phy, reg));
}

void pd_awg_log(const char *fmt, ...);

// one line set of the emac, phy and ring state, for boot-arg pdawg_debug=1
void
pd_awg_debug_dump(device_t dev, uint32_t syscon, uint64_t intrs)
{
	struct awg_softc *sc = device_get_softc(dev);
	struct mii_data *mii;
	struct mii_softc *phy;
	int addr = -1;

	if (sc == NULL || sc->miibus == NULL)
		return;
	mii = device_get_softc(sc->miibus);
	AWG_LOCK(sc);
	phy = mii != NULL ? LIST_FIRST(&mii->mii_phys) : NULL;
	if (phy != NULL)
		addr = phy->mii_phy;
	pd_awg_log("awg: syscon 0x%08x, interrupts %llu, link %d\n", syscon,
	    (unsigned long long)intrs, sc->link);
	if (addr >= 0) {
		pd_awg_log("awg: phy %d bmcr 0x%04x bmsr 0x%04x id 0x%04x 0x%04x\n", addr,
		    awg_miibus_readreg(dev, addr, MII_BMCR), awg_miibus_readreg(dev, addr, MII_BMSR),
		    awg_miibus_readreg(dev, addr, MII_PHYIDR1), awg_miibus_readreg(dev, addr, MII_PHYIDR2));
	} else
		pd_awg_log("awg: no phy attached\n");
	if (mii != NULL)
		pd_awg_log("awg: mii status 0x%x active 0x%x (subtype %d, %s duplex)\n",
		    mii->mii_media_status, mii->mii_media_active, IFM_SUBTYPE(mii->mii_media_active),
		    (mii->mii_media_active & IFM_FDX) != 0 ? "full" : "half");
	pd_awg_log("awg: basic 0x%08x 0x%08x int sta 0x%08x en 0x%08x\n",
	    RD4(sc, EMAC_BASIC_CTL_0), RD4(sc, EMAC_BASIC_CTL_1), RD4(sc, EMAC_INT_STA),
	    RD4(sc, EMAC_INT_EN));
	pd_awg_log("awg: tx ctl 0x%08x 0x%08x dma sta 0x%08x desc 0x%08x list 0x%08x\n",
	    RD4(sc, EMAC_TX_CTL_0), RD4(sc, EMAC_TX_CTL_1), RD4(sc, EMAC_TX_DMA_STA),
	    RD4(sc, EMAC_TX_DMA_CUR_DESC), RD4(sc, EMAC_TX_DMA_LIST));
	pd_awg_log("awg: rx ctl 0x%08x 0x%08x dma sta 0x%08x desc 0x%08x list 0x%08x frm flt 0x%08x\n",
	    RD4(sc, EMAC_RX_CTL_0), RD4(sc, EMAC_RX_CTL_1), RD4(sc, EMAC_RX_DMA_STA),
	    RD4(sc, EMAC_RX_DMA_CUR_DESC), RD4(sc, EMAC_RX_DMA_LIST), RD4(sc, EMAC_RX_FRM_FLT));
	pd_awg_log("awg: packets in %llu out %llu, errors in %llu out %llu\n",
	    (unsigned long long)sc->ifp->if_ipackets, (unsigned long long)sc->ifp->if_opackets,
	    (unsigned long long)sc->ifp->if_ierrors, (unsigned long long)sc->ifp->if_oerrors);
	pd_awg_log("awg: tx cur %u next %u queued %u, rx cur %u, ring pa tx 0x%llx rx 0x%llx\n",
	    sc->tx.cur, sc->tx.next, sc->tx.queued, sc->rx.cur,
	    (unsigned long long)sc->tx.desc_ring_paddr, (unsigned long long)sc->rx.desc_ring_paddr);
	AWG_UNLOCK(sc);
}
