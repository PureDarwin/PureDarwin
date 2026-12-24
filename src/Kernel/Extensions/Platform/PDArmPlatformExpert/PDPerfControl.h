// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MIT
#ifndef PD_PERFCONTROL_H
#define PD_PERFCONTROL_H

// registers the E/P placement policy when the topology has one E and one P cluster, otherwise does nothing.
// default_on_p sends default work to P too, for boards whose E cores are fast ones
void pd_perfcontrol_start(bool default_on_p);

#endif
