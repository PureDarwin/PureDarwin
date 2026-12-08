// KVOShims.m - KVO calls with a NULL context for the Swift observe() API
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#import "PDFoundationShims.h"

void _PDKVOAddObserver(id object, id observer, NSString *path, NSUInteger options) {
	[object addObserver:observer forKeyPath:path options:options context:NULL];
}

void _PDKVORemoveObserver(id object, id observer, NSString *path) {
	[object removeObserver:observer forKeyPath:path context:NULL];
}
