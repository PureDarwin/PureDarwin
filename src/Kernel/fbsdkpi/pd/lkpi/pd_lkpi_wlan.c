// SPDX-License-Identifier: MIT
// the wlan side of attach: once a linuxkpi driver registered its ieee80211com,
// one station vap is made so its ifnet can be handed to iokit

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/kernel.h>
#include <sys/bus.h>
#include <sys/haiku-module.h>

#include <net/if.h>
#include <net/if_var.h>
#include <net/ethernet.h>
#include <net/if_media.h>

#include <net80211/ieee80211_var.h>

struct ieee80211vap *pd_wlan_create_vap(struct ieee80211com *ic, int unit);
extern int (*pd_fbsd_post_attach)(device_t dev);
extern int pd_fbsd_frames_on_transmit;
extern void (*pd_fbsd_settle)(void *ifp);

int pdos_bootarg_int(const char *name, int def);

static int sVapUnit;

static void
create_missing_vap(void *arg, struct ieee80211com *ic)
{
	int *made = arg;

	if (!TAILQ_EMPTY(&ic->ic_vaps))
		return;

	struct ieee80211vap *vap = pd_wlan_create_vap(ic, sVapUnit);
	if (vap == NULL) {
		ic_printf(ic, "could not create a station vap\n");
		return;
	}
	// net80211 starts a vap on auto roaming, which joins the best open network the first time
	// it comes up: only join what the user picked
	vap->iv_roaming = IEEE80211_ROAMING_MANUAL;
	// net80211 debug categories (IEEE80211_MSG_*), what wlandebug sets on FreeBSD
	vap->iv_debug = pdos_bootarg_int("pd_wlan_debug", 0);
	sVapUnit++;
	(*made)++;
	if_printf(vap->iv_ifp, "station vap on %s\n", ic->ic_name);
}

static int
lkpi_wlan_post_attach(device_t dev)
{
	int made = 0;

	ieee80211_iterate_coms(create_missing_vap, &made);
	return made > 0 ? 0 : ENXIO;
}

// a vap's queued state changes and its radio's up or down, finished before pd_fbsd_up brings it up again
struct vap_lookup {
	struct ifnet *ifp;
	struct ieee80211vap *vap;
};

static void
find_vap(void *arg, struct ieee80211com *ic)
{
	struct vap_lookup *lookup = arg;
	struct ieee80211vap *vap;

	TAILQ_FOREACH(vap, &ic->ic_vaps, iv_next) {
		if (vap->iv_ifp == lookup->ifp)
			lookup->vap = vap;
	}
}

// the hook runs for every freebsd interface, an ethernet one beside the wifi has no vap behind it
static void
lkpi_wlan_settle(void *cookie)
{
	struct vap_lookup lookup = { cookie, NULL };

	ieee80211_iterate_coms(find_vap, &lookup);
	if (lookup.vap == NULL)
		return;
	struct ieee80211vap *vap = lookup.vap;
	struct ieee80211com *ic = vap->iv_ic;

	for (int i = 0; i < NET80211_IV_NSTATE_NUM; i++)
		ieee80211_draintask(ic, &vap->iv_nstate_task[i]);
	ieee80211_waitfor_parent(ic);
}

status_t
init_wlan_stack(void)
{
	pd_fbsd_settle = lkpi_wlan_settle;
	pd_fbsd_post_attach = lkpi_wlan_post_attach;
	pd_fbsd_frames_on_transmit = 1;
	return B_OK;
}

void
uninit_wlan_stack(void)
{
	pd_fbsd_post_attach = NULL;
}

status_t
start_wlan(device_t dev)
{
	return B_OK;
}

status_t
stop_wlan(device_t dev)
{
	return B_OK;
}

status_t
wlan_control(void *cookie, uint32 op, void *arg, size_t length)
{
	return B_BAD_VALUE;
}

status_t
wlan_close(void *cookie)
{
	return B_OK;
}
