// SC7180.h - the lenovo duet 3 and acer chromebook 513 (qualcomm sc7180): the sc8280xp configuration plus
// start-up checkpoints in xnu-loader's DRAM ring, the only console these boards have without a debug cable
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause OR MIT
#ifndef _PEXPERT_ARM_SC7180_H
#define _PEXPERT_ARM_SC7180_H

#include <pexpert/arm64/SC8280XP.h>

// the ring's physical base, the firmware's ramoops region the loader was built with (no suffix: start.s uses it).
// start.s and arm_init append one byte per checkpoint to each copy until pe_serial.c's ram log console takes over
#define PD_EARLY_RAMLOG_PHYS      0xffec7000
// define this to send EL1 faults to start.s's dump, written into the same ring, before xnu has a console. Off now that
// the console works: it also stops on the faults xnu takes and handles, such as the first touch of pageable kmem
// #define PD_EARLY_FAULT_CATCH

#endif /* ! _PEXPERT_ARM_SC7180_H */
