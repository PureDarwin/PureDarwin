// NSFilePromisePrivate.h - the pasteboard type that carries file promises
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

extern id objc_loadWeak(id *location);
extern id objc_storeWeak(id *location, id object);
extern void objc_destroyWeak(id *location);

@class NSString;
extern __attribute__((visibility("hidden"))) NSString *const PDFilePromisePboardType;
