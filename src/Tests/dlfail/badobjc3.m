// badobjc3.m - an ObjC bundle whose ObjC dependency loads and binds, then its own missing class fails the load
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
__attribute__((objc_root_class)) @interface NSObject { void *isa; } + (id)class; @end
extern int pd_dep_objc(void);
@interface PDMissing3 : NSObject @end
@interface PDBad3 : PDMissing3 @end
@implementation PDBad3
- (int)value { return pd_dep_objc(); }
@end
