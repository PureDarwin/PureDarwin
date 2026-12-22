// apfs_fsctl.h - mtree asks APFS for the ids of resource forks and for purgeable flags. The requests are not public,
// so each gets the answer of a volume that is not APFS, ENOTTY
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#pragma once
#include <errno.h>
#include <stdint.h>

struct xdstream_obj_id {
    char *xdi_name;
    uint64_t xdi_xdtream_obj_id;
};

#define APFS_PURGEABLE_FLAGS_MASK 0
#define fsctl(path, request, data, options) ((void)(path), (void)(data), errno = ENOTTY, -1)
