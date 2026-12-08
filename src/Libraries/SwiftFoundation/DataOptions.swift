// DataOptions.swift - the older names of the data writing options
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: APSL-2.0
@_exported import FoundationEssentials

extension Data.WritingOptions {
	public static var atomicWrite: Data.WritingOptions { .atomic }
}
