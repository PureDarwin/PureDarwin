// CATapDescription.m - the description of a process audio tap, kept as given; taps themselves can not be created here
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import <objc/NSObject.h>

@interface CATapDescription : NSObject {
    id _processes;
    BOOL _mono, _exclusive, _private;
}
@end

@implementation CATapDescription
- (instancetype)initStereoMixdownOfProcesses:(id)processes
{
    if ((self = [super init]))
        _processes = [processes retain];
    return self;
}
- (instancetype)initMonoMixdownOfProcesses:(id)processes
{
    if ((self = [self initStereoMixdownOfProcesses:processes]))
        _mono = YES;
    return self;
}
- (instancetype)initStereoGlobalTapButExcludeProcesses:(id)processes
{
    if ((self = [self initStereoMixdownOfProcesses:processes]))
        _exclusive = YES;
    return self;
}
- (instancetype)initMonoGlobalTapButExcludeProcesses:(id)processes
{
    if ((self = [self initStereoGlobalTapButExcludeProcesses:processes]))
        _mono = YES;
    return self;
}
- (void)dealloc
{
    [_processes release];
    [super dealloc];
}
- (id)processes { return _processes; }
- (BOOL)isMono { return _mono; }
- (BOOL)isExclusive { return _exclusive; }
- (BOOL)isPrivate { return _private; }
- (void)setPrivate:(BOOL)value { _private = value; }
- (void)setMuteBehavior:(long)behavior { }
- (void)setName:(id)name { }
- (id)UUID { return nil; }
@end
