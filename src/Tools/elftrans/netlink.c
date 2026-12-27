// netlink.c - NETLINK_ROUTE for Linux programs: links, addresses and routes as Darwin has them, and their changes
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
//
// The guest has one end of a datagram socket pair. What it sends is answered here at once, into the other end, so
// waiting, polling and peeking are the kernel's. Nothing can be changed through it: that is EOPNOTSUPP.
//
// NETLINK_KOBJECT_UEVENT is only a socket, no events are ever reported, like on a Linux without udev and hotplug.
// To be looked at again once elftrans offers /dev/input or real disk events: a program that has this socket no longer
// watches those directories itself.

#define _DARWIN_C_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <net/if_dl.h>
#include <net/if_types.h>
#include <net/route.h>
#include <netinet/in.h>
#include <pthread.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/sysctl.h>
#include <unistd.h>
#include "elftrans.h"

#define LINUX_AF_NETLINK 16
#define LINUX_AF_INET6 10

enum { NLMSG_ERROR = 2, NLMSG_DONE = 3 };
enum { NLM_REQUEST = 1, NLM_MULTI = 2, NLM_ACK = 4, NLM_ROOT = 0x100, NLM_MATCH = 0x200 };
enum { NEWLINK = 16, DELLINK, GETLINK, NEWADDR = 20, DELADDR, GETADDR, NEWROUTE = 24, DELROUTE, GETROUTE };
// the multicast groups there are changes for, as the bits bind takes
enum { GROUP_LINK = 1, GROUP_ADDR4 = 0x10, GROUP_ROUTE4 = 0x40, GROUP_ADDR6 = 0x100, GROUP_ROUTE6 = 0x400 };

typedef struct {
    uint32_t length;
    uint16_t type, flags;
    uint32_t seq, pid;
} NlHeader;

typedef struct Netlink {
    // the end elftrans writes to
    int out, protocol;
    uint32_t pid, groups;
    struct Netlink *next;
} Netlink;

// messages on their way out, a datagram at a time: 4096 bytes is what the smallest readers have room for
typedef struct {
    int fd;
    uint32_t seq, pid;
    uint16_t flags;
    size_t used, start;
    // room for one message over
    uint8_t bytes[8192] __attribute__((aligned(4)));
} Out;

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
// the NETLINK_ROUTE ones
static Netlink *sockets;
static uint32_t next_pid;
static int watching;

static void
out_flush(Out *o)
{
    // a reader that does not keep up loses messages, as on Linux
    if (o->used)
        send(o->fd, o->bytes, o->used, 0);
    o->used = 0;
}

static void
out_begin(Out *o, int type, const void *body, size_t size)
{
    NlHeader head = { 0, (uint16_t)type, o->flags, o->seq, o->pid };

    o->start = o->used;
    memcpy(o->bytes + o->used, &head, sizeof(head));
    memcpy(o->bytes + o->used + sizeof(head), body, size);
    o->used += sizeof(head) + ((size + 3) & ~(size_t)3);
}

static void
out_attribute(Out *o, int type, const void *data, size_t size)
{
    uint16_t head[2] = { (uint16_t)(size + 4), (uint16_t)type };
    size_t whole = (size + 4 + 3) & ~(size_t)3;

    if (o->used + whole > sizeof(o->bytes))
        return;
    memset(o->bytes + o->used, 0, whole);
    memcpy(o->bytes + o->used, head, sizeof(head));
    memcpy(o->bytes + o->used + 4, data, size);
    o->used += whole;
}

static void
out_u32(Out *o, int type, uint32_t value)
{
    out_attribute(o, type, &value, sizeof(value));
}

static void
out_end(Out *o)
{
    uint32_t length = (uint32_t)(o->used - o->start);

    memcpy(o->bytes + o->start, &length, sizeof(length));
    if (o->used <= 4096)
        return;
    // it does not fit with the ones before it
    size_t used = o->used, start = o->start;
    o->used = start;
    out_flush(o);
    memmove(o->bytes, o->bytes + start, used - start);
    o->used = used - start;
}

static void
out_error(Out *o, int error, const NlHeader *request)
{
    struct { int32_t error; NlHeader request; } body = { -error, *request };
    uint16_t flags = o->flags;

    o->flags = 0;
    out_begin(o, NLMSG_ERROR, &body, sizeof(body));
    out_end(o);
    o->flags = flags;
}

static uint32_t
linux_flags(unsigned flags)
{
    // the low ones up to IFF_POINTOPOINT and RUNNING, NOARP, PROMISC and ALLMULTI have the same numbers
    return (flags & 0x3df) | (flags & IFF_MULTICAST ? 0x1000 : 0) | (flags & IFF_RUNNING ? 0x10000 : 0);
}

static void
put_link(Out *o, int type, const struct ifaddrs *a)
{
    const struct sockaddr_dl *dl = (const struct sockaddr_dl *)(const void *)a->ifa_addr;
    const struct if_data *d = a->ifa_data;
    int loopback = (a->ifa_flags & IFF_LOOPBACK) != 0, ether = dl->sdl_type == IFT_ETHER && dl->sdl_alen == 6;
    struct { uint8_t family, pad; uint16_t type; int32_t index; uint32_t flags, change; } body = {
        0, 0, loopback ? 772 : ether ? 1 : 65534, dl->sdl_index, linux_flags(a->ifa_flags), 0 };
    static const uint8_t zeros[6], ones[6] = { 255, 255, 255, 255, 255, 255 };
    // unknown, down or up
    uint8_t state = loopback ? 0 : a->ifa_flags & IFF_RUNNING ? 6 : 2, mode = 0;

    out_begin(o, type, &body, sizeof(body));
    out_attribute(o, 3, a->ifa_name, strlen(a->ifa_name) + 1);
    out_u32(o, 13, 1000);
    out_attribute(o, 16, &state, 1);
    out_attribute(o, 17, &mode, 1);
    if (d) {
        // rtnl_link_stats64: packets, bytes, errors and drops both ways, multicast and collisions, then details
        uint64_t s[24] = { d->ifi_ipackets, d->ifi_opackets, d->ifi_ibytes, d->ifi_obytes, d->ifi_ierrors, d->ifi_oerrors,
            d->ifi_iqdrops, 0, d->ifi_imcasts, d->ifi_collisions };
        uint32_t narrow[24];

        for (int i = 0; i < 24; i++)
            narrow[i] = (uint32_t)s[i];
        out_u32(o, 4, d->ifi_mtu);
        out_attribute(o, 7, narrow, sizeof(narrow));
        out_attribute(o, 23, s, sizeof(s));
    }
    if (ether || loopback) {
        out_attribute(o, 1, ether ? (const uint8_t *)LLADDR(dl) : zeros, 6);
        out_attribute(o, 2, ether ? ones : zeros, 6);
    }
    out_end(o);
}

// the bytes of an address, with the interface number Darwin keeps inside link-local ones taken out
static size_t
address_bytes(const struct sockaddr *sa, uint8_t *out)
{
    if (sa->sa_family == AF_INET) {
        memcpy(out, &((const struct sockaddr_in *)(const void *)sa)->sin_addr, 4);
        return 4;
    }
    memcpy(out, &((const struct sockaddr_in6 *)(const void *)sa)->sin6_addr, 16);
    if ((out[0] == 0xfe && (out[1] & 0xc0) == 0x80) || (out[0] == 0xff && (out[1] & 0xf) == 2))
        out[2] = out[3] = 0;
    return 16;
}

// how many bits a mask has. One from the routing table may be cut short, and its family left out
static int
mask_bits(const struct sockaddr *mask, int family)
{
    size_t at = family == AF_INET ? 4 : 8, size = family == AF_INET ? 4 : 16;
    const uint8_t *in = (const uint8_t *)mask;
    int bits = 0;

    for (size_t i = at; i < at + size && i < mask->sa_len; i++)
        bits += __builtin_popcount(in[i]);
    return bits;
}

static void
put_address(Out *o, int type, int index, const char *name, unsigned flags, const struct sockaddr *local,
    const struct sockaddr *mask, const struct sockaddr *other)
{
    int family = local->sa_family;
    uint8_t bytes[16], peer[16];
    size_t size = address_bytes(local, bytes);
    int narrow = family == AF_INET ? (bytes[0] == 127 ? 254 : 0) :
        bytes[0] == 0xfe && (bytes[1] & 0xc0) == 0x80 ? 253 : bytes[0] == 0 && bytes[15] == 1 && !bytes[1] ? 254 : 0;
    // IFA_F_PERMANENT, and never out of date
    struct { uint8_t family, prefix, flags, scope; uint32_t index; } body = { family == AF_INET ? 2 : LINUX_AF_INET6,
        (uint8_t)(mask ? mask_bits(mask, family) : (int)size * 8), 0x80, (uint8_t)narrow, (uint32_t)index };
    uint32_t times[4] = { UINT32_MAX, UINT32_MAX, 0, 0 };

    out_begin(o, type, &body, sizeof(body));
    if (other && other->sa_family == family)
        address_bytes(other, peer);
    else
        other = NULL;
    // IFA_ADDRESS is the far end of a point-to-point link, IFA_LOCAL this one
    out_attribute(o, 1, other && (flags & IFF_POINTOPOINT) ? peer : bytes, size);
    if (family == AF_INET) {
        out_attribute(o, 2, bytes, size);
        if (other && (flags & IFF_BROADCAST))
            out_attribute(o, 4, peer, size);
        if (name)
            out_attribute(o, 3, name, strlen(name) + 1);
    }
    out_u32(o, 8, 0x80);
    out_attribute(o, 6, times, sizeof(times));
    out_end(o);
}

// one entry of the routing table, taken apart
typedef struct {
    int family, bits, index, local;
    const struct sockaddr *gateway;
    uint8_t to[16];
} Route;

static void
split_addresses(const void *from, const char *end, int which, const struct sockaddr **out)
{
    const char *p = from;

    memset(out, 0, RTAX_MAX * sizeof(*out));
    for (int i = 0; i < RTAX_MAX; i++) {
        const struct sockaddr *sa = (const struct sockaddr *)(const void *)p;

        if (!(which & (1 << i)))
            continue;
        if (p + 2 > end || p + sa->sa_len > end)
            return;
        out[i] = sa;
        p += sa->sa_len ? (sa->sa_len + 3) & ~3 : 4;
    }
}

static int
route_of(const struct rt_msghdr *m, const struct sockaddr **sa, Route *out)
{
    const struct sockaddr *to = sa[RTAX_DST];

    // neighbours, copies made for one peer, and what is not a unicast route have no place in the table here
    if (!to || (to->sa_family != AF_INET && to->sa_family != AF_INET6) || !(m->rtm_flags & RTF_UP) ||
        (m->rtm_flags & (RTF_LLINFO | RTF_WASCLONED | RTF_BROADCAST | RTF_MULTICAST)))
        return 0;
    memset(out, 0, sizeof(*out));
    out->family = to->sa_family, out->index = m->rtm_index, out->local = (m->rtm_flags & RTF_LOCAL) != 0;
    address_bytes(to, out->to);
    if (to->sa_family == AF_INET6 && out->to[0] == 0xff)
        return 0;
    out->bits = m->rtm_flags & RTF_HOST ? (to->sa_family == AF_INET ? 32 : 128) :
        sa[RTAX_NETMASK] ? mask_bits(sa[RTAX_NETMASK], to->sa_family) : 0;
    if (sa[RTAX_GATEWAY] && (m->rtm_flags & RTF_GATEWAY) && sa[RTAX_GATEWAY]->sa_family == to->sa_family)
        out->gateway = sa[RTAX_GATEWAY];
    return 1;
}

static void
put_route(Out *o, int type, const Route *route, const uint8_t *wanted, const uint8_t *source)
{
    size_t size = route->family == AF_INET ? 4 : 16;
    uint8_t bytes[16];
    uint32_t index = (uint32_t)route->index;
    // the main table or the local one, made by the kernel or at boot, RTN_UNICAST or RTN_LOCAL
    struct { uint8_t family, to, from, tos, table, protocol, scope, type; uint32_t flags; } body = {
        route->family == AF_INET ? 2 : LINUX_AF_INET6, (uint8_t)(wanted ? size * 8 : (size_t)route->bits), 0, 0,
        route->local ? 255 : 254, route->gateway ? 3 : 2, route->local ? 254 : route->gateway || size == 16 ? 0 : 253,
        route->local ? 2 : 1, wanted ? 0x200 : 0 };

    out_begin(o, type, &body, sizeof(body));
    out_u32(o, 15, body.table);
    if (body.to)
        out_attribute(o, 1, wanted ? wanted : route->to, size);
    if (route->gateway)
        out_attribute(o, 5, bytes, address_bytes(route->gateway, bytes));
    out_u32(o, 4, index);
    if (source)
        out_attribute(o, 7, source, size);
    out_end(o);
}

// every route of a family (0 for both), or with to the one a packet for it takes, 0 when there is none
static int
each_route(Out *o, int family, const uint8_t *to)
{
    int mib[6] = { CTL_NET, PF_ROUTE, 0, family, NET_RT_DUMP, 0 }, found = 0;
    char *table = NULL;
    size_t size = 0;
    Route best = {0};

    for (int i = 0; i < 5; i++) {
        if (sysctl(mib, 6, NULL, &size, NULL, 0))
            break;
        size += size / 4 + 1024;
        free(table);
        if (!(table = malloc(size)) || !sysctl(mib, 6, table, &size, NULL, 0))
            break;
        size = 0;
    }
    for (char *p = table, *end = table + size; table && p + sizeof(struct rt_msghdr) <= end;) {
        const struct rt_msghdr *m = (const struct rt_msghdr *)(const void *)p;
        const struct sockaddr *sa[RTAX_MAX];
        Route route;

        if (m->rtm_msglen < sizeof(*m) || p + m->rtm_msglen > end)
            break;
        split_addresses(m + 1, p + m->rtm_msglen, m->rtm_addrs, sa);
        p += m->rtm_msglen;
        if (!route_of(m, sa, &route))
            continue;
        if (!to) {
            put_route(o, NEWROUTE, &route, NULL, NULL);
            found = 1;
            continue;
        }
        int same = 0;
        while (same < route.bits && !((to[same / 8] ^ route.to[same / 8]) & (0x80 >> (same % 8))))
            same++;
        if (same == route.bits && (!found || route.bits > best.bits))
            best = route, found = 1;
    }
    if (to && found) {
        struct ifaddrs *all = NULL;
        uint8_t source[16];
        int have = 0;

        getifaddrs(&all);
        for (struct ifaddrs *a = all; a && !have; a = a->ifa_next)
            if (a->ifa_addr && a->ifa_addr->sa_family == family && (int)if_nametoindex(a->ifa_name) == best.index)
                have = address_bytes(a->ifa_addr, source) && (family == AF_INET || source[0] != 0xfe);
        freeifaddrs(all);
        put_route(o, NEWROUTE, &best, to, have ? source : NULL);
    }
    free(table);
    return found;
}

// links (index or name for one of them), or the addresses of a family. How many there were
static int
each_interface(Out *o, int addresses, int family, int index, const char *name)
{
    struct ifaddrs *all = NULL;
    int n = 0;

    if (getifaddrs(&all))
        return 0;
    for (struct ifaddrs *a = all; a; a = a->ifa_next) {
        if (!a->ifa_addr || (name && strcmp(name, a->ifa_name)))
            continue;
        int link = a->ifa_addr->sa_family == AF_LINK, own = (int)if_nametoindex(a->ifa_name);
        if (index && index != own)
            continue;
        if (!addresses && link) {
            put_link(o, NEWLINK, a);
            n++;
        } else if (addresses && (a->ifa_addr->sa_family == AF_INET || a->ifa_addr->sa_family == AF_INET6) &&
            (!family || family == a->ifa_addr->sa_family)) {
            put_address(o, NEWADDR, own, a->ifa_name, a->ifa_flags, a->ifa_addr, a->ifa_netmask, a->ifa_dstaddr);
            n++;
        }
    }
    freeifaddrs(all);
    return n;
}

static const uint8_t *
find_attribute(const uint8_t *p, const uint8_t *end, int type, size_t least, size_t *size)
{
    while (p + 4 <= end) {
        uint16_t head[2];

        memcpy(head, p, sizeof(head));
        if (head[0] < 4 || p + head[0] > end)
            return NULL;
        if ((head[1] & 0x3fff) == type && (size_t)head[0] - 4 >= least) {
            *size = (size_t)head[0] - 4;
            return p + 4;
        }
        p += (head[0] + 3) & ~3;
    }
    return NULL;
}

static int
answer(Out *o, const NlHeader *head, const uint8_t *body, const uint8_t *end)
{
    int dump = (head->flags & (NLM_ROOT | NLM_MATCH)) != 0, family = body < end ? body[0] : 0, index = 0;
    size_t size;

    if (head->type != GETLINK && head->type != GETADDR && head->type != GETROUTE)
        return EOPNOTSUPP;
    if (family && family != 2 && family != LINUX_AF_INET6 && head->type != GETLINK)
        return EOPNOTSUPP;
    family = family == 2 ? AF_INET : family == LINUX_AF_INET6 ? AF_INET6 : 0;
    if (dump) {
        int32_t zero = 0;

        o->flags = NLM_MULTI;
        if (head->type == GETROUTE)
            each_route(o, family, NULL);
        else
            each_interface(o, head->type == GETADDR, family, 0, NULL);
        // the end comes in a packet of its own, a reader that has found its route skips the rest of this one
        out_flush(o);
        out_begin(o, NLMSG_DONE, &zero, sizeof(zero));
        out_end(o);
        o->flags = 0;
        return -1;
    }
    if (head->type == GETLINK) {
        char name[64] = "";
        const uint8_t *given;

        if (end - body < 16)
            return EINVAL;
        memcpy(&index, body + 4, 4);
        if ((given = find_attribute(body + 16, end, 3, 1, &size)) && size < sizeof(name))
            memcpy(name, given, size);
        if (!index && !*name)
            return EINVAL;
        return each_interface(o, 0, 0, index, *name ? name : NULL) ? 0 : ENODEV;
    }
    if (head->type == GETROUTE) {
        const uint8_t *to;

        if (end - body < 12)
            return EINVAL;
        if (!family || !(to = find_attribute(body + 12, end, 1, family == AF_INET ? 4 : 16, &size)))
            return EINVAL;
        return each_route(o, family, to) ? 0 : ENETUNREACH;
    }
    return EOPNOTSUPP;
}

// takes what the guest sent and puts the answers into its queue
long
netlink_send(void *state, const struct iovec *iov, int count)
{
    Netlink *s = state;
    size_t size = 0, at = 0;
    uint8_t *in;
    Out *o;

    if (count < 0 || count > 1024)
        return -90;
    for (int i = 0; i < count; i++)
        size += iov[i].iov_len;
    if (s->protocol == NETLINK_UEVENT)
        return (long)size;
    if (size > 65536)
        return -90;
    if (!(in = malloc(size + 1)))
        return -12;
    if (!(o = calloc(1, sizeof(*o)))) {
        free(in);
        return -12;
    }
    for (int i = 0; i < count; i++) {
        memcpy(in + at, iov[i].iov_base, iov[i].iov_len);
        at += iov[i].iov_len;
    }
    netlink_bind(s, 0, s->groups);
    o->fd = s->out;
    for (at = 0; at + sizeof(NlHeader) <= size;) {
        NlHeader head;

        memcpy(&head, in + at, sizeof(head));
        if (head.length < sizeof(head) || head.length > size - at)
            break;
        o->seq = head.seq, o->pid = s->pid;
        // types below 16 are for the protocol itself, nothing answers them
        if ((head.flags & NLM_REQUEST) && head.type >= 16) {
            int error = answer(o, &head, in + at + sizeof(head), in + at + head.length);

            if (error > 0 || (!error && (head.flags & NLM_ACK)))
                out_error(o, error ? (int)linux_error(error) : 0, &head);
        }
        at += (head.length + 3) & ~3u;
    }
    out_flush(o);
    free(o);
    free(in);
    return (long)size;
}

// a change in the kernel's routing socket, for the sockets whose groups ask for it
static void
announce(const char *message)
{
    const struct rt_msghdr *m = (const struct rt_msghdr *)(const void *)message;
    const char *end = message + m->rtm_msglen;
    const struct sockaddr *sa[RTAX_MAX];
    Out *o = calloc(1, sizeof(*o));
    uint32_t group = 0;
    char name[IFNAMSIZ];

    if (!o)
        return;
    if (m->rtm_type == RTM_IFINFO) {
        const struct if_msghdr *i = (const struct if_msghdr *)(const void *)message;

        group = each_interface(o, 0, 0, i->ifm_index, NULL) ? GROUP_LINK : 0;
    } else if (m->rtm_type == RTM_NEWADDR || m->rtm_type == RTM_DELADDR) {
        const struct ifa_msghdr *a = (const struct ifa_msghdr *)(const void *)message;
        const struct sockaddr *local;

        split_addresses(a + 1, end, a->ifam_addrs, sa);
        local = sa[RTAX_IFA];
        if (local && (local->sa_family == AF_INET || local->sa_family == AF_INET6)) {
            put_address(o, m->rtm_type == RTM_NEWADDR ? NEWADDR : DELADDR, a->ifam_index, if_indextoname(a->ifam_index, name),
                sa[RTAX_BRD] ? IFF_BROADCAST : 0, local, sa[RTAX_NETMASK], sa[RTAX_BRD]);
            group = local->sa_family == AF_INET ? GROUP_ADDR4 : GROUP_ADDR6;
        }
    } else if ((m->rtm_type == RTM_ADD || m->rtm_type == RTM_DELETE) && !m->rtm_errno) {
        struct rt_msghdr up = *m;
        Route route;

        // one that is gone is not up any more
        up.rtm_flags |= RTF_UP;
        split_addresses(m + 1, end, m->rtm_addrs, sa);
        if (route_of(&up, sa, &route)) {
            put_route(o, m->rtm_type == RTM_ADD ? NEWROUTE : DELROUTE, &route, NULL, NULL);
            group = route.family == AF_INET ? GROUP_ROUTE4 : GROUP_ROUTE6;
        }
    }
    pthread_mutex_lock(&lock);
    for (Netlink *s = sockets; s && group && o->used; s = s->next)
        if (s->groups & group)
            send(s->out, o->bytes, o->used, 0);
    pthread_mutex_unlock(&lock);
    free(o);
}

static void *
watch_thread(void *arg)
{
    int fd = (int)(intptr_t)arg;
    char message[2048] __attribute__((aligned(8)));
    sigset_t all;

    sigfillset(&all);
    pthread_sigmask(SIG_SETMASK, &all, NULL);
    for (;;) {
        ssize_t n = recv(fd, message, sizeof(message), 0);

        // the short head all of them share
        if (n >= 4 && ((struct rt_msghdr *)(void *)message)->rtm_msglen <= n &&
            ((struct rt_msghdr *)(void *)message)->rtm_msglen >= sizeof(struct ifa_msghdr))
            announce(message);
        else if (n < 0 && errno != EINTR && errno != ENOBUFS)
            return NULL;
    }
}

// lock held
static void
watch(void)
{
    pthread_t t;
    int fd;

    if (watching || (fd = socket(PF_ROUTE, SOCK_RAW, 0)) < 0)
        return;
    fd = fds_hide(fd);
    fcntl(fd, F_SETFD, FD_CLOEXEC);
    if (pthread_create(&t, NULL, watch_thread, (void *)(intptr_t)fd)) {
        close(fd);
        return;
    }
    pthread_detach(t);
    watching = 1;
}

void *
netlink_new(int out, int protocol)
{
    Netlink *s = calloc(1, sizeof(*s));

    if (!s)
        return NULL;
    s->out = out, s->protocol = protocol;
    // its groups have the numbers of others here
    if (protocol == NETLINK_UEVENT)
        return s;
    pthread_mutex_lock(&lock);
    s->next = sockets, sockets = s;
    pthread_mutex_unlock(&lock);
    return s;
}

void
netlink_free(void *state)
{
    pthread_mutex_lock(&lock);
    for (Netlink **link = &sockets; *link; link = &(*link)->next)
        if (*link == state) {
            *link = (*link)->next;
            break;
        }
    pthread_mutex_unlock(&lock);
    free(state);
}

// gives the socket its number, the process's for the first one that does not choose, and its groups
void
netlink_bind(void *state, uint32_t pid, uint32_t groups)
{
    Netlink *s = state;

    pthread_mutex_lock(&lock);
    if (pid)
        s->pid = pid;
    else if (!s->pid)
        s->pid = next_pid++ ? 0x80000000u + next_pid : (uint32_t)getpid();
    s->groups = groups;
    if (groups && s->protocol != NETLINK_UEVENT)
        watch();
    pthread_mutex_unlock(&lock);
}

// SOL_NETLINK options: membership of a group by its number. The others are news to a Linux of some years ago
long
netlink_option(void *state, int option, const void *value, size_t size)
{
    Netlink *s = state;
    uint32_t group;

    if (option == 5 || option == 11)
        return 0;
    if (option != 1 && option != 2)
        return -92;
    if (size < 4)
        return -22;
    memcpy(&group, value, 4);
    if (!group || group > 32)
        return -22;
    netlink_bind(s, 0, option == 1 ? s->groups | 1u << (group - 1) : s->groups & ~(1u << (group - 1)));
    return 0;
}

int
netlink_protocol(void *state)
{
    return ((Netlink *)state)->protocol;
}

// whether a program may send to this address: uevents only to the kernel, the groups are udev's
long
netlink_destination(void *state, const void *address, uint32_t length)
{
    uint32_t name[3];

    if (netlink_protocol(state) != NETLINK_UEVENT || !address || length < sizeof(name))
        return 0;
    memcpy(name, address, sizeof(name));
    return name[1] || name[2] ? -1 : 0;
}

// the socket's own address, or the kernel's (state NULL), which every message comes from
void
netlink_name(void *state, void *out, uint32_t *length)
{
    Netlink *s = state;
    struct { uint16_t family, pad; uint32_t pid, groups; } name = { LINUX_AF_NETLINK, 0, s ? s->pid : 0, s ? s->groups : 0 };

    if (out)
        memcpy(out, &name, *length < sizeof(name) ? *length : sizeof(name));
    *length = sizeof(name);
}

void
netlink_fork_child(void)
{
    int wanted = 0;

    pthread_mutex_init(&lock, NULL);
    watching = 0;
    for (Netlink *s = sockets; s; s = s->next)
        wanted |= s->groups != 0;
    if (wanted)
        watch();
}
