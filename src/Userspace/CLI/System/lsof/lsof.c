// SPDX-License-Identifier: MIT
// lsof: the processes holding TCP and UDP sockets, from libproc
// takes -i [PROTO][@HOST][:PORT], -F FIELDS, -n, -P and -p PID, prints the plain table or the -F field format

#include <arpa/inet.h>
#include <libproc.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/proc_info.h>
#include <sys/socket.h>
#include <unistd.h>

struct filter {
	int proto;      // 0 any, IPPROTO_TCP, IPPROTO_UDP
	int family;     // 0 any
	struct in6_addr addr6;
	struct in_addr addr4;
	int port;       // -1 any
};

static int match_addr(const struct filter *f, const struct in_sockinfo *in, int local)
{
	const struct in4in6_addr *a46 = local ? &in->insi_laddr.ina_46 : &in->insi_faddr.ina_46;
	const struct in6_addr *a6 = local ? &in->insi_laddr.ina_6 : &in->insi_faddr.ina_6;
	int port = ntohs((uint16_t)(local ? in->insi_lport : in->insi_fport));

	if (f->port >= 0 && port != f->port)
		return 0;
	if (f->family == AF_INET)
		return (in->insi_vflag & INI_IPV4) && a46->i46a_addr4.s_addr == f->addr4.s_addr;
	if (f->family == AF_INET6)
		return (in->insi_vflag & INI_IPV6) && !memcmp(a6, &f->addr6, sizeof(*a6));
	return 1;
}

static int match(const struct filter *f, const struct socket_fdinfo *si)
{
	const struct socket_info *s = &si->psi;
	if (s->soi_family != AF_INET && s->soi_family != AF_INET6)
		return 0;
	if (f->proto && s->soi_protocol != f->proto)
		return 0;
	const struct in_sockinfo *in = s->soi_kind == SOCKINFO_TCP ? &s->soi_proto.pri_tcp.tcpsi_ini : &s->soi_proto.pri_in;
	return match_addr(f, in, 1) || match_addr(f, in, 0);
}

static int parse_filter(const char *arg, struct filter *f)
{
	char buf[256], *host, *port;

	memset(f, 0, sizeof(*f));
	f->port = -1;
	snprintf(buf, sizeof(buf), "%s", arg);
	host = strchr(buf, '@');
	if (host)
		*host++ = 0;
	if (!strncasecmp(buf, "TCP", 3))
		f->proto = IPPROTO_TCP;
	else if (!strncasecmp(buf, "UDP", 3))
		f->proto = IPPROTO_UDP;
	char *rest = host ? host : buf + (f->proto ? 3 : 0);
	if (*rest == '[') {
		char *end = strchr(rest, ']');
		if (!end)
			return -1;
		*end = 0;
		if (inet_pton(AF_INET6, rest + 1, &f->addr6) != 1)
			return -1;
		f->family = AF_INET6;
		port = end + 1;
	} else {
		port = strrchr(rest, ':');
		if (port)
			*port = 0;
		if (host && *rest) {
			if (inet_pton(AF_INET, rest, &f->addr4) != 1)
				return -1;
			f->family = AF_INET;
		}
		if (port)
			*port = ':';
		else
			port = "";
	}
	if (*port == ':')
		f->port = atoi(port + 1);
	return 0;
}

int main(int argc, char **argv)
{
	struct filter f;
	const char *fields = NULL;
	int have_filter = 0, only_pid = 0, found = 0;

	memset(&f, 0, sizeof(f));
	f.port = -1;
	for (int i = 1; i < argc; i++) {
		const char *a = argv[i];
		if (!strcmp(a, "-i")) {
			have_filter = 1;
			if (i + 1 < argc && argv[i + 1][0] != '-' && parse_filter(argv[++i], &f) != 0) {
				fprintf(stderr, "lsof: unsupported address: %s\n", argv[i]);
				return 1;
			}
		} else if (!strncmp(a, "-i", 2)) {
			have_filter = 1;
			if (parse_filter(a + 2, &f) != 0) {
				fprintf(stderr, "lsof: unsupported address: %s\n", a + 2);
				return 1;
			}
		} else if (!strncmp(a, "-F", 2))
			fields = a[2] ? a + 2 : (i + 1 < argc && argv[i + 1][0] != '-' ? argv[++i] : "p");
		else if (!strcmp(a, "-p") && i + 1 < argc)
			only_pid = atoi(argv[++i]);
		else if (!strcmp(a, "-n") || !strcmp(a, "-P") || !strcmp(a, "-nP") || !strcmp(a, "-Pn"))
			continue;
		else {
			fprintf(stderr, "usage: lsof [-nP] [-F fields] [-p pid] -i [TCP|UDP][@host][:port]\n");
			return 1;
		}
	}
	if (!have_filter) {
		fprintf(stderr, "lsof: only -i is supported\n");
		return 1;
	}

	int n = proc_listpids(PROC_ALL_PIDS, 0, NULL, 0);
	pid_t *pids = calloc((size_t)n / sizeof(pid_t) + 64, sizeof(pid_t));
	n = proc_listpids(PROC_ALL_PIDS, 0, pids, (int)(((size_t)n / sizeof(pid_t) + 64) * sizeof(pid_t))) / (int)sizeof(pid_t);
	if (!fields)
		printf("COMMAND     PID   USER   FD   TYPE NODE NAME\n");
	for (int i = 0; i < n; i++) {
		pid_t pid = pids[i];
		if (pid <= 0 || (only_pid && pid != only_pid))
			continue;
		int sz = proc_pidinfo(pid, PROC_PIDLISTFDS, 0, NULL, 0);
		if (sz <= 0)
			continue;
		struct proc_fdinfo *fds = malloc((size_t)sz + 64 * sizeof(*fds));
		sz = proc_pidinfo(pid, PROC_PIDLISTFDS, 0, fds, sz + 64 * (int)sizeof(*fds));
		struct proc_bsdinfo bi;
		int have_bi = proc_pidinfo(pid, PROC_PIDTBSDINFO, 0, &bi, sizeof(bi)) == (int)sizeof(bi);
		int shown = 0;
		for (int j = 0; j < sz / (int)sizeof(*fds); j++) {
			struct socket_fdinfo si;
			if (fds[j].proc_fdtype != PROX_FDTYPE_SOCKET ||
			    proc_pidfdinfo(pid, fds[j].proc_fd, PROC_PIDFDSOCKETINFO, &si, sizeof(si)) != (int)sizeof(si) ||
			    !match(&f, &si))
				continue;
			found = 1;
			if (fields) {
				if (!shown) {
					printf("p%d\n", pid);
					for (const char *c = fields; *c; c++)
						if (*c == 'u')
							printf("u%u\n", have_bi ? bi.pbi_uid : 0);
						else if (*c == 'c')
							printf("c%s\n", have_bi ? bi.pbi_comm : "");
				}
				printf("f%d\n", fds[j].proc_fd);
			} else
				printf("%-9.9s %5d %6u %4d   %s %s\n", have_bi ? bi.pbi_comm : "?", pid, have_bi ? bi.pbi_uid : 0,
				       fds[j].proc_fd, si.psi.soi_family == AF_INET6 ? "IPv6" : "IPv4", si.psi.soi_protocol == IPPROTO_UDP ? "UDP" : "TCP");
			shown = 1;
		}
		free(fds);
	}
	free(pids);
	return found ? 0 : 1;
}
