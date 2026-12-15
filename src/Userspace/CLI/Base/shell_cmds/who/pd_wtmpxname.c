/* Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause */

/* PureDarwin keeps no wtmpx log yet, so an alternate log file is refused and who reports it */
int
wtmpxname(const char *file)
{
	(void)file;
	return 0;
}
