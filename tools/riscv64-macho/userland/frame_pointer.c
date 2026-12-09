// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// darwin keeps frame records in non-leaf functions, like arm64 darwin
int f(int x);
int leaf(int x) { return x * 3 + 1; }
int nonleaf(int x) { return f(x) + 1; }
