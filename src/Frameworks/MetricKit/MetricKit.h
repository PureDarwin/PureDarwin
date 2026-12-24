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

// what a system that collects reports would deliver, the lists are nil when a kind did not occur
@interface MXDiagnosticPayload : NSObject
@property (readonly, copy) NSArray *cpuExceptionDiagnostics;
@property (readonly, copy) NSArray *diskWriteExceptionDiagnostics;
@property (readonly, copy) NSArray *hangDiagnostics;
@property (readonly, copy) NSArray *appLaunchDiagnostics;
@property (readonly, copy) NSArray *crashDiagnostics;
@property (readonly, strong) NSDate *timeStampBegin;
@property (readonly, strong) NSDate *timeStampEnd;
- (NSData *)JSONRepresentation;
- (NSDictionary *)dictionaryRepresentation;
@end

@interface MXMetricManager : NSObject
@property (class, readonly, strong) MXMetricManager *sharedManager;
@property (readonly) NSArray *pastPayloads;
@property (readonly) NSArray *pastDiagnosticPayloads;
- (void)addSubscriber:(id)subscriber;
- (void)removeSubscriber:(id)subscriber;
@end
