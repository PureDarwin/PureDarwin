// PDQcomEPSS.h - Qualcomm EPSS cpu frequency domains
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MIT

#ifndef PD_QCOM_EPSS_H
#define PD_QCOM_EPSS_H

// raises each frequency domain of a qcom,cpufreq-epss node to its highest level and logs the
// levels; does nothing without one. pdepss=0 leaves the firmware's levels, pdepss=2 only logs
void PDQcomEPSS_start(void);

#endif
