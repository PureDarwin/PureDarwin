// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// Guest pages are 4KB, and the runtime runs on a 4KB map
#pragma once
#undef PAGE_SIZE
#define PAGE_SIZE 4096
