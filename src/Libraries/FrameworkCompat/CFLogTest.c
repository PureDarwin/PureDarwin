// CFLogTest.c - the CoreFoundation logging check stock macOS apps bind, which never asks for a log
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

// TextEdit binds it from CoreFoundation.framework, PD code never calls it. 0 is false for whatever it tests
int CFLogTest(void) {
	return 0;
}
