// badobjc.m - an ObjC image whose class's superclass is a missing flat-namespace class, as a native module built against a newer SDK
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
__attribute__((objc_root_class)) @interface NSObject { void *isa; } + (id)class; @end
@interface PDMissing : NSObject @end
@interface PDBadThing : PDMissing @end
@implementation PDBadThing
+ (void)load { }
- (int)value { return 1; }
@end
@interface PDBadCat : NSObject @end
@implementation PDBadCat
- (id)thing { return [PDMissing class]; }
@end
