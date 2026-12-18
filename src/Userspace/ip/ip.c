/*
 * SPDX-License-Identifier: BSD-2-Clause
 * Copyright (c) 2026 The PureDarwin Project
 *
 * ip - read-only translation of the common Linux commands for people coming from Linux:
 *   ip addr [show [dev] IF]   ip link [show [dev] IF]   ip route [show]
 * -4 / -6 limit the family, -br gives one line per interface.
 * Changing settings stays with ifconfig, route and Settings.
 */
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/sysctl.h>
#include <sys/ioctl.h>
#include <net/if.h>
#include <net/if_dl.h>
#include <net/if_types.h>
#include <net/route.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <ifaddrs.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int fam = AF_UNSPEC, brief;

static void
usage(void)
{
	fprintf(stderr,
	    "usage: ip [-4 | -6] [-br] addr [show [dev] IFNAME]\n"
	    "       ip [-br] link [show [dev] IFNAME]\n"
	    "       ip [-4 | -6] route [show]\n"
	    "ip is read-only on PureDarwin, use ifconfig and route to change settings\n");
	exit(2);
}

/* netmask length for family af. Masks from the routing socket can be shortened and carry no family,
 * sa_len says how much of the address is there */
static int
prefixlen_af(const struct sockaddr *m, int af)
{
	const unsigned char *p, *base;
	int n, len = 0;
	if (m == NULL || m->sa_len == 0)
		return 0;
	if (af == AF_INET6) {
		base = (const unsigned char *)&((const struct sockaddr_in6 *)m)->sin6_addr;
		n = 16;
	} else {
		base = (const unsigned char *)&((const struct sockaddr_in *)m)->sin_addr;
		n = 4;
	}
	int avail = m->sa_len - (int)(base - (const unsigned char *)m);
	if (avail < n)
		n = avail < 0 ? 0 : avail;
	p = base;
	for (int i = 0; i < n; i++)
		for (int b = 7; b >= 0; b--) {
			if (!(p[i] & (1 << b)))
				return len;
			len++;
		}
	return len;
}

static const char *
addr_str(const struct sockaddr *sa, char *buf, size_t len)
{
	buf[0] = 0;
	if (sa->sa_family == AF_INET)
		inet_ntop(AF_INET, &((const struct sockaddr_in *)sa)->sin_addr, buf, (socklen_t)len);
	else if (sa->sa_family == AF_INET6) {
		/* the kernel keeps a link-local scope id in bytes 2 and 3, clear it for printing */
		struct in6_addr a = ((const struct sockaddr_in6 *)sa)->sin6_addr;
		if (IN6_IS_ADDR_LINKLOCAL(&a) || IN6_IS_ADDR_MC_LINKLOCAL(&a) || IN6_IS_ADDR_MC_NODELOCAL(&a))
			a.s6_addr[2] = a.s6_addr[3] = 0;
		inet_ntop(AF_INET6, &a, buf, (socklen_t)len);
	}
	return buf;
}

static void
flags_str(unsigned f, char *out, size_t len)
{
	static const struct { unsigned bit; const char *name; } t[] = {
		{ IFF_BROADCAST, "BROADCAST" }, { IFF_LOOPBACK, "LOOPBACK" }, { IFF_POINTOPOINT, "POINTOPOINT" },
		{ IFF_MULTICAST, "MULTICAST" }, { IFF_PROMISC, "PROMISC" }, { IFF_UP, "UP" },
		{ IFF_RUNNING, "LOWER_UP" } };
	out[0] = 0;
	for (size_t i = 0; i < sizeof(t) / sizeof(t[0]); i++)
		if (f & t[i].bit) {
			if (out[0]) strlcat(out, ",", len);
			strlcat(out, t[i].name, len);
		}
}

static int
if_mtu(const char *name)
{
	struct ifreq r;
	int s = socket(AF_INET, SOCK_DGRAM, 0), mtu = 0;
	if (s < 0)
		return 0;
	memset(&r, 0, sizeof(r));
	strlcpy(r.ifr_name, name, sizeof(r.ifr_name));
	if (ioctl(s, SIOCGIFMTU, &r) == 0)
		mtu = r.ifr_mtu;
	close(s);
	return mtu;
}

static void
link_line(struct ifaddrs *all, const char *name, unsigned idx, unsigned flags)
{
	char fl[160], mac[32] = "", state[8];
	int loop = (flags & IFF_LOOPBACK) != 0;
	for (struct ifaddrs *a = all; a; a = a->ifa_next) {
		if (strcmp(a->ifa_name, name) || !a->ifa_addr || a->ifa_addr->sa_family != AF_LINK)
			continue;
		const struct sockaddr_dl *dl = (const struct sockaddr_dl *)a->ifa_addr;
		const unsigned char *m = (const unsigned char *)LLADDR(dl);
		if (dl->sdl_alen == 6)
			snprintf(mac, sizeof(mac), "%02x:%02x:%02x:%02x:%02x:%02x", m[0], m[1], m[2], m[3], m[4], m[5]);
	}
	snprintf(state, sizeof(state), "%s", loop ? "UNKNOWN" : (flags & IFF_RUNNING) ? "UP" : "DOWN");
	if (brief) {
		printf("%-16s %-14s %s <%s>\n", name, state, mac[0] ? mac : "00:00:00:00:00:00",
		    (flags_str(flags, fl, sizeof(fl)), fl));
		return;
	}
	flags_str(flags, fl, sizeof(fl));
	printf("%u: %s: <%s> mtu %d state %s\n", idx, name, fl, if_mtu(name), state);
	if (loop)
		printf("    link/loopback 00:00:00:00:00:00 brd 00:00:00:00:00:00\n");
	else if (mac[0])
		printf("    link/ether %s brd ff:ff:ff:ff:ff:ff\n", mac);
	else
		printf("    link/none\n");
}

static int
cmd_addr_link(int addrs, const char *only)
{
	struct ifaddrs *all;
	if (getifaddrs(&all) != 0) {
		perror("ip: getifaddrs");
		return 1;
	}
	struct if_nameindex *ni = if_nameindex();
	int found = 0;
	for (struct if_nameindex *i = ni; i && i->if_index; i++) {
		if (only && strcmp(only, i->if_name))
			continue;
		unsigned flags = 0;
		for (struct ifaddrs *a = all; a; a = a->ifa_next)
			if (!strcmp(a->ifa_name, i->if_name)) {
				flags = a->ifa_flags;
				break;
			}
		found = 1;
		if (brief && addrs) {
			char st[8], line[512] = "", b[INET6_ADDRSTRLEN];
			snprintf(st, sizeof(st), "%s", (flags & IFF_LOOPBACK) ? "UNKNOWN" : (flags & IFF_RUNNING) ? "UP" : "DOWN");
			for (struct ifaddrs *a = all; a; a = a->ifa_next) {
				if (strcmp(a->ifa_name, i->if_name) || !a->ifa_addr) continue;
				int f = a->ifa_addr->sa_family;
				if ((f != AF_INET && f != AF_INET6) || (fam != AF_UNSPEC && f != fam)) continue;
				char one[80];
				snprintf(one, sizeof(one), "%s/%d ", addr_str(a->ifa_addr, b, sizeof(b)), prefixlen_af(a->ifa_netmask, f));
				strlcat(line, one, sizeof(line));
			}
			printf("%-16s %-14s %s\n", i->if_name, st, line);
			continue;
		}
		link_line(all, i->if_name, i->if_index, flags);
		if (!addrs || brief)
			continue;
		for (struct ifaddrs *a = all; a; a = a->ifa_next) {
			if (strcmp(a->ifa_name, i->if_name) || !a->ifa_addr)
				continue;
			int f = a->ifa_addr->sa_family;
			if ((f != AF_INET && f != AF_INET6) || (fam != AF_UNSPEC && f != fam))
				continue;
			char b[INET6_ADDRSTRLEN], bc[INET6_ADDRSTRLEN];
			const char *scope = "global";
			if (f == AF_INET6) {
				const struct in6_addr *x = &((const struct sockaddr_in6 *)a->ifa_addr)->sin6_addr;
				if (IN6_IS_ADDR_LINKLOCAL(x)) scope = "link";
				else if (IN6_IS_ADDR_LOOPBACK(x)) scope = "host";
			} else if (flags & IFF_LOOPBACK) {
				scope = "host";
			}
			printf("    %s %s/%d", f == AF_INET ? "inet" : "inet6", addr_str(a->ifa_addr, b, sizeof(b)),
			    prefixlen_af(a->ifa_netmask, f));
			if (f == AF_INET && (flags & IFF_BROADCAST) && a->ifa_broadaddr)
				printf(" brd %s", addr_str(a->ifa_broadaddr, bc, sizeof(bc)));
			printf(" scope %s %s\n", scope, i->if_name);
		}
	}
	if_freenameindex(ni);
	freeifaddrs(all);
	if (only && !found) {
		fprintf(stderr, "Device \"%s\" does not exist.\n", only);
		return 1;
	}
	return 0;
}

#define ROUNDUP(a) ((a) > 0 ? (1 + (((a) - 1) | (sizeof(uint32_t) - 1))) : sizeof(uint32_t))

static int
cmd_route(void)
{
	int mib[6] = { CTL_NET, PF_ROUTE, 0, fam == AF_UNSPEC ? 0 : fam, NET_RT_DUMP, 0 };
	size_t len;
	if (sysctl(mib, 6, NULL, &len, NULL, 0) < 0) {
		perror("ip: route sysctl");
		return 1;
	}
	char *buf = malloc(len);
	if (buf == NULL || sysctl(mib, 6, buf, &len, NULL, 0) < 0) {
		perror("ip: route sysctl");
		free(buf);
		return 1;
	}
	for (char *p = buf; p < buf + len;) {
		struct rt_msghdr *rtm = (struct rt_msghdr *)p;
		p += rtm->rtm_msglen;
		if (rtm->rtm_version != RTM_VERSION)
			continue;
		struct sockaddr *sa = (struct sockaddr *)(rtm + 1), *info[RTAX_MAX] = { 0 };
		for (int i = 0; i < RTAX_MAX; i++)
			if (rtm->rtm_addrs & (1 << i)) {
				info[i] = sa;
				sa = (struct sockaddr *)((char *)sa + ROUNDUP(sa->sa_len));
			}
		struct sockaddr *dst = info[RTAX_DST], *gw = info[RTAX_GATEWAY], *mask = info[RTAX_NETMASK];
		if (dst == NULL || (dst->sa_family != AF_INET && dst->sa_family != AF_INET6))
			continue;
		if (rtm->rtm_flags & (RTF_WASCLONED | RTF_LLINFO))
			continue;
		char d[INET6_ADDRSTRLEN], g[INET6_ADDRSTRLEN], ifn[IF_NAMESIZE] = "";
		if_indextoname(rtm->rtm_index, ifn);
		addr_str(dst, d, sizeof(d));
		int plen = (rtm->rtm_flags & RTF_HOST) ? (dst->sa_family == AF_INET ? 32 : 128) :
		    (mask != NULL ? prefixlen_af(mask, dst->sa_family) : (dst->sa_family == AF_INET ? 32 : 128));
		int is_default = plen == 0 && (!strcmp(d, "0.0.0.0") || !strcmp(d, "::"));
		if (is_default)
			printf("default");
		else if ((rtm->rtm_flags & RTF_HOST))
			printf("%s", d);
		else
			printf("%s/%d", d, plen);
		if (gw != NULL && (gw->sa_family == AF_INET || gw->sa_family == AF_INET6) && (rtm->rtm_flags & RTF_GATEWAY))
			printf(" via %s", addr_str(gw, g, sizeof(g)));
		if (ifn[0])
			printf(" dev %s", ifn);
		/* Linux labels: routes through a gateway are static, the rest belong to the interface */
		if (rtm->rtm_flags & RTF_GATEWAY)
			printf(" proto static");
		else if (!is_default)
			printf(" proto kernel scope link");
		putchar('\n');
	}
	free(buf);
	return 0;
}

static int
prefix(const char *word, const char *full)
{
	return word[0] && !strncmp(word, full, strlen(word));
}

int
main(int argc, char **argv)
{
	int i = 1;
	for (; i < argc && argv[i][0] == '-'; i++) {
		if (!strcmp(argv[i], "-4")) fam = AF_INET;
		else if (!strcmp(argv[i], "-6")) fam = AF_INET6;
		else if (!strcmp(argv[i], "-br") || !strcmp(argv[i], "-brief")) brief = 1;
		else if (!strcmp(argv[i], "-h") || !strcmp(argv[i], "-help")) usage();
		else usage();
	}
	if (i >= argc)
		usage();
	const char *obj = argv[i++];
	const char *dev = NULL;
	if (i < argc && (prefix(argv[i], "show") || prefix(argv[i], "list")))
		i++;
	else if (i < argc && argv[i][0] != 'd') {
		fprintf(stderr, "ip: only show is supported, PureDarwin's ip is read-only, use ifconfig or route\n");
		return 2;
	}
	if (i < argc && !strcmp(argv[i], "dev"))
		i++;
	if (i < argc)
		dev = argv[i];
	if (prefix(obj, "address") || !strcmp(obj, "a"))
		return cmd_addr_link(1, dev);
	if (prefix(obj, "link"))
		return cmd_addr_link(0, dev);
	if (prefix(obj, "route") || !strcmp(obj, "r"))
		return cmd_route();
	usage();
	return 2;
}
