// MetricKit.h - a metric manager that never delivers payloads
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import <Foundation/Foundation.h>

@interface MXDiagnostic : NSObject
@end
@interface MXCrashDiagnostic : MXDiagnostic
@end
@interface MXHangDiagnostic : MXDiagnostic
@end
@interface MXCPUExceptionDiagnostic : MXDiagnostic
@end
@interface MXDiskWriteExceptionDiagnostic : MXDiagnostic
@end

@interface MXMetricManager : NSObject
@property (class, readonly, strong) MXMetricManager *sharedManager;
@property (readonly) NSArray *pastPayloads;
@property (readonly) NSArray *pastDiagnosticPayloads;
- (void)addSubscriber:(id)subscriber;
- (void)removeSubscriber:(id)subscriber;
@end
