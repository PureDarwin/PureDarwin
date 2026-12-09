// depobjc.m - an ObjC dependency that binds fine, pulled in only by a bundle that fails, as a system framework is
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
__attribute__((objc_root_class)) @interface NSObject { void *isa; } + (id)class; @end
@interface PDDep : NSObject @end
@implementation PDDep
+ (void)load { }
- (int)value { return 2; }
@end
@interface NSObject (PDDepCat) - (int)pdDepCat; @end
@implementation NSObject (PDDepCat) - (int)pdDepCat { return 3; } @end
int pd_dep_objc(void) { return [PDDep class] != 0; }
