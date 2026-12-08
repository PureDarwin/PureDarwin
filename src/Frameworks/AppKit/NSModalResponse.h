// NSModalResponse.h - what a modal session, a sheet or an alert answers with
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import <Foundation/Foundation.h>

typedef NS_ENUM(NSInteger, NSModalResponse) {
    NSModalResponseStop = -1000,
    NSModalResponseAbort = -1001,
    NSModalResponseContinue = -1002,
    NSModalResponseOK = 1,
    NSModalResponseCancel = 0,
    NSAlertFirstButtonReturn NS_SWIFT_NAME(alertFirstButtonReturn) = 1000,
    NSAlertSecondButtonReturn NS_SWIFT_NAME(alertSecondButtonReturn) = 1001,
    NSAlertThirdButtonReturn NS_SWIFT_NAME(alertThirdButtonReturn) = 1002
} NS_SWIFT_NAME(NSApplication.ModalResponse);
