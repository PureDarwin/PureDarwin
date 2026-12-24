// pd_domainname.c - getdomainname and setdomainname, the NIS domain name the kernel keeps
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include <errno.h>
#include <sys/param.h>
#include <sys/sysctl.h>
#include <unistd.h>

int
getdomainname(char *name, int namelen)
{
	int mib[2] = { CTL_KERN, KERN_NISDOMAINNAME };
	size_t len;

	if (namelen < 0) {
		errno = EINVAL;
		return -1;
	}
	len = (size_t)namelen;
	return sysctl(mib, 2, name, &len, NULL, 0);
}

int
setdomainname(const char *name, int namelen)
{
	int mib[2] = { CTL_KERN, KERN_NISDOMAINNAME };

	if (namelen < 0) {
		errno = EINVAL;
		return -1;
	}
	return sysctl(mib, 2, NULL, NULL, (void *)name, (size_t)namelen);
}
