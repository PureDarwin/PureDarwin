// bindresvport.c - bind a socket to a free privileged port, for rresvport and rcmd
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

// the kernel picks the port when IP_PORTRANGE is LOW, which hands out 600 to 1023 as on macOS

#include "libinfo_common.h"

#include <sys/types.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <errno.h>
#include <string.h>
#include <unistd.h>

LIBINFO_EXPORT
int
bindresvport_sa(int sd, struct sockaddr *sa)
{
	struct sockaddr_storage local;
	socklen_t salen;
	int family, level, optname, old, low, error, saved;
	socklen_t oldlen;
	in_port_t *portp;

	if (sa == NULL) {
		memset(&local, 0, sizeof(local));
		sa = (struct sockaddr *)&local;
		salen = sizeof(local);
		if (getsockname(sd, sa, &salen) < 0)
			return -1;
		family = sa->sa_family;
		memset(&local, 0, sizeof(local));
		sa->sa_family = family;
	} else
		family = sa->sa_family;

	switch (family) {
	case AF_INET:
		salen = sizeof(struct sockaddr_in);
		portp = &((struct sockaddr_in *)sa)->sin_port;
		level = IPPROTO_IP;
		optname = IP_PORTRANGE;
		low = IP_PORTRANGE_LOW;
		break;
	case AF_INET6:
		salen = sizeof(struct sockaddr_in6);
		portp = &((struct sockaddr_in6 *)sa)->sin6_port;
		level = IPPROTO_IPV6;
		optname = IPV6_PORTRANGE;
		low = IPV6_PORTRANGE_LOW;
		break;
	default:
		errno = EPFNOSUPPORT;
		return -1;
	}
	sa->sa_family = family;
	sa->sa_len = salen;

	// a caller asking for a port of its own gets a plain bind
	if (*portp != 0)
		return bind(sd, sa, salen);

	oldlen = sizeof(old);
	if (getsockopt(sd, level, optname, &old, &oldlen) < 0)
		return -1;
	if (setsockopt(sd, level, optname, &low, sizeof(low)) < 0)
		return -1;
	error = bind(sd, sa, salen);
	saved = errno;
	(void)setsockopt(sd, level, optname, &old, sizeof(old));
	if (error == 0 && sa != (struct sockaddr *)&local) {
		// hand the chosen port back the way rresvport_af reads it
		socklen_t len = salen;
		(void)getsockname(sd, sa, &len);
	}
	errno = saved;
	return error;
}

LIBINFO_EXPORT
int
bindresvport(int sd, struct sockaddr_in *sin)
{
	struct sockaddr_in local;

	if (sin == NULL) {
		memset(&local, 0, sizeof(local));
		local.sin_family = AF_INET;
		sin = &local;
	}
	return bindresvport_sa(sd, (struct sockaddr *)sin);
}
