// MetricKit.m - a metric manager that collects nothing, so subscribers are kept but never called
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import "MetricKit.h"

@implementation MXDiagnostic
@end
@implementation MXCrashDiagnostic
@end
@implementation MXHangDiagnostic
@end
@implementation MXCPUExceptionDiagnostic
@end
@implementation MXDiskWriteExceptionDiagnostic
@end

@implementation MXDiagnosticPayload
- (NSDictionary *)dictionaryRepresentation { return @{}; }
- (NSData *)JSONRepresentation { return [NSJSONSerialization dataWithJSONObject:[self dictionaryRepresentation] options:0 error:NULL]; }
@end

@implementation MXMetricManager
+ (MXMetricManager *)sharedManager
{
    static MXMetricManager *shared;
    static dispatch_once_t once;
    dispatch_once(&once, ^{ shared = [[MXMetricManager alloc] init]; });
    return shared;
}
- (NSArray *)pastPayloads { return @[]; }
- (NSArray *)pastDiagnosticPayloads { return @[]; }
- (void)addSubscriber:(id)subscriber { }
- (void)removeSubscriber:(id)subscriber { }
@end
