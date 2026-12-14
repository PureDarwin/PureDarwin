// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// prctl has no Darwin counterpart: every option FEXCore uses is advisory there.
#pragma once
#include <errno.h>
#include <linux/prctl.h>
static inline int prctl(int option, ...) {
  (void)option;
  errno = EINVAL;
  return -1;
}
