// procnet.c - /proc/net/{tcp,tcp6,udp,udp6,unix} from the kernel's socket lists, and the inode number of a socket
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
//
// Linux programs find the owner of a connection by its inode: /proc/net/tcp gives one for each socket and
// /proc/PID/fd links to socket:[inode]. Darwin's socket lists and its descriptor information carry the same handle
// for a socket, so the inode is made from that.

#define _DARWIN_C_SOURCE
#include <errno.h>
#include <libproc.h>
#include <netinet/in.h>
#include <netinet/in_pcb.h>
#include <netinet/ip_var.h>
#include <netinet/tcp.h>
#include <netinet/tcp_timer.h>
#include <netinet/tcp_var.h>
#include <netinet/tcp_fsm.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/socketvar.h>
#include <sys/sysctl.h>
#include <sys/un.h>
#include <unistd.h>

#include "elftrans.h"

// a record of net.local.*.pcblist64, which the SDK does not declare
#pragma pack(4)
typedef struct {
    uint32_t length;
    uint64_t pcb, link[2], socket, vnode, ino, conn, refs, reflink[2];
    int cc, mbcnt;
    uint64_t gencnt;
    int flags;
    union {
        struct sockaddr_un un;
        char room[256];
    } addr, peer;
    struct xsocket64 so;
} UnixRecord;
#pragma pack()

// 32 bits, as ss and others read no more
static uint32_t
inode_of(uint64_t handle)
{
    uint32_t n = (uint32_t)(handle ^ handle >> 32);
    return n ? n : 1;
}

uint32_t
procnet_inode(int fd)
{
    struct socket_fdinfo info;

    if (proc_pidfdinfo(getpid(), fd, PROC_PIDFDSOCKETINFO, &info, sizeof(info)) != (int)sizeof(info))
        return 0;
    return inode_of(info.psi.soi_so);
}

static char *
pcb_list(const char *name, size_t *size)
{
    char *list = NULL;

    // the list may grow between the two calls
    for (int i = 0; i < 8; i++) {
        size_t n = 0;

        if (sysctlbyname(name, NULL, &n, NULL, 0) || !n)
            break;
        n += n / 4 + 4096;
        free(list);
        if (!(list = malloc(n)))
            return NULL;
        if (!sysctlbyname(name, list, &n, NULL, 0)) {
            *size = n;
            return list;
        }
        if (errno != ENOMEM)
            break;
    }
    free(list);
    return NULL;
}

// the next record after p, each starts with its length. The list begins and ends with a short header
static const char *
next_record(const char *list, size_t size, const char *p, size_t record)
{
    uint32_t n;

    if (!p)
        p = list;
    if ((size_t)(p - list) + sizeof(n) > size)
        return NULL;
    memcpy(&n, p, sizeof(n));
    p += n;
    if (!n || (size_t)(p - list) + record > size)
        return NULL;
    memcpy(&n, p, sizeof(n));
    return n < record ? NULL : p;
}

static void
put_address(FILE *out, const struct xinpcb64 *pcb, int local, int six)
{
    uint16_t port = ntohs(local ? pcb->inp_lport : pcb->inp_fport);
    uint32_t w[4];

    if (six) {
        memcpy(w, local ? &pcb->inp_dependladdr.inp6_local : &pcb->inp_dependfaddr.inp6_foreign, sizeof(w));
        // an IPv4 peer of an IPv6 socket is a mapped address on Linux
        if ((pcb->inp_vflag & (INP_IPV4 | INP_IPV6)) == INP_IPV4)
            w[0] = w[1] = 0, w[2] = htonl(0xffff);
        fprintf(out, "%08X%08X%08X%08X:%04X", w[0], w[1], w[2], w[3], port);
    } else {
        memcpy(w, local ? &pcb->inp_dependladdr.inp46_local.ia46_addr4 : &pcb->inp_dependfaddr.inp46_foreign.ia46_addr4, 4);
        fprintf(out, "%08X:%04X", w[0], port);
    }
}

static void
inet_line(FILE *out, int n, const struct xinpcb64 *pcb, int state, int six)
{
    const struct xsocket64 *so = &pcb->xi_socket;

    fprintf(out, "%4d: ", n);
    put_address(out, pcb, 1, six);
    fputc(' ', out);
    put_address(out, pcb, 0, six);
    fprintf(out, " %02X %08X:%08X 00:00000000 00000000 %5u        0 %u 1 0000000000000000\n", (unsigned)state,
        so->so_snd.sb_cc, so->so_rcv.sb_cc, so->so_uid, inode_of(so->xso_so));
}

static void
inet_list(FILE *out, int tcp, int six)
{
    // Darwin's TCP states by number, as Linux counts them
    static const unsigned char states[] = {
        [TCPS_CLOSED] = 7, [TCPS_LISTEN] = 10, [TCPS_SYN_SENT] = 2, [TCPS_SYN_RECEIVED] = 3, [TCPS_ESTABLISHED] = 1,
        [TCPS_CLOSE_WAIT] = 8, [TCPS_FIN_WAIT_1] = 4, [TCPS_CLOSING] = 11, [TCPS_LAST_ACK] = 9,
        [TCPS_FIN_WAIT_2] = 5, [TCPS_TIME_WAIT] = 6,
    };
    size_t size = 0, record = tcp ? sizeof(struct xtcpcb64) : sizeof(struct xinpcb64);
    char *list = pcb_list(tcp ? "net.inet.tcp.pcblist64" : "net.inet.udp.pcblist64", &size);
    int n = 0;

    fprintf(out, "  sl  local_address %s   st tx_queue rx_queue tr tm->when retrnsmt   uid  timeout inode\n",
        six ? "                        remote_address                     " : "rem_address");
    for (const char *p = NULL; list && (p = next_record(list, size, p, record));) {
        struct xtcpcb64 t;
        struct xinpcb64 u;
        int state;

        if (tcp) {
            memcpy(&t, p, sizeof(t));
            u = t.xt_inpcb;
            state = t.t_state >= 0 && t.t_state < (int)sizeof(states) ? states[t.t_state] : 7;
        } else {
            memcpy(&u, p, sizeof(u));
            state = u.inp_fport ? 1 : 7;
        }
        // a socket without a port is in no Linux table
        if (!u.inp_lport || (u.xi_socket.xso_family == AF_INET6) != six)
            continue;
        inet_line(out, n++, &u, state, six);
    }
    free(list);
}

static void
unix_list(FILE *out)
{
    static const char *const names[] = { "net.local.stream.pcblist64", "net.local.dgram.pcblist64" };

    fprintf(out, "Num       RefCount Protocol Flags    Type St Inode Path\n");
    for (int i = 0; i < 2; i++) {
        size_t size = 0;
        char *list = pcb_list(names[i], &size);

        for (const char *p = NULL; list && (p = next_record(list, size, p, sizeof(UnixRecord)));) {
            UnixRecord u;
            int listening, named;

            memcpy(&u, p, sizeof(u));
            listening = u.so.so_options & SO_ACCEPTCONN;
            named = u.addr.un.sun_family == AF_UNIX && u.addr.un.sun_path[0];
            fprintf(out, "%016llx: 00000002 00000000 %08X %04X %02X %5u%s%.*s\n",
                (unsigned long long)u.so.xso_so, listening ? 0x10000 : 0, i ? 2 : 1, u.conn ? 3 : 1,
                inode_of(u.so.xso_so), named ? " " : "", named ? (int)sizeof(u.addr.un.sun_path) : 0,
                u.addr.un.sun_path);
        }
        free(list);
    }
}

// the text of /proc/net/NAME, malloc'd
char *
procnet_text(const char *name)
{
    char *text = NULL;
    size_t n = 0;
    FILE *out = open_memstream(&text, &n);

    if (!out)
        return NULL;
    if (!strcmp(name, "unix"))
        unix_list(out);
    else
        inet_list(out, name[0] == 't', strchr(name, '6') != NULL);
    fclose(out);
    return text;
}
