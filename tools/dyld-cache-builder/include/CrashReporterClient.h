// CrashReporterClient.h - no crash reporter on the Linux host
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#pragma once
#define CRSetCrashLogMessage(x)
#define CRSetCrashLogMessage2(x)
#define CRGetCrashLogMessage() ((const char *)0)
