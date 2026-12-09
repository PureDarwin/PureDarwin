// ignition.h - boot volume setup PID 1 runs before it starts any job
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#ifndef IGNITION_H
#define IGNITION_H

// Returns 0, or the number of steps that failed. Failures are logged and the
// boot goes on, a missing step is better than no PID 1.
int ignition_boot(void);

#endif
