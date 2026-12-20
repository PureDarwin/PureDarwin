// nofp.c - a dylib built without frame pointers that crashes a few calls deep
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
volatile int nofp_sink;

__attribute__((noinline)) static int
nofp_leaf(volatile int *p, int v)
{
	volatile int local[16];

	for (int i = 0; i < 16; i++)
		local[i] = v + i;

	*p = local[3];
	return local[5];
}

__attribute__((noinline)) int
nofp_middle(int depth, volatile int *p)
{
	volatile int local[8];

	local[0] = depth;
	if (depth > 0)
		return nofp_middle(depth - 1, p) + local[0];

	return nofp_leaf(p, local[0]) + 1;
}

int
nofp_entry(int depth, volatile int *p)
{
	int r = nofp_middle(depth, p);

	nofp_sink = r;
	return r;
}
